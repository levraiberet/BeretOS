// Cles USB et disques amovibles : liste (sysfs), montage a la demande sous /mnt, ejection.
// BUREAU_DISQUES (essais) remplace la racine de /sys/block et /dev ; un « peripherique » qui est un dossier est lie.
#include "app_fichiers.h"
#include <sys/mount.h>

static const char *root(void) { const char *r = getenv("BUREAU_DISQUES"); return r ? r : ""; }
static bool attr(const char *dir, const char *name, char *b, size_t n) {
	char p[PATH_MAX];
	snprintf(p, sizeof p, "%s/%s", dir, name);
	ssize_t k = read_file(p, b, n);
	if (k < 0) { b[0] = 0; return false; }
	b[strcspn(b, "\n")] = 0;
	return true;
}
static void dev_path(char *out, const char *dev) { snprintf(out, PATH_MAX, "%s/dev/%s", root(), dev); }
// Point de montage du peripherique dans /proc/mounts (les espaces y sont ecrits \040 : nos noms n'en ont pas).
static bool mounted_at(const char *dev, char *out) {
	FILE *f = fopen("/proc/mounts", "re");
	if (!f) return false;
	char src[256], at[256], p[PATH_MAX];
	dev_path(p, dev);
	bool found = false;
	while (!found && fscanf(f, "%255s %255s %*[^\n]", src, at) == 2) if (!strcmp(src, p)) { snprintf(out, 64, "%.63s", at); found = true; }
	fclose(f);
	return found;
}
static bool is_mounted(const char *mnt) {
	FILE *f = fopen("/proc/mounts", "re");
	if (!f) return false;
	char at[256];
	bool found = false;
	while (!found && fscanf(f, "%*s %255s %*[^\n]", at) == 1) found = !strcmp(at, mnt);
	fclose(f);
	return found;
}
static bool system_mount(const char *at) { return !strcmp(at, "/") || !strncmp(at, "/data", 5) || !strcmp(at, "/mnt/bulk") || !strncmp(at, "/boot", 5) || !strncmp(at, "/newroot", 8); }
// Nom de volume : FAT32, FAT16 et ext seulement ; sinon « Cle USB ».
static void label_of(const char *dev, char *out, size_t n) {
	char p[PATH_MAX];
	dev_path(p, dev);
	out[0] = 0;
	int fd = open(p, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
	if (fd < 0) return;
	unsigned char b[2048];
	if (pread(fd, b, sizeof b, 0) == sizeof b) {
		const unsigned char *l = NULL;
		int len = 11;
		if (!memcmp(b + 82, "FAT32", 5)) l = b + 71;
		else if (!memcmp(b + 54, "FAT1", 4)) l = b + 43;
		else if (b[1080] == 0x53 && b[1081] == 0xef) l = b + 1144, len = 16;
		if (l && memcmp(l, "NO NAME", 7)) {
			int k = 0;
			for (int i = 0; i < len && l[i] && k + 1 < (int)n; i++) out[k++] = l[i] >= 32 && l[i] < 127 && l[i] != '/' ? l[i] : '_';
			while (k && out[k - 1] == ' ') k--;
			out[k] = 0;
		}
	}
	close(fd);
}
static void add(Disk *out, int *n, int max, const char *disk, const char *part, const char *dir) {
	if (*n >= max) return;
	Disk *d = &out[*n];
	*d = (Disk){0};
	snprintf(d->disk, sizeof d->disk, "%s", disk);
	snprintf(d->dev, sizeof d->dev, "%s", part);
	char b[32];
	attr(dir, "size", b, sizeof b);
	d->size = strtoull(b, NULL, 10) * 512;
	if (d->size < 1 << 20) return; // table des partitions, lecteur de cartes vide
	d->mounted = mounted_at(d->dev, d->mnt);
	if (!d->mounted) snprintf(d->mnt, sizeof d->mnt, "/mnt/usb-%s", d->dev), d->mounted = is_mounted(d->mnt);
	else if (system_mount(d->mnt)) return;
	label_of(d->dev, d->name, sizeof d->name);
	if (!d->name[0]) snprintf(d->name, sizeof d->name, "Clé USB (%s)", d->dev);
	(*n)++;
}
int disks_scan(Disk *out, int max) {
	char base[PATH_MAX];
	snprintf(base, sizeof base, "%s/sys/block", root());
	DIR *dd = opendir(base);
	if (!dd) return 0;
	struct dirent *e;
	int n = 0;
	while ((e = readdir(dd))) {
		if (e->d_name[0] == '.' || strlen(e->d_name) > 20 || (strncmp(e->d_name, "sd", 2) && strncmp(e->d_name, "mmcblk", 6))) continue;
		char dir[PATH_MAX], real[PATH_MAX], b[16];
		if (!path_join(dir, base, e->d_name)) continue;
		attr(dir, "removable", b, sizeof b);
		// Un disque dur USB ne se dit pas amovible : son chemin passe quand meme par le bus USB.
		if (b[0] != '1' && !(realpath(dir, real) && strstr(real, "/usb"))) continue;
		DIR *sd = opendir(dir);
		if (!sd) continue;
		struct dirent *p;
		int parts = 0, from = n;
		bool system = false;
		while ((p = readdir(sd))) {
			if (strncmp(p->d_name, e->d_name, strlen(e->d_name)) || strlen(p->d_name) > 30) continue;
			char pd[PATH_MAX], at[64];
			if (!path_join(pd, dir, p->d_name)) continue;
			parts++;
			if (mounted_at(p->d_name, at) && system_mount(at)) system = true;
			add(out, &n, max, e->d_name, p->d_name, pd);
		}
		closedir(sd);
		if (!parts) add(out, &n, max, e->d_name, e->d_name, dir); // cle sans table de partitions
		if (system) n = from; // le disque de BeretOS : on n'y propose rien
	}
	closedir(dd);
	return n;
}
static const Disk *disk_at(const Disk *v, int n, const char *mnt) { for (int i = 0; i < n; i++) if (!strcmp(v[i].mnt, mnt)) return &v[i]; return NULL; }
const char *disk_mount(const char *mnt) {
	Disk v[DISKS];
	const Disk *d = disk_at(v, disks_scan(v, DISKS), mnt);
	if (!d) return "Ce disque n'est plus branché.";
	if (d->mounted) return NULL;
	if (mkdir(mnt, 0755) && errno != EEXIST) return "Impossible de préparer le disque.";
	char dev[PATH_MAX];
	dev_path(dev, d->dev);
	struct stat s;
	unsigned long safe = MS_NOSUID | MS_NODEV | MS_NOEXEC; // rien de ce qu'il contient ne s'execute
	if (!stat(dev, &s) && S_ISDIR(s.st_mode)) { if (!mount(dev, mnt, NULL, MS_BIND, NULL)) return NULL; }
	else {
		static const struct { const char *type, *opt; } fs[] = {{"vfat", "uid=1000,gid=1000,umask=022,utf8"}, {"exfat", "uid=1000,gid=1000,umask=022"}, {"ntfs3", "uid=1000,gid=1000,umask=022"}, {"ext4", NULL}};
		for (size_t i = 0; i < sizeof fs / sizeof *fs; i++) if (!mount(dev, mnt, fs[i].type, safe, fs[i].opt)) return NULL;
	}
	rmdir(mnt);
	return "Impossible de lire ce disque (format non reconnu).";
}
const char *disk_eject(const char *mnt) {
	Disk v[DISKS];
	int n = disks_scan(v, DISKS);
	const Disk *d = disk_at(v, n, mnt);
	if (!d) return "Ce disque n'est plus branché.";
	// toutes les partitions du meme appareil, puis l'appareil lui-meme
	for (int i = 0; i < n; i++) {
		if (strcmp(v[i].disk, d->disk) || !v[i].mounted) continue;
		int fd = open(v[i].mnt, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
		bool sure = fd >= 0 && !syncfs(fd);
		if (fd >= 0) close(fd);
		if (!sure) return "Écriture non confirmée : ne retirez pas le disque.";
		if (umount2(v[i].mnt, UMOUNT_NOFOLLOW)) return errno == EBUSY ? "Ce disque est utilisé par un programme : fermez-le puis réessayez." : "Impossible d'éjecter ce disque.";
		rmdir(v[i].mnt);
	}
	char p[PATH_MAX];
	snprintf(p, sizeof p, "%s/sys/block/%s/device/delete", root(), d->disk);
	int fd = open(p, O_WRONLY | O_CLOEXEC);
	if (fd >= 0) { if (write(fd, "1", 1) < 0) {} close(fd); }
	return NULL;
}
// Change quand un disque arrive ou part. Une cle arrachee est detachee et son point de montage efface.
unsigned disks_watch(void) {
	Disk v[DISKS];
	int n = disks_scan(v, DISKS);
	unsigned h = 1;
	for (int i = 0; i < n; i++) for (const char *s = v[i].dev; ; s++) { h = h * 31 + (unsigned char)*s + v[i].mounted; if (!*s) break; }
	DIR *d = opendir("/mnt");
	struct dirent *e;
	while (d && (e = readdir(d))) {
		char p[PATH_MAX];
		if (strncmp(e->d_name, "usb-", 4) || !path_join(p, "/mnt", e->d_name) || disk_at(v, n, p)) continue;
		if (is_mounted(p)) umount2(p, MNT_DETACH);
		rmdir(p);
	}
	if (d) closedir(d);
	return h;
}
// Pilotes des cles : le noyau ne les charge pas tout seul pour un appareil branche apres le demarrage.
void disks_modules(void) {
	static bool done;
	if (done || *root()) return;
	done = true;
	const char *const a[] = {"modprobe", "-qab", "usb-storage", "uas", "nls_utf8", "nls_cp437", "nls_iso8859-1", NULL};
	job_run(a, NULL, 0);
}
