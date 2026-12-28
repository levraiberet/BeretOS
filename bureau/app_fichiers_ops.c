// Operations sur les fichiers, dans un processus a part. Regles : rien n'est jamais ecrase sans reponse ;
// une copie porte un nom provisoire jusqu'a etre complete ; un deplacement n'efface l'original qu'une fois
// la copie ecrite sur le disque et s'il n'a pas change entre-temps ; ce qui est remplace part a la Corbeille.
#include "app_fichiers.h"
#include <ftw.h>
#include <signal.h>
#include <sys/wait.h>
#include <xkbcommon/xkbcommon-keysyms.h>

enum { R_REPLACE = 1, R_SKIP, R_BOTH };
typedef struct {
	volatile int stop, asking, answer, forall, full; // full : disque plein
	volatile uint64_t total, done;
	volatile int items, ndone, errors, skipped, zfail;
	char cur[256], err[320];
	char cname[256], cdir[512]; // conflit
	off_t ssize, dsize;
	time_t stime, dtime;
	bool can_replace;
} Shared;
static Shared *sh;
static int np[2] = {-1, -1}; // le processus previent : progression, question
static int op, opn, jfd = -1;
static char **opv, opdest[PATH_MAX];
static bool busy;
static Win *pw; // fenetre de progression
static double started;
static struct { char *j; size_t n; int op; } hist[8]; // journaux pour Ctrl+Z
static int nhist;
static const char *const op_name[] = {"Copie", "Déplacement", "Mise à la corbeille", "Restauration", "Suppression", "Vidage de la corbeille", "Extraction", "Compression", "Annulation"};
static const char *const op_undo[] = {"la copie", "le déplacement", "la suppression", "la restauration", "", "", "l'extraction", "la compression", "", "le renommage", "la création"};

bool path_join(char *out, const char *dir, const char *name) { return snprintf(out, PATH_MAX, "%s%s%s", dir, dir[0] && dir[strlen(dir) - 1] == '/' ? "" : "/", name) < PATH_MAX; }
// « note.txt » devient « note - Copie.txt », puis « note - Copie (2).txt ».
bool ops_unique(char *out, const char *dir, const char *name, bool isdir) {
	struct stat s;
	const char *dot = isdir ? NULL : strrchr(name, '.');
	if (!dot || dot == name) dot = name + strlen(name);
	if (!path_join(out, dir, name)) return false;
	for (int i = 1; !lstat(out, &s) && i < 10000; i++) {
		char alt[NAME_MAX + 1], nb[12] = "";
		if (i > 1) snprintf(nb, sizeof nb, " (%d)", i);
		int stem = dot - name, over = stem + (int)strlen(dot) + 8 + (int)strlen(nb) - NAME_MAX;
		if (over > 0) { stem -= over; while (stem > 0 && (name[stem] & 0xc0) == 0x80) stem--; } // nom trop long : raccourci
		if (stem < 0 || snprintf(alt, sizeof alt, "%.*s - Copie%s%s", stem, name, nb, dot) >= (int)sizeof alt || !path_join(out, dir, alt)) return false;
	}
	return lstat(out, &s) && errno == ENOENT;
}
bool ops_guarded(const char *p) {
	static const char *const keep[] = {"/data/containers", "/data/beretos", "/data/tmp", "/data/lost+found", "/data/logiciels", "/data/perso", "/data/firefox", "/data/.corbeille"};
	if (strncmp(p, "/data/", 6) && strncmp(p, "/tmp/", 5) && strncmp(p, "/root/", 6) && strncmp(p, "/mnt/bulk/", 10)) return true;
	if (!strncmp(p, TRASH_F "/", strlen(TRASH_F) + 1)) return false;
	for (size_t i = 0; i < sizeof keep / sizeof *keep; i++) { size_t l = strlen(keep[i]); if (!strncmp(p, keep[i], l) && (!p[l] || p[l] == '/')) return true; }
	return false;
}
void ops_trash_dirs(void) { mkdir(TRASH, 0700); mkdir(TRASH_F, 0700); mkdir(TRASH_I, 0700); }

