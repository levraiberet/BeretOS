// Une application dont toutes les fenetres sont reduites ou cachees depuis 30 s est figee (cgroup.freeze) : elle reste
// en memoire, ne consomme plus rien et se reveille en quelques millisecondes. Au moindre doute on ne fige pas : son,
// processeur, ecritures sur disque, reseau, presse-papiers, glisser-deposer, terminal ouvert, Claude en marche.
#include "wm_int.h"
#include "gel.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/inet_diag.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <linux/sock_diag.h>
#include <linux/tcp.h>
#include <stddef.h>
#include <sys/socket.h>
#include <sys/stat.h>

#define MAXG 16
bool gel_on = true;
static struct G {
	char name[48];
	bool used, frozen, keep, visible, known; // known : une premiere mesure existe
	int nwin;
	double since, seen; // since : cachee et calme depuis ; seen : derniere mesure
	uint64_t cpu, wr, net;
} g[MAXG];
static uint64_t net_rx;
static bool reclaiming;
static double reclaim_next;

static const char *base(void) { return getenv("BUREAU_CG") ?: "/sys/fs/cgroup/applis"; }
static double delay(void) { const char *s = getenv("BUREAU_GEL_S"); return s ? atof(s) : 30; }
#define SAMPLE fmin(2.0, fmax(0.1, delay())) // entre deux mesures (les essais raccourcissent le delai)
static void path(char *p, size_t n, const char *name, const char *file) { snprintf(p, n, "%s/%s%s%s", base(), name, file ? "/" : "", file ? file : ""); }
static bool put(const char *name, const char *file, const char *v) {
	char p[256];
	path(p, sizeof p, name, file);
	int fd = open(p, O_WRONLY | O_CLOEXEC);
	if (fd < 0) return false;
	bool ok = write(fd, v, strlen(v)) == (ssize_t)strlen(v);
	close(fd);
	return ok;
}
static void freeze(struct G *a, bool on) {
	if (a->frozen == on) return;
	if (put(a->name, "cgroup.freeze", on ? "1" : "0")) a->frozen = on;
	else if (!on) a->frozen = false; // le groupe n'existe plus
	fprintf(stderr, "gel : %s %s\n", a->name, a->frozen ? "figee" : "reveillee");
}
static void wake(struct G *a) { freeze(a, false); a->since = now(); }
void gel_thaw_all(void) { // tous les groupes du dossier, y compris ceux d'un bureau precedent
	DIR *d = opendir(base());
	for (struct dirent *e; d && (e = readdir(d));) {
		if (e->d_name[0] == '.' || e->d_type != DT_DIR || strlen(e->d_name) >= sizeof g->name) continue;
		put(e->d_name, "cgroup.freeze", "0");
		char p[256];
		path(p, sizeof p, e->d_name, NULL);
		rmdir(p); // seulement s'il est vide
	}
	if (d) closedir(d);
	for (int i = 0; i < MAXG; i++) if (g[i].used) { g[i].frozen = false; g[i].since = now(); }
}
void gel_init(void) {
	mkdir(base(), 0755);
	put(".", "cgroup.subtree_control", "+memory"); // memory.current et memory.reclaim dans chaque groupe
	gel_thaw_all();
}

// --- lancement ----------------------------------------------------------------------
static const char *app_name(const char *const argv[]) { // NULL : une commande, pas une application
	if (strcmp(argv[0], "atelier") || !argv[1]) return NULL;
	if (strcmp(argv[1], "magasin")) return argv[1];
	return argv[2] && !strcmp(argv[2], "lancer") && argv[3] ? argv[3] : NULL;
}
// Une messagerie figee perd sa connexion : plus de notifications, et tout se recharge au retour.
static bool messaging(const char *name) {
	static const char *const list[] = {"discord", "slack", "telegram", "signal", "element", "teams", "whatsapp", "thunderbird"};
	for (size_t i = 0; i < sizeof list / sizeof *list; i++) if (strcasestr(name, list[i])) return true;
	return false;
}
void gel_job_launch(const char *const argv[]) {
	if (strstr(argv[0], "reboot") || strstr(argv[0], "poweroff")) gel_thaw_all(); // un groupe fige n'entend pas SIGTERM
	const char *n = app_name(argv);
	if (!n) return;
	// Une instance figee ne repondrait pas a la nouvelle demande (« Firefox est deja lance ») : on la reveille.
	size_t k = strlen(n);
	DIR *d = opendir(base());
	for (struct dirent *e; d && (e = readdir(d));)
		if (!strncmp(e->d_name, n, k) && e->d_name[k] == '-') put(e->d_name, "cgroup.freeze", "0");
	if (d) closedir(d);
	for (int i = 0; i < MAXG; i++) if (g[i].used && !strncmp(g[i].name, n, k) && g[i].name[k] == '-') { g[i].frozen = false; g[i].since = now(); }
}
void gel_job_join(const char *const argv[]) {
	const char *n = app_name(argv);
	if (!n) return;
	char name[48], p[256];
	snprintf(name, sizeof name, "%.30s-%d", n, (int)getpid());
	for (char *c = name; *c; c++) if (*c == '/' || *c == '.') *c = '_';
	path(p, sizeof p, name, NULL);
	if (!mkdir(p, 0755) || errno == EEXIST) put(name, "cgroup.procs", "0");
}