// ================================ processus de travail ================================
static void notify(bool now_) {
	static double last;
	double t = now();
	if (!now_ && (t - started < 0.5 || t - last < 0.12)) return;
	last = t;
	if (write(np[1], "x", 1) < 0) {}
}
static bool halted(void) { return sh->stop || sh->full; }
static void fail(const char *name, const char *why) {
	if (!sh->errors++) snprintf(sh->err, sizeof sh->err, "%.160s : %s", name, why);
}
static void failno(const char *name) {
	if (errno == ENOSPC || errno == EDQUOT) { sh->full = 1; return; }
	fail(name, errno == ENOENT ? "n'existe plus" : errno == EACCES || errno == EPERM ? "accès refusé" : errno == EROFS ? "disque en lecture seule" : errno == EFBIG ? "trop gros pour ce disque" : errno == ENAMETOOLONG ? "nom trop long" : strerror(errno));
}
static const char *extracting; // element d'un ZIP en cours de pose : Ctrl+Z jette la copie
static void record(char kind, const char *from, const char *to) {
	if (jfd < 0) return;
	if (extracting && kind == 'M') kind = 'C', from = extracting;
	if (write(jfd, &kind, 1) < 0 || write(jfd, from, strlen(from) + 1) < 0 || write(jfd, to, strlen(to) + 1) < 0) {}
}
static int put(const char *from, const char *to) { // renomme sans jamais ecraser
	if (!renameat2(AT_FDCWD, from, AT_FDCWD, to, RENAME_NOREPLACE)) return 0;
	if (errno != EINVAL && errno != ENOSYS) return -1;
	struct stat s; // systeme de fichiers sans cette garantie
	if (!lstat(to, &s)) { errno = EEXIST; return -1; }
	return rename(from, to);
}
static int rm_one(const char *p, const struct stat *s, int flag, struct FTW *f) {
	(void)s; (void)f;
	if (sh->stop) return 1;
	if (flag == FTW_DP ? rmdir(p) : unlink(p)) { if (errno != ENOENT) failno(path_base(p)); }
	else { sh->done++; notify(false); }
	return 0;
}
static void rm_tree(const char *p) { // sans suivre les liens ni franchir un point de montage
	struct stat s;
	if (lstat(p, &s)) { if (errno != ENOENT) failno(path_base(p)); return; }
	if (!S_ISDIR(s.st_mode)) { if (unlink(p)) failno(path_base(p)); else sh->done++; return; }
	nftw(p, rm_one, 32, FTW_DEPTH | FTW_PHYS | FTW_MOUNT);
}
// Originaux d'un deplacement vers un autre disque : effaces a la fin, apres ecriture sur le disque.
typedef struct { char *p; off_t size; struct timespec t; bool dir; } Gone;
static Gone *gone;
static int ngone, cgone;
static void gone_add(const char *p, const struct stat *s) {
	if (ngone == cgone) { Gone *g = realloc(gone, (cgone * 2 + 64) * sizeof *g); if (!g) return; gone = g; cgone = cgone * 2 + 64; }
	gone[ngone++] = (Gone){strdup(p), s->st_size, s->st_mtim, S_ISDIR(s->st_mode)};
}
static void gone_drop(const char *destdir) {
	if (!ngone) return;
	int fd = open(destdir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	bool sure = fd >= 0 && !syncfs(fd);
	if (fd >= 0) close(fd);
	if (!sure) { fail(path_base(destdir), "écriture non confirmée : les originaux sont gardés"); return; }
	for (int i = 0; i < ngone; i++) { // les contenus precedent leur dossier
		struct stat s;
		if (gone[i].dir) { if (rmdir(gone[i].p) && errno != ENOENT && errno != ENOTEMPTY) failno(path_base(gone[i].p)); }
		else if (lstat(gone[i].p, &s)) continue;
		else if (s.st_size != gone[i].size || s.st_mtim.tv_sec != gone[i].t.tv_sec || s.st_mtim.tv_nsec != gone[i].t.tv_nsec) fail(path_base(gone[i].p), "a changé pendant le déplacement : l'original est gardé");
		else if (unlink(gone[i].p)) failno(path_base(gone[i].p));
	}
	ngone = 0;
}
static bool copy_data(int in, int out, const char *name) {
	static char buf[1 << 20];
	bool range = true;
	for (;;) {
		if (sh->stop) return false;
		ssize_t r = range ? copy_file_range(in, NULL, out, NULL, 4 << 20, 0) : -1;
		if (r < 0 && range) {
			if (errno == ENOSPC || errno == EDQUOT || errno == EIO) { failno(name); return false; }
			range = false; // autre disque, vieux systeme de fichiers : a la main
			continue;
		}
		if (!range) {
			r = read(in, buf, sizeof buf);
			for (ssize_t k = 0, w; k < r; k += w) if ((w = write(out, buf + k, r - k)) <= 0) { failno(name); return false; }
		}
		if (r < 0) { failno(name); return false; }
		if (!r) return true;
		sh->done += r;
		notify(false);
	}
}
// Copie src en dst, qui n'existe pas. moving : note les originaux a effacer. Faux si dst n'a pas ete cree.
static bool make(const char *src, const char *dst, bool moving) {
	struct stat s;
	const char *name = path_base(src);
	if (halted()) return false;
	if (lstat(src, &s)) { failno(name); return false; }
	snprintf(sh->cur, sizeof sh->cur, "%s", name);
	struct timespec times[2] = {s.st_atim, s.st_mtim};
	if (S_ISDIR(s.st_mode)) {
		if (mkdir(dst, 0700)) { failno(name); return false; }
		DIR *d = opendir(src);
		if (!d) failno(name);
		struct dirent *e;
		int before = sh->errors;
		while (d && !halted() && (e = readdir(d))) {
			if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
			char a[PATH_MAX], b[PATH_MAX];
			if (!path_join(a, src, e->d_name) || !path_join(b, dst, e->d_name)) { fail(e->d_name, "chemin trop long"); continue; }
			make(a, b, moving);
		}
		if (d) closedir(d);
		if (lchown(dst, s.st_uid, s.st_gid)) {}
		chmod(dst, s.st_mode & 07777);
		utimensat(AT_FDCWD, dst, times, 0);
		if (moving && d && sh->errors == before) gone_add(src, &s);
		return true;
	}
	if (S_ISLNK(s.st_mode)) {
		char t[PATH_MAX];
		ssize_t l = readlink(src, t, sizeof t - 1);
		if (l < 0) { failno(name); return false; }
		t[l] = 0;
		if (symlink(t, dst)) { failno(name); return false; }
		if (lchown(dst, s.st_uid, s.st_gid)) {}
		utimensat(AT_FDCWD, dst, times, AT_SYMLINK_NOFOLLOW);
	} else if (S_ISREG(s.st_mode)) {
		int in = open(src, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
		if (in < 0) { failno(name); return false; }
		int out = open(dst, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
		if (out < 0) { failno(name); close(in); return false; }
		bool ok = copy_data(in, out, name);
		close(in);
		if (ok) {
			if (fchown(out, s.st_uid, s.st_gid)) {}
			fchmod(out, s.st_mode & 07777);
			futimens(out, times);
		}
		if (close(out) && ok) { failno(name); ok = false; }
		if (!ok) { unlink(dst); return false; }
	} else { fail(name, "fichier spécial, non copié"); return false; }
	sh->ndone++;
	if (moving) gone_add(src, &s);
	return true;
}
static bool trash_info(const char *stored, const char *orig) { // sans son origine, plus de restauration
	char info[PATH_MAX];
	if (!path_join(info, TRASH_I, path_base(stored))) return false;
	int fd = open(info, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (fd < 0) return false;
	bool ok = write(fd, orig, strlen(orig)) == (ssize_t)strlen(orig);
	return !close(fd) && ok;
}
static void trash_forget(const char *stored) {
	char info[PATH_MAX];
	if (!strncmp(stored, TRASH_F "/", strlen(TRASH_F) + 1) && path_join(info, TRASH_I, path_base(stored))) unlink(info);
}
static int ask_conflict(const char *src, const struct stat *s, const char *dst, const struct stat *d) {
	bool rep = !S_ISDIR(s->st_mode) && !S_ISDIR(d->st_mode);
	if (sh->forall && (sh->forall != R_REPLACE || rep)) return sh->forall;
	snprintf(sh->cname, sizeof sh->cname, "%s", path_base(dst));
	snprintf(sh->cdir, sizeof sh->cdir, "%.*s", (int)(path_base(dst) - dst > 1 ? path_base(dst) - dst - 1 : 1), dst);
	(void)src;
	sh->ssize = s->st_size; sh->dsize = d->st_size; sh->stime = s->st_mtime; sh->dtime = d->st_mtime;
	sh->can_replace = rep;
	sh->answer = 0;
	sh->asking = 1;
	notify(true);
	while (!sh->answer && !sh->stop && getppid() != 1) usleep(40000);
	sh->asking = 0;
	return sh->stop || !sh->answer ? R_SKIP : sh->answer;
}
// Met src dans le dossier sous ce nom : copie ou deplacement, fusion des dossiers, conflits.
static void place(const char *src, const char *destdir, const char *name, bool moving, int depth) {
	struct stat s, d, dd;
	char dst[PATH_MAX], tmp[PATH_MAX], tn[48];
	if (halted()) return;
	if (depth > 200 || !path_join(dst, destdir, name)) { fail(name, "chemin trop long"); return; }
	if (lstat(src, &s)) { failno(name); return; }
	bool exists = !lstat(dst, &d), replace = false;
	if (exists && s.st_dev == d.st_dev && s.st_ino == d.st_ino) {
		if (moving) return; // deja a sa place
		if (!ops_unique(dst, destdir, name, S_ISDIR(s.st_mode))) { fail(name, "pas de nom libre"); return; }
		exists = false;
	}
	if (exists && S_ISDIR(s.st_mode) && S_ISDIR(d.st_mode)) { // fusion
		DIR *dir = opendir(src);
		if (!dir) { failno(name); return; }
		struct dirent *e;
		char **kids = NULL;
		int nk = 0;
		while ((e = readdir(dir))) { // liste d'abord : on deplace ensuite
			if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
			char **k = realloc(kids, (nk + 1) * sizeof *k);
			if (!k) break;
			kids = k; kids[nk++] = strdup(e->d_name);
		}
		closedir(dir);
		for (int i = 0; i < nk; i++) { char a[PATH_MAX]; if (path_join(a, src, kids[i])) place(a, dst, kids[i], moving, depth + 1); free(kids[i]); }
		free(kids);
		if (moving && !stat(destdir, &dd) && !halted()) {
			if (dd.st_dev == s.st_dev) rmdir(src); // ne part que s'il est vide
			else gone_add(src, &s);
		}
		return;
	}
	if (exists) {
		int a = ask_conflict(src, &s, dst, &d);
		if (a == R_SKIP) return;
		if (a == R_BOTH) { if (!ops_unique(dst, destdir, name, S_ISDIR(s.st_mode))) { fail(name, "pas de nom libre"); return; } }
		else replace = true;
	}
	struct stat t;
	ops_trash_dirs();
	bool bin = replace && !stat(TRASH_F, &t) && t.st_dev == d.st_dev; // l'ancien est garde dans la Corbeille
	if (moving && !stat(destdir, &dd) && dd.st_dev == s.st_dev) {
		if (bin) {
			char old[PATH_MAX];
			if (!ops_unique(old, TRASH_F, path_base(dst), false) || !trash_info(old, dst) || put(dst, old)) { failno(name); return; }
			record('R', dst, old);
		}
		if (!(replace && !bin ? rename(src, dst) : put(src, dst))) { record('M', src, dst); sh->ndone++; notify(false); return; }
		if (errno != EXDEV) { failno(name); return; }
	}
	snprintf(tn, sizeof tn, ".partiel-%d-%d", (int)getpid(), depth);
	if (!path_join(tmp, destdir, tn)) { fail(name, "chemin trop long"); return; }
	rm_tree(tmp); // reste d'un essai interrompu avec le meme numero
	int before = sh->errors, mark = ngone;
	bool made = make(src, tmp, moving);
	if (!made || halted()) { ngone = mark; if (made) rm_tree(tmp); return; }
	if (bin && lstat(dst, &d) == 0) {
		char old[PATH_MAX];
		if (ops_unique(old, TRASH_F, path_base(dst), false) && trash_info(old, dst) && !put(dst, old)) record('R', dst, old);
		else { failno(name); ngone = mark; rm_tree(tmp); return; }
	}
	if (replace && !bin ? rename(tmp, dst) : put(tmp, dst)) { failno(name); ngone = mark; rm_tree(tmp); return; }
	record(moving && sh->errors == before ? 'M' : 'C', src, dst);
	notify(false);
}
static void measure(const char *p, uint64_t *bytes, int *items, int depth) {
	struct stat s;
	if (lstat(p, &s) || sh->stop) return;
	++*items;
	if (S_ISREG(s.st_mode)) *bytes += s.st_size;
	if (!S_ISDIR(s.st_mode) || depth > 200) return;
	DIR *d = opendir(p);
	struct dirent *e;
	while (d && (e = readdir(d))) {
		char a[PATH_MAX];
		if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..") && path_join(a, p, e->d_name)) measure(a, bytes, items, depth + 1);
	}
	if (d) closedir(d);
}
static bool inside_of(const char *dir, const char *src) { // dir est-il src ou dans src ? (liens resolus)
	struct stat s, x;
	char p[PATH_MAX];
	if (lstat(src, &s) || !S_ISDIR(s.st_mode) || !realpath(dir, p)) return false;
	for (;;) {
		if (!stat(p, &x) && x.st_dev == s.st_dev && x.st_ino == s.st_ino) return true;
		char *q = strrchr(p, '/');
		if (!q || !p[1]) return false;
		q[q == p] = 0;
	}
}
static bool room(const char *destdir, bool moving) { // refuse d'avance ce qui ne tiendra pas
	struct stat s, d;
	struct statvfs v;
	uint64_t bytes = 0;
	int items = 0;
	if (stat(destdir, &d)) return true;
	for (int i = 0; i < opn; i++) if (!moving || lstat(opv[i], &s) || s.st_dev != d.st_dev) measure(opv[i], &bytes, &items, 0);
	sh->total = bytes; sh->items = items;
	if (statvfs(destdir, &v) || bytes <= (uint64_t)v.f_bavail * v.f_frsize) return true;
	char need[32];
	fmt_bytes(need, sizeof need, bytes - (double)v.f_bavail * v.f_frsize);
	sh->full = 1;
	snprintf(sh->err, sizeof sh->err, "Il manque %s sur le disque de destination.", need);
	return false;
}
static int run(const char *const a[]) { // « Annuler » interrompt le programme
	pid_t p = fork();
	if (p == 0) { execvp(a[0], (char *const *)a); _exit(127); }
	if (p < 0) return -1;
	int st = 0;
	pid_t r;
	while (!(r = waitpid(p, &st, WNOHANG))) {
		if (sh->stop) { kill(p, SIGKILL); waitpid(p, &st, 0); return -1; }
		usleep(30000);
		notify(false);
	}
	return r < 0 || !WIFEXITED(st) ? -1 : WEXITSTATUS(st);
}
static void restore_one(const char *src) {
	char info[PATH_MAX], orig[PATH_MAX] = "", dir[PATH_MAX];
	const char *name = path_base(src);
	if (!path_join(info, TRASH_I, name) || read_file(info, orig, sizeof orig) <= 0 || orig[0] != '/') { fail(name, "origine inconnue"); return; }
	path_dir(dir, orig);
	for (char *q = dir + 1; *q; q++) if (*q == '/') { *q = 0; mkdir(dir, 0755); *q = '/'; }
	mkdir(dir, 0755);
	int before = sh->errors, mark = ngone;
	place(src, dir, path_base(orig), true, 0);
	gone_drop(dir);
	ngone = mark;
	struct stat s;
	if (lstat(src, &s) && sh->errors == before) unlink(info);
}
static void trash_one(const char *src) {
	char to[PATH_MAX];
	const char *name = path_base(src);
	struct stat s, t;
	if (lstat(src, &s)) { failno(name); return; }
	if (!ops_unique(to, TRASH_F, name, S_ISDIR(s.st_mode)) || !trash_info(to, src)) { failno(name); return; }
	if (!stat(TRASH_F, &t) && t.st_dev == s.st_dev) {
		if (put(src, to)) { failno(name); trash_forget(to); } else record('M', src, to);
	} else {
		int before = sh->errors;
		place(src, TRASH_F, path_base(to), true, 0);
		gone_drop(TRASH_F);
		if (lstat(to, &t) && sh->errors >= before) trash_forget(to);
	}
	sh->ndone++;
	notify(false);
}
static void undo_all(void) { // le journal, du dernier au premier
	char *j = opv[0];
	size_t n = (size_t)atoll(opv[1]);
	char **rec = NULL;
	int nr = 0;
	for (size_t i = 0; i < n;) {
		char **t = realloc(rec, (nr + 1) * sizeof *t);
		if (!t) break;
		rec = t; rec[nr++] = j + i;
		i += 1 + strlen(j + i + 1) + 1;
		if (i < n) i += strlen(j + i) + 1;
	}
	ops_trash_dirs();
	while (nr-- && !halted()) {
		char kind = rec[nr][0], *from = rec[nr] + 1, *to = from + strlen(from) + 1, dir[PATH_MAX];
		struct stat s;
		if (lstat(to, &s)) { fail(path_base(to), "n'existe plus"); continue; }
		if (kind == 'C' || kind == 'N') { trash_one(to); continue; }
		path_dir(dir, from);
		for (char *q = dir + 1; *q; q++) if (*q == '/') { *q = 0; mkdir(dir, 0755); *q = '/'; }
		mkdir(dir, 0755);
		char want[PATH_MAX];
		if (!ops_unique(want, dir, path_base(from), S_ISDIR(s.st_mode))) continue;
		bool back_to_bin = !strncmp(from, TRASH_F "/", strlen(TRASH_F) + 1);
		if (back_to_bin) trash_info(want, to);
		int before = sh->errors;
		place(to, dir, path_base(want), true, 0);
		gone_drop(dir);
		if (lstat(to, &s) && sh->errors == before) trash_forget(to);
	}
	free(rec);
}
// --- ZIP : extraction par nos soins, dans un dossier provisoire, puis pose avec les questions habituelles ----
static void ztick(void) { notify(false); }
static bool unzip(const char *arc, const char *sel, const char *tmp) {
	ZipJob j = {&sh->stop, &sh->skipped, &sh->zfail, &sh->done, sh->cur, ztick};
	bool ok = zip_extract(arc, sel, tmp, &j);
	if (sh->zfail == 2) sh->full = 1;
	else if (!ok || sh->zfail == 1) fail(path_base(arc), "archive abîmée");
	return ok && !sh->zfail && !sh->stop;
}
// Ce que le dossier provisoire contient part dans dest.
static void pour(const char *tmp, const char *dest, const char *from) {
	DIR *d = opendir(tmp);
	struct dirent *e;
	char **kids = NULL;
	int nk = 0;
	while (d && (e = readdir(d))) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
		char **k = realloc(kids, (nk + 1) * sizeof *k);
		if (k) kids = k, kids[nk++] = strdup(e->d_name);
	}
	if (d) closedir(d);
	extracting = from;
	for (int i = 0; i < nk; i++) { char a[PATH_MAX]; if (path_join(a, tmp, kids[i])) place(a, dest, kids[i], true, 0); free(kids[i]); }
	extracting = NULL;
	free(kids);
}
static bool zip_room(const char *arc, const char *sel, const char *where) { // refuse d'avance ce qui ne tiendra pas
	ZEnt *v;
	int n = zip_list(arc, &v);
	if (n < 0) { fail(path_base(arc), "archive abîmée"); return false; }
	uint64_t bytes;
	int why = zip_check(v, n, sel, &bytes);
	zip_free(v, n);
	if (why) { fail(path_base(arc), why == ZIP_LOCKED ? "archive protégée par un mot de passe" : "compression non prise en charge"); return false; }
	sh->total += bytes;
	struct statvfs s;
	if (statvfs(where, &s) || bytes <= (uint64_t)s.f_bavail * s.f_frsize) return true;
	char need[32];
	fmt_bytes(need, sizeof need, bytes - (double)s.f_bavail * s.f_frsize);
	sh->full = 1;
	snprintf(sh->err, sizeof sh->err, "Il manque %s sur le disque de destination.", need);
	return false;
}
static void from_zip(const char *src, const char *dest) { // « Copier » depuis l'interieur d'un ZIP
	char arc[PATH_MAX], inner[PATH_MAX], tmp[PATH_MAX], name[48];
	static int serial;
	snprintf(name, sizeof name, ".partiel-%d-z%d", (int)getpid(), serial++);
	if (!zip_split(src, arc, inner) || !*inner || !path_join(tmp, dest, name)) { fail(path_base(src), "n'existe plus"); return; }
	if (!zip_room(arc, inner, dest)) return;
	if (unzip(arc, inner, tmp)) pour(tmp, dest, src);
	rm_tree(tmp);
}
static void extract_all(const char *arc, const char *target) { // « Extraire tout » : target est le dossier voulu
	char dir[PATH_MAX], tmp[PATH_MAX], name[48];
	path_dir(dir, target);
	for (char *q = dir + 1; *q; q++) if (*q == '/') { *q = 0; mkdir(dir, 0755); *q = '/'; }
	mkdir(dir, 0755);
	snprintf(name, sizeof name, ".partiel-%d", (int)getpid());
	if (!path_join(tmp, dir, name)) { fail(path_base(arc), "chemin trop long"); return; }
	bool ok;
	ZEnt *v = NULL;
	int n = zip_name(arc) ? zip_list(arc, &v) : -1;
	uint64_t bytes;
	if (n >= 0 && zip_check(v, n, "", &bytes) == ZIP_OK) ok = zip_room(arc, "", dir) && unzip(arc, "", tmp);
	else { // autres formats, mots de passe, compressions rares : les logiciels du SSD
		const char *const a[] = {"atelier", "archive", "extraire", arc, tmp, NULL};
		ok = !run(a) && !sh->stop;
		if (!ok && !sh->stop) fail(path_base(arc), "extraction impossible");
	}
	if (n >= 0) zip_free(v, n);
	struct stat s;
	if (ok && lstat(target, &s)) { // dossier neuf : pose d'un coup
		if (put(tmp, target)) failno(path_base(target)); else record('C', arc, target);
	} else if (ok) pour(tmp, target, arc);
	rm_tree(tmp);
}
static void work(void) {
	signal(SIGPIPE, SIG_IGN);
	char tmp[PATH_MAX], to[PATH_MAX], name[48];
	if (op == OP_EMPTY) {
		rm_tree(TRASH_F); rm_tree(TRASH_I);
		ops_trash_dirs();
	} else if (op == OP_DELETE) {
		for (int i = 0; i < opn && !halted(); i++) {
			snprintf(sh->cur, sizeof sh->cur, "%s", path_base(opv[i]));
			int before = sh->errors;
			rm_tree(opv[i]);
			if (sh->errors == before && !sh->stop) trash_forget(opv[i]);
		}
	} else if (op == OP_TRASH) {
		ops_trash_dirs();
		sh->items = opn;
		for (int i = 0; i < opn && !halted(); i++) trash_one(opv[i]);
	} else if (op == OP_RESTORE) {
		for (int i = 0; i < opn && !halted(); i++) restore_one(opv[i]);
	} else if (op == OP_UNDO) {
		undo_all();
	} else if (op == OP_EXTRACT) {
		extract_all(opv[0], opdest);
	} else if (op == OP_ZIP) {
		char stem[NAME_MAX + 1], *d;
		snprintf(stem, sizeof stem, "%.230s", opn == 1 ? path_base(opv[0]) : "Archive");
		struct stat s;
		if (opn == 1 && !lstat(opv[0], &s) && !S_ISDIR(s.st_mode) && (d = strrchr(stem, '.')) && d != stem) *d = 0;
		strcat(stem, ".zip");
		snprintf(name, sizeof name, ".partiel-%d.zip", (int)getpid());
		const char **a = calloc(opn + 7, sizeof *a);
		int k = 0;
		if (!a || !path_join(tmp, opdest, name) || !ops_unique(to, opdest, stem, false)) fail(stem, "pas de nom libre");
		else {
			a[k++] = "atelier"; a[k++] = "archive"; a[k++] = "zip"; a[k++] = tmp; a[k++] = opdest;
			for (int i = 0; i < opn; i++) a[k++] = path_base(opv[i]);
			if (run(a) || sh->stop || put(tmp, to)) { unlink(tmp); if (!sh->stop) fail(stem, "compression impossible"); }
			else record('C', opv[0], to);
		}
	} else { // copie et deplacement
		bool moving = op == OP_MOVE;
		if (room(opdest, moving)) {
			for (int i = 0; i < opn && !halted(); i++) {
				if (inside_of(opdest, opv[i])) { fail(path_base(opv[i]), "un dossier ne peut pas aller dans lui-même"); continue; }
				int mark = ngone;
				struct stat s;
				if (lstat(opv[i], &s) && errno == ENOTDIR) { from_zip(opv[i], opdest); continue; }
				place(opv[i], opdest, path_base(opv[i]), moving, 0);
				if (halted()) ngone = mark; // element interrompu : ses originaux restent tous
			}
			gone_drop(opdest);
		}
	}
	fflush(NULL);
}

// ================================ cote bureau ================================
static void free_list(void) {
	if (op != OP_UNDO) for (int i = 0; i < opn; i++) free(opv[i]);
	else if (opv) { free(opv[0]); free(opv[1]); }
	free(opv); opv = NULL; opn = 0;
}
bool ops_busy(void) { return busy; }
static void damage_pw(void) { if (pw) wm_damage(pw->r); }
static void hist_push(char *j, size_t n, int what) {
	if (nhist == 8) { free(hist[0].j); memmove(hist, hist + 1, 7 * sizeof *hist); nhist--; }
	hist[nhist].j = j; hist[nhist].n = n; hist[nhist++].op = what;
}
void ops_note(const char *from, const char *to) {
	size_t a = from ? strlen(from) : 0, b = strlen(to), n = 3 + a + b;
	char *j = malloc(n);
	if (!j) return;
	j[0] = from ? 'M' : 'N';
	memcpy(j + 1, from ? from : "", a + 1);
	memcpy(j + 2 + a, to, b + 1);
	hist_push(j, n, from ? 9 : 10);
}
const char *ops_undo_name(void) { return nhist ? op_undo[hist[nhist - 1].op] : NULL; }
static void done(char *out, int status, int arg) {
	(void)out; (void)arg;
	busy = false;
	char b[4];
	while (read(np[0], b, sizeof b) > 0) {}
	if (pw) { Win *w = pw; pw = NULL; wm_close(w); }
	off_t end = jfd >= 0 ? lseek(jfd, 0, SEEK_END) : 0;
	char first[PATH_MAX] = "";
	if (end > 0) {
		char *j = malloc(end + 1);
		if (j && pread(jfd, j, end, 0) == end) {
			j[end] = 0;
			snprintf(first, sizeof first, "%s", j + 1 + strlen(j + 1) + 1);
			if (op != OP_UNDO && op != OP_DELETE && op != OP_EMPTY) hist_push(j, end, op); else free(j);
		} else free(j);
	}
	if (jfd >= 0) { close(jfd); jfd = -1; }
	char msg[420] = "";
	if (sh->full) snprintf(msg, sizeof msg, "Disque plein. %s Les originaux sont intacts.", sh->err);
	else if (status) snprintf(msg, sizeof msg, "L'opération s'est arrêtée. Les originaux non traités sont intacts.");
	else if (sh->errors > 1) snprintf(msg, sizeof msg, "%d éléments non traités. Premier : %s.", sh->errors, sh->err);
	else if (sh->errors) snprintf(msg, sizeof msg, "%s.", sh->err);
	else if (sh->skipped) snprintf(msg, sizeof msg, "%d élément%s de l'archive non extrait%s : chemin qui sortait du dossier, lien ou doublon.", sh->skipped, sh->skipped > 1 ? "s" : "", sh->skipped > 1 ? "s" : "");
	free_list();
	fx_changed((op == OP_EXTRACT || op == OP_ZIP) && first[0] ? first : NULL);
	if (msg[0]) {
		fx_note(true, msg);
		dialog_open(&(Dialog){.title = op_name[op], .img = "fichiers", .icon = I_LOG, .text = msg, .progress = -1, .ok = "OK"});
	} else fx_note(false, sh->stop ? "Opération annulée." : "");
	wm_damage_app(&app_fichiers);
}
bool ops_start(int what, char **v, int n, const char *dest) {
	if (busy) return false;
	if (!sh) {
		void *m = mmap(NULL, sizeof *sh, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
		if (m == MAP_FAILED || pipe2(np, O_CLOEXEC | O_NONBLOCK)) return false;
		sh = m;
	}
	memset((void *)sh, 0, sizeof *sh);
	op = what;
	snprintf(opdest, sizeof opdest, "%s", dest ? dest : "/");
	opv = calloc(n + 1, sizeof *opv);
	if (!opv) return false;
	for (opn = 0; opn < n; opn++) opv[opn] = what == OP_UNDO ? v[opn] : strdup(v[opn]);
	sh->items = n;
	jfd = memfd_create("journal", MFD_CLOEXEC);
	busy = true;
	started = now();
	job_call(work, done, 0);
	wm_damage_app(&app_fichiers);
	return true;
}
bool ops_undo(void) {
	if (busy || !nhist) return false;
	char len[24], *v[2];
	nhist--;
	snprintf(len, sizeof len, "%zu", hist[nhist].n);
	v[0] = hist[nhist].j; v[1] = strdup(len);
	if (!ops_start(OP_UNDO, v, 2, "/")) { free(v[1]); nhist++; return false; }
	return true;
}
void ops_cancel(void) { if (busy) sh->stop = 1; }

// --- fenetre de progression et de conflit
enum { Z_CANCEL = 1, Z_REPL, Z_SKIP, Z_BOTH, Z_ALL_SAME };
static bool forall;
static const App app_copie;
static int height(void) { return sh->asking ? 360 : 196; }
static void fit(void) {
	if (!pw) return;
	int h = height();
	if (pw->r.h != h) { wm_damage(inset(pw->r, -40)); pw->r.h = h; pw->r.y = imax(0, imin(pw->r.y, H - 48 - h)); wm_damage(inset(pw->r, -40)); }
}
void ops_window(void) {
	if (!busy || pw) return;
	forall = false;
	pw = wm_free_open(&app_copie, op_name[op], "fichiers", 460, height());
}
void ops_readable(void) {
	char b[64];
	while (read(np[0], b, sizeof b) > 0) {}
	if (!busy) return;
	ops_window();
	fit();
	damage_pw();
}
int ops_fd(void) { return busy && !pw ? np[0] : -1; }
static int pw_fd(void) { return busy ? np[0] : -1; }
static void draw(Win *w, Rect r) {
	(void)w;
	if (!busy) return;
	int x = r.x + 24, cw = r.w - 48;
	char t[400], a[32], b[32], when[40];
	if (sh->asking) {
		snprintf(t, sizeof t, "La destination contient déjà « %s »", sh->cname);
		text(rect(x, r.y + 14, cw, 26), LEFT, F_BOLD, 15, T.text, t);
		text(rect(x, r.y + 40, cw, 22), LEFT, F_REG, 13, T.dim, sh->cdir);
		for (int i = 0; i < 2; i++) {
			time_t tm = i ? sh->dtime : sh->stime;
			strftime(when, sizeof when, "%d/%m/%Y à %H:%M", localtime(&tm));
			fmt_bytes(a, sizeof a, i ? sh->dsize : sh->ssize);
			snprintf(t, sizeof t, "%s : %s, modifié le %s", i ? "Déjà là" : "Nouveau", a, when);
			text(rect(x, r.y + 66 + i * 22, cw, 22), LEFT, F_REG, 13, T.text, t);
		}
		static const struct { const char *l, *h; int id; } ch[] = {{"Remplacer", "L'ancien fichier va dans la Corbeille", Z_REPL}, {"Ignorer", "Ne rien changer pour cet élément", Z_SKIP}, {"Conserver les deux", "Le nouveau reçoit « - Copie »", Z_BOTH}};
		int y = r.y + 120;
		for (int i = 0; i < 3; i++) {
			if (ch[i].id == Z_REPL && !sh->can_replace) continue;
			Rect c = rect(x, y, cw, 46);
			bool h = ui_zone(c, ch[i].id, 0);
			fill_round(c, 6, C_ALL, h ? T.hover : T.raised);
			stroke_round(c, 6, T.edge);
			text(rect(c.x + 14, c.y + 4, c.w - 28, 20), LEFT, F_BOLD, 14, T.text, ch[i].l);
			text(rect(c.x + 14, c.y + 23, c.w - 28, 18), LEFT, F_REG, 12, T.dim, ch[i].h);
			y += 52;
		}
		Rect c = rect(x, r.y + r.h - 40, 18, 18);
		ui_zone(rect(x, c.y - 6, cw / 2 + 60, 30), Z_ALL_SAME, 0);
		fill_round(c, 4, C_ALL, forall ? T.accent : T.field);
		stroke_round(c, 4, T.dim);
		if (forall) icon(I_CHECK, c.x + 9, c.y + 9, 14, T.on_accent);
		text(rect(x + 28, c.y - 3, cw - 140, 24), LEFT, F_REG, 13, T.text, "Faire la même chose pour tous");
		ui_button(r.x + r.w - 24 - ui_button_w("Annuler"), r.y + r.h - 46, "Annuler", B_NORMAL, true, Z_CANCEL, 0);
		return;
	}
	if (op == OP_COPY || op == OP_MOVE) snprintf(t, sizeof t, "%s de %d élément%s vers « %.120s »", op_name[op], sh->items, sh->items > 1 ? "s" : "", opdest[1] ? path_base(opdest) : "Système");
	else snprintf(t, sizeof t, "%s…", op_name[op]);
	text(rect(x, r.y + 16, cw, 26), LEFT, F_BOLD, 15, T.text, t);
	text(rect(x, r.y + 46, cw, 22), LEFT, F_REG, 13, T.dim, sh->cur);
	Rect bar = rect(x, r.y + 78, cw, 6);
	fill_round(bar, 3, C_ALL, T.line);
	bool bytes = sh->total > 0 && (op == OP_COPY || op == OP_MOVE || (op == OP_EXTRACT && sh->done <= sh->total));
	double k = bytes ? (double)sh->done / sh->total : (op != OP_DELETE && op != OP_EMPTY && sh->items && sh->ndone ? (double)sh->ndone / sh->items : -1);
	if (k >= 0) {
		if (k > 1) k = 1;
		if (cw * k >= 6) fill_round(rect(x, bar.y, cw * k, 6), 3, C_ALL, T.accent);
		if (bytes) {
			fmt_bytes(a, sizeof a, sh->done); fmt_bytes(b, sizeof b, sh->total);
			snprintf(t, sizeof t, "%d %%  ·  %s sur %s", (int)(k * 100), a, b);
		} else snprintf(t, sizeof t, "%d sur %d", sh->ndone, sh->items);
		text(rect(x, r.y + 94, cw, 22), LEFT, F_REG, 13, T.text, t);
	} else fill_round(rect(x + (int)(now() * 120) % imax(1, cw - cw / 4), bar.y, cw / 4, 6), 3, C_ALL, T.accent);
	ui_button(r.x + r.w - 24 - ui_button_w("Annuler"), r.y + r.h - 46, "Annuler", B_NORMAL, true, Z_CANCEL, 0);
}
static void answer(int a) {
	if (!busy || !sh->asking) return;
	if (forall) sh->forall = a;
	sh->answer = a;
	sh->asking = 0;
	fit();
}
static void act(Win *w, int id, int arg) {
	(void)w; (void)arg;
	if (id == Z_CANCEL) ops_cancel();
	if (id == Z_REPL) answer(R_REPLACE);
	if (id == Z_SKIP) answer(R_SKIP);
	if (id == Z_BOTH) answer(R_BOTH);
	if (id == Z_ALL_SAME) forall = !forall;
}
static bool key(Win *w, Key k) { (void)w; if (k.sym != XKB_KEY_Escape) return false; ops_cancel(); return true; }
static void closed(Win *w) { (void)w; if (pw) { pw = NULL; ops_cancel(); } }
static const App app_copie = {.name = "Copie", .icon = I_COPY, .tile = 0xff6a6a6a, .draw = draw, .action = act, .key = key, .close = closed, .fd = pw_fd, .readable = ops_readable};