// --- groupes ------------------------------------------------------------------------
int gel_group(pid_t pid) {
	char p[64], s[512], *q;
	snprintf(p, sizeof p, "/proc/%d/cgroup", (int)pid);
	read_file(p, s, sizeof s);
	const char *dir = strrchr(base(), '/');
	if (!dir || !(q = strstr(s, "0::"))) return -1;
	char mark[64];
	snprintf(mark, sizeof mark, "%s/", dir);
	if (!(q = strstr(q, mark))) return -1;
	q += strlen(mark);
	q[strcspn(q, "/\n")] = 0;
	if (!*q || strlen(q) >= sizeof g->name) return -1;
	int free_at = -1;
	for (int i = 0; i < MAXG; i++) {
		if (g[i].used && !strcmp(g[i].name, q)) return i;
		if (!g[i].used && free_at < 0) free_at = i;
	}
	if (free_at >= 0) { g[free_at] = (struct G){.used = true, .since = now()}; snprintf(g[free_at].name, sizeof g->name, "%s", q); }
	return free_at;
}
bool gel_frozen(int i) { return i >= 0 && g[i].frozen; }
void gel_wake(const Win *w) {
	if (!w) return;
	int i = way_group(w);
	if (i >= 0) wake(&g[i]);
}
void gel_wake_pid(pid_t pid) { int i = gel_group(pid); if (i >= 0) wake(&g[i]); }

// --- visibilite : une fenetre est cachee si celles du dessus la recouvrent entierement ------------
static bool covered(Rect r, int from) {
	if (empty(r)) return true;
	for (int k = from; k < nopen; k++) {
		if (order[k]->min) continue;
		Rect o = order[k]->max ? order[k]->r : inset(order[k]->r, 12), i = intersect(r, o); // 12 : coins arrondis
		if (empty(i)) continue;
		return covered(rect(r.x, r.y, r.w, i.y - r.y), k + 1) && covered(rect(r.x, i.y + i.h, r.w, r.y + r.h - i.y - i.h), k + 1) &&
		       covered(rect(r.x, i.y, i.x - r.x, i.h), k + 1) && covered(rect(i.x + i.w, i.y, r.x + r.w - i.x - i.w, i.h), k + 1);
	}
	return false;
}
bool gel_hidden(const Win *w) {
	if (w->min) return true;
	int k = 0;
	while (k < nopen && order[k] != w) k++;
	return k < nopen && covered(intersect(w->r, rect(0, 0, W, H)), k + 1);
}
void gel_begin(void) { for (int i = 0; i < MAXG; i++) g[i].nwin = 0, g[i].visible = g[i].keep = false; }
void gel_window(int i, const Win *w, bool keep) {
	if (i < 0) return;
	g[i].keep |= keep;
	if (!w) return;
	g[i].nwin++;
	if (!gel_hidden(w)) g[i].visible = true;
}

// --- activite -----------------------------------------------------------------------
static bool playing(void) { // une application joue du son (on ne sait pas toujours laquelle : on ne fige personne)
	const char *root = getenv("BUREAU_ASOUND") ?: "/proc/asound";
	for (int c = 0; c < 6; c++) for (int d = 0; d < 8; d++) for (int s = 0; s < 8; s++) {
		char p[160], b[256];
		snprintf(p, sizeof p, "%s/card%d/pcm%dp/sub%d/status", root, c, d, s);
		if (!read_file(p, b, sizeof b)) break;
		if (strstr(b, "RUNNING") || strstr(b, "DRAINING")) return true;
	}
	return false;
}
static uint64_t field(const char *s, const char *key) { const char *q = strstr(s, key); return q ? strtoull(q + strlen(key), NULL, 10) : 0; }
#define MAXS 512
// Octets echanges par les connexions TCP du groupe (le noyau les compte par connexion).
static uint64_t tcp_bytes(const uint32_t *ino, int n) {
	if (!n) return 0;
	uint64_t sum = 0;
	int fd = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC, NETLINK_SOCK_DIAG);
	if (fd < 0) return 0;
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &(struct timeval){0, 100000}, sizeof(struct timeval));
	static char b[32768];
	for (int fam = 0; fam < 2; fam++) {
		struct { struct nlmsghdr h; struct inet_diag_req_v2 r; } q = {
			.h = {.nlmsg_len = sizeof q, .nlmsg_type = SOCK_DIAG_BY_FAMILY, .nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP},
			.r = {.sdiag_family = fam ? AF_INET6 : AF_INET, .sdiag_protocol = IPPROTO_TCP, .idiag_ext = 1 << (INET_DIAG_INFO - 1), .idiag_states = ~0u}};
		if (send(fd, &q, sizeof q, 0) != sizeof q) break;
		for (bool done = false; !done;) {
			ssize_t len = recv(fd, b, sizeof b, 0);
			if (len <= 0) break;
			for (struct nlmsghdr *h = (void *)b; NLMSG_OK(h, len); h = NLMSG_NEXT(h, len)) {
				if (h->nlmsg_type == NLMSG_DONE || h->nlmsg_type == NLMSG_ERROR) { done = true; break; }
				struct inet_diag_msg *m = NLMSG_DATA(h);
				bool mine = false;
				for (int i = 0; i < n && !mine; i++) mine = ino[i] == m->idiag_inode;
				if (!mine) continue;
				int rest = h->nlmsg_len - NLMSG_LENGTH(sizeof *m);
				for (struct rtattr *a = (void *)(m + 1); RTA_OK(a, rest); a = RTA_NEXT(a, rest))
					if (a->rta_type == INET_DIAG_INFO && RTA_PAYLOAD(a) >= offsetof(struct tcp_info, tcpi_bytes_received) + 8) {
						struct tcp_info t = {0};
						memcpy(&t, RTA_DATA(a), RTA_PAYLOAD(a) < sizeof t ? RTA_PAYLOAD(a) : sizeof t);
						sum += t.tcpi_bytes_acked + t.tcpi_bytes_received;
					}
			}
		}
	}
	close(fd);
	return sum;
}
// Un terminal ou un agent (Claude) : calme ne veut pas dire fini, on ne fige jamais.
static bool holds(int pid) {
	char p[64], s[1024];
	snprintf(p, sizeof p, "/proc/%d/stat", pid);
	if (!read_file(p, s, sizeof s)) return false;
	char *o = strchr(s, '('), *c = strrchr(s, ')');
	int tty = 0;
	if (!o || !c || sscanf(c + 1, " %*c %*d %*d %*d %d", &tty) != 1) return false;
	int major = tty >> 8 & 0xfff;
	return (major >= 136 && major <= 143) || !strncmp(o + 1, "claude", 6);
}
// Processeur, ecritures et reseau du groupe depuis la derniere mesure.
static bool busy(struct G *a, double t) {
	char p[256], s[4096];
	path(p, sizeof p, a->name, "cpu.stat");
	read_file(p, s, sizeof s);
	uint64_t cpu = field(s, "usage_usec "), wr = 0;
	static uint32_t ino[MAXS];
	int nino = 0;
	bool hold = false;
	path(p, sizeof p, a->name, "cgroup.procs");
	static char procs[8192];
	read_file(p, procs, sizeof procs);
	for (char *l = procs; *l;) {
		int pid = strtol(l, &l, 10);
		if (*l) l++;
		if (pid <= 0) continue;
		hold |= holds(pid);
		snprintf(p, sizeof p, "/proc/%d/io", pid);
		read_file(p, s, sizeof s);
		wr += field(s, "\nwrite_bytes: ");
		snprintf(p, sizeof p, "/proc/%d/fd", pid);
		DIR *d = opendir(p);
		for (struct dirent *e; d && (e = readdir(d)) && nino < MAXS;) {
			char link[64];
			ssize_t n = readlinkat(dirfd(d), e->d_name, link, sizeof link - 1);
			if (n > 8 && !strncmp(link, "socket:[", 8)) { link[n] = 0; ino[nino++] = strtoul(link + 8, NULL, 10); }
		}
		if (d) closedir(d);
	}
	uint64_t net = tcp_bytes(ino, nino);
	double dt = a->known ? t - a->seen : 0;
	// Seuils par seconde. Firefox au repos : 1,5 % d'un coeur.
	bool b = hold || dt <= 0 || (cpu - a->cpu) / dt > 80000 /* 8 % d'un coeur */ || (wr > a->wr && (wr - a->wr) / dt > 128 << 10) || (net > a->net && (net - a->net) / dt > 16 << 10);
	a->cpu = cpu; a->wr = wr; a->net = net; a->seen = t; a->known = true;
	return b;
}
static bool downloading(double t) { // tout ce qui arrive sur la machine, pour le trafic hors TCP (QUIC)
	static double last;
	static bool res;
	if (t - last < SAMPLE * 0.9) return res;
	char s[4096];
	read_file(getenv("BUREAU_NETDEV") ?: "/proc/net/dev", s, sizeof s);
	uint64_t rx = 0;
	for (char *l = strchr(s, '\n'); l; l = strchr(l + 1, '\n')) {
		char *c = strchr(l + 1, ':'), *n = l + 1;
		while (*n == ' ') n++;
		if (c && strncmp(n, "lo:", 3)) rx += strtoull(c + 1, NULL, 10);
	}
	res = last > 0 && rx > net_rx && (rx - net_rx) / (t - last) > 96 << 10;
	net_rx = rx; last = t;
	return res;
}

// --- memoire ------------------------------------------------------------------------
static long avail_pct(void) {
	char s[2048];
	read_file("/proc/meminfo", s, sizeof s);
	uint64_t all = field(s, "MemTotal:");
	return all ? (long)(field(s, "MemAvailable:") * 100 / all) : 100;
}
static void reclaim(void) { // dans un processus copie : le noyau peut y mettre plusieurs secondes
	for (int i = 0; i < MAXG; i++) {
		if (!g[i].used || !g[i].frozen) continue;
		for (int n = 0, stuck = 0; n < 64 && stuck < 3 && avail_pct() < 25; n++)
			if (!put(g[i].name, "memory.reclaim", "16M")) { if (errno != EAGAIN) break; stuck++; } // EAGAIN : reprise partielle
	}
}
static void reclaimed(char *out, int status, int arg) { (void)out; (void)status; (void)arg; reclaiming = false; }

void gel_end(void) {
	double t = now();
	for (int i = 0; i < MAXG; i++) {
		struct G *a = &g[i];
		if (!a->used) continue;
		if (!gel_on || a->visible || a->keep || !a->nwin || messaging(a->name)) {
			freeze(a, false);
			a->since = t; a->known = false;
		} else if (!a->frozen && t - a->seen >= SAMPLE) {
			bool sound = playing(), active = busy(a, t), down = downloading(t);
			if (sound || active || down) a->since = t;
			else if (t - a->since >= delay()) freeze(a, true);
		}
		if (!a->nwin) { // plus de fenetre : le groupe s'en va des qu'il est vide
			static double next;
			if (t < next) continue;
			next = t + SAMPLE;
			char p[256];
			path(p, sizeof p, a->name, NULL);
			if (!rmdir(p) || errno == ENOENT) a->used = false;
		}
	}
	static double sweep;
	if (t >= sweep) { // groupes vides : application jamais connectee, ou laissee par un bureau precedent
		sweep = t + 2;
		DIR *d = opendir(base());
		for (struct dirent *e; d && (e = readdir(d));) {
			if (e->d_name[0] == '.' || e->d_type != DT_DIR) continue;
			char p[512];
			path(p, sizeof p, e->d_name, NULL);
			rmdir(p); // refuse tant qu'il reste un processus
		}
		if (d) closedir(d);
	}
	if (!reclaiming && t >= reclaim_next) {
		reclaim_next = t + 20;
		for (int i = 0; i < MAXG; i++) if (g[i].used && g[i].frozen && avail_pct() < 25) { reclaiming = true; job_call(reclaim, reclaimed, 0); break; }
	}
}
int gel_timeout(void) {
	if (!gel_on) return -1;
	for (int i = 0; i < MAXG; i++) if (g[i].used && g[i].nwin && !g[i].visible && !g[i].keep && !g[i].frozen && !messaging(g[i].name)) return SAMPLE * 1000;
	return -1;
}
