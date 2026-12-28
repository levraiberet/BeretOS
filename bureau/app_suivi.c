// Gestionnaire des taches, comme sous Windows 11 : rail a gauche, Processus (applications et arriere-plan), Performances,
// Services. Les processus et la puce graphique ne sont lus que fenetre visible et sur la page qui les montre.
#include "app_commun.h"
#include "gel.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/perf_event.h>
#include <signal.h>
#include <sys/syscall.h>
#include <xkbcommon/xkbcommon-keysyms.h>

enum { P_CPU, P_MEM, P_TEMP, P_WATT, P_NET, P_DISK, P_GPU, P_COUNT }; // la barre ouvre P_TEMP (suivi_select)
enum { T_PROC, T_PERF, T_SERV, T_COUNT };
enum { Z_TAB = 1, Z_PAGE, Z_ROW, Z_FOLD, Z_KILL, Z_SORT, Z_SEARCH, Z_RESTART, Z_MENU, Z_ASK };
enum { R_HEAD, R_APP, R_WIN, R_GROUP, R_PROC };
#define ROW 32
#define TOP 56 // titre de la page, recherche, Fin de tache
#define COLHEAD 46
#define MAXR 768

typedef struct { int kind, key, pid, depth, fold; char name[64]; float cpu, io; long rss; const Win *win; bool paused, nometer; } Row; // fold : 0 rien, 1 replie, 2 deplie
static int tab, res, sel; // sel : cle de la ligne choisie (pid, ou negative pour un groupe)
static char note[120], filter[40];
static int note_age; // le message de la barre s'efface seul
static Proc *procs;
static int nprocs, nrows, sortk = 2; // 0 nom, 1 PID, 2 processeur, 3 memoire, 4 disque
static bool rising;
static Row rows[MAXR];
static unsigned folds[32]; // cles depliees (positives ou negatives), 0 : libre
static Menu menu;
static Ask ask;

void suivi_select(int p) { tab = T_PERF; res = iclamp(p, 0, P_COUNT - 1); }

static bool unfolded(int key) { for (int i = 0; i < 32; i++) if (folds[i] == (unsigned)key) return true; return false; }
static void fold(int key) {
	for (int i = 0; i < 32; i++) if (folds[i] == (unsigned)key) { folds[i] = 0; return; }
	for (int i = 0; i < 32; i++) if (!folds[i]) { folds[i] = key; return; }
}
static int hash(const char *s) { unsigned h = 5381; while (*s) h = h * 33 + (uint8_t)*s++; return -(int)(h % 1000000000u) - 1000; }

// --- processus ---------------------------------------------------------------------------------
static int find(int pid) { for (int i = 0; i < nprocs; i++) if (procs[i].pid == pid) return i; return -1; }
static bool is_shell(int i) { return procs[i].ppid == getpid() && procs[i].sid == procs[i].pid && procs[i].tty; } // onglet du Terminal
static int root_of(int pid) { // le premier processus de l'application : juste sous le bureau (ou sous le shell du Terminal)
	int i = find(pid);
	for (int n = 0; i >= 0 && n < 40; n++) {
		int up = find(procs[i].ppid);
		if (up < 0 || procs[up].pid <= 1 || procs[up].pid == getpid() || is_shell(up)) break;
		i = up;
	}
	return i;
}
static void add_proc(Row *r, int i) { // processeur : part de toute la machine, comme sous Windows
	r->cpu += procs[i].cpu / imax(1, sys.cores); r->rss += procs[i].rss; r->io += procs[i].io;
}
static int cmp(const void *a, const void *b) {
	const Row *x = a, *y = b;
	int r = sortk == 0 ? strcasecmp(x->name, y->name) : sortk == 1 ? x->pid - y->pid : sortk == 3 ? (x->rss > y->rss) - (x->rss < y->rss)
		: sortk == 4 ? (x->io > y->io) - (x->io < y->io) : (x->cpu > y->cpu) - (x->cpu < y->cpu);
	if (!r && (sortk == 2 || sortk == 4)) r = (x->rss > y->rss) - (x->rss < y->rss);
	if (!r) r = x->pid - y->pid;
	return rising ? r : -r;
}
static void push(const Row *r) { if (nrows < MAXR) rows[nrows++] = *r; }
static void leaf(int i, int depth) {
	Row r = {.kind = R_PROC, .key = procs[i].pid, .pid = procs[i].pid, .depth = depth, .paused = gel_frozen(gel_group(procs[i].pid))};
	snprintf(r.name, sizeof r.name, "%s", procs[i].pid == getpid() ? "Bureau BeretOS" : procs[i].name);
	add_proc(&r, i);
	push(&r);
}
static bool wanted(const char *name, int pid) {
	char p[16];
	snprintf(p, sizeof p, "%d", pid);
	return !filter[0] || strcasestr(name, filter) || !strncmp(p, filter, strlen(filter));
}
static void arrange(void) {
	static Row top[MAXR];
	static int owner[4096], members[4096];
	nrows = 0;
	int np = imin(nprocs, 4096), na = 0;
	for (int i = 0; i < np; i++) owner[i] = -1;
	// les applications : une ligne par programme qui a une fenetre
	for (int k = 0; k < nopen && na < MAXR; k++) {
		Win *w = order[k];
		if (w->fixed) continue;
		int pid = way_pid(w), at = pid ? root_of(pid) : -1;
		bool dup = false;
		for (int a = 0; a < na; a++) dup |= at >= 0 ? top[a].pid == procs[at].pid : !pid && top[a].win && top[a].win->app == w->app;
		if (dup) continue;
		Row r = {.kind = R_APP, .win = w, .nometer = at < 0, .paused = gel_frozen(way_group(w))};
		r.pid = at >= 0 ? procs[at].pid : 0;
		r.key = r.pid ? r.pid : hash(w->app->name);
		const App *m = w->app; // nom de l'application plutot que le titre de la fenetre
		if (pid) for (int i = 0, n = app_count(); i < n; i++) { const App *c = app_at(i); if (c && c->img && m->img && !strcmp(c->img, m->img)) { m = c; break; } }
		snprintf(r.name, sizeof r.name, "%.63s", m->name);
		if (at >= 0 && !strncmp(procs[at].name, "passerelle", 10)) snprintf(r.name, sizeof r.name, "%.63s", w->app->name);
		if (at >= 0) owner[at] = na;
		if (w->app == &app_terminal) for (int i = 0; i < np; i++) if (is_shell(i)) { owner[i] = na; r.nometer = false; }
		top[na++] = r;
	}
	for (int pass = 0; pass < 16; pass++) { // les descendants suivent
		bool more = false;
		for (int i = 0; i < np; i++) {
			if (owner[i] >= 0) continue;
			int up = find(procs[i].ppid);
			if (up >= 0 && up < np && owner[up] >= 0) { owner[i] = owner[up]; more = true; }
		}
		if (!more) break;
	}
	for (int i = 0; i < np; i++) if (owner[i] >= 0) add_proc(&top[owner[i]], i);
	int shown = 0;
	for (int a = 0; a < na; a++) if (wanted(top[a].name, top[a].pid)) top[shown++] = top[a];
	na = shown;
	qsort(top, na, sizeof *top, cmp);
	Row head = {.kind = R_HEAD};
	snprintf(head.name, sizeof head.name, "Applications (%d)", na);
	push(&head);
	for (int a = 0; a < na; a++) {
		Row r = top[a];
		int at = r.pid ? find(r.pid) : -1, own = -1, count = 0;
		if (at >= 0) own = owner[at];
		else if (r.win->app == &app_terminal) for (int i = 0; i < np && own < 0; i++) if (is_shell(i)) own = owner[i];
		if (own >= 0) for (int i = 0; i < np; i++) if (owner[i] == own) members[count++] = i;
		r.fold = count > 1 || (count == 1 && !r.pid) ? unfolded(r.key) ? 2 : 1 : 0;
		push(&r);
		if (r.fold == 2) for (int c = 0; c < count; c++) leaf(members[c], 1);
	}
	// l'arriere-plan : un groupe par nom de programme
	static Row bg[MAXR];
	int nb = 0, total = 0;
	for (int i = 0; i < np; i++) {
		if (owner[i] >= 0) continue;
		const char *name = procs[i].pid == getpid() ? "Bureau BeretOS" : procs[i].name;
		if (!wanted(name, procs[i].pid)) continue;
		total++;
		int k = 0;
		while (k < nb && strcmp(bg[k].name, name)) k++;
		if (k == nb) {
			if (nb == MAXR) continue;
			bg[nb] = (Row){.kind = R_PROC, .key = procs[i].pid, .pid = procs[i].pid, .paused = gel_frozen(gel_group(procs[i].pid))};
			snprintf(bg[nb++].name, sizeof bg->name, "%s", name);
		} else if (bg[k].kind == R_PROC) { bg[k].kind = R_GROUP; bg[k].key = hash(name); }
		add_proc(&bg[k], i);
		members[i] = k;
	}
	static int count[MAXR];
	memset(count, 0, sizeof count);
	for (int i = 0; i < np; i++) if (owner[i] < 0) for (int k = 0; k < nb; k++) if (!strcmp(bg[k].name, procs[i].pid == getpid() ? "Bureau BeretOS" : procs[i].name)) { count[k]++; members[i] = k; break; }
	for (int k = 0; k < nb; k++) bg[k].win = (void *)(intptr_t)(k + 1); // garde son rang a travers le tri
	qsort(bg, nb, sizeof *bg, cmp);
	snprintf(head.name, sizeof head.name, "Processus en arrière-plan (%d)", total);
	push(&head);
	for (int b = 0; b < nb; b++) {
		Row r = bg[b];
		int k = (int)(intptr_t)r.win - 1;
		r.win = NULL;
		if (r.kind == R_PROC) { push(&r); continue; }
		r.pid = 0;
		r.fold = unfolded(r.key) ? 2 : 1;
		char base[48];
		snprintf(base, sizeof base, "%.47s", r.name);
		snprintf(r.name, sizeof r.name, "%.47s (%d)", base, count[k]);
		push(&r);
		if (r.fold == 2) for (int i = 0; i < np; i++) if (owner[i] < 0 && members[i] == k && wanted(base, procs[i].pid)) leaf(i, 1);
	}
}
static void refresh(void) { nprocs = sys_procs(&procs); arrange(); }
static Row *chosen(void) { for (int i = 0; i < nrows; i++) if (rows[i].kind != R_HEAD && rows[i].key == sel) return &rows[i]; return NULL; }

// --- fin de tache --------------------------------------------------------------------------------
static bool needed(int pid) {
	if (pid <= 1 || pid == getpid()) return true;
	int i = find(pid);
	return i >= 0 && !strcmp(procs[i].name, "watchdog"); // sans lui la machine redemarre
}
static bool force;
static void stop_tree(int pid) { // les enfants d'abord
	for (int i = 0; i < nprocs; i++) if (procs[i].ppid == pid) stop_tree(procs[i].pid);
	if (needed(pid)) return;
	wm_expect_exit();
	gel_wake_pid(pid); // un processus fige n'entend pas SIGTERM
	if (kill(pid, force ? SIGKILL : SIGTERM) && errno != ESRCH) snprintf(note, sizeof note, "Arrêt impossible : refusé");
}
static void end_row(const Row *r) {
	note[0] = 0, note_age = 0;
	if (r->kind == R_APP) {
		if (!r->pid) { wm_request_close((Win *)r->win); refresh(); return; } // application du bureau : sa fenetre
		stop_tree(r->pid);
	} else if (r->kind == R_GROUP) {
		for (int i = 0; i < nprocs; i++) if (hash(procs[i].name) == r->key) { if (needed(procs[i].pid)) snprintf(note, sizeof note, "BeretOS a besoin de ce processus."); else stop_tree(procs[i].pid); }
	} else {
		if (needed(r->pid)) { snprintf(note, sizeof note, "BeretOS a besoin de ce processus."); return; }
		stop_tree(r->pid);
	}
	if (!note[0]) snprintf(note, sizeof note, "Fin demandée : %.60s", r->name);
	refresh();
}
static void command(int c) { // 1 : fin de tache, 2 : forcer
	Row *r = chosen();
	if (!r) return;
	force = c == 2;
	if (r->kind == R_APP) { end_row(r); return; } // comme Windows : sans question
	if (r->pid && needed(r->pid)) { snprintf(note, sizeof note, "BeretOS a besoin de ce processus."); return; }
	char t[200];
	snprintf(t, sizeof t, "%s\n%s", r->name, force ? "Il sera tué sans pouvoir enregistrer." : "Il lui sera demandé de se terminer.");
	ask_open(&ask, c, "Mettre fin à la tâche ?", t, "Fin de tâche", true);
}

// --- services ------------------------------------------------------------------------------------
static struct { const char *name, *match, *what; bool restart; int pid; } serv[] = {
	{"sshd", "sshd", "Connexion à distance (SSH)", true, 0}, {"udhcpc", "udhcpc", "Adresse réseau automatique", true, 0},
	{"ntpd", "ntpd", "Heure par Internet", true, 0}, {"syslogd", "syslogd", "Journal des événements", true, 0},
	{"acpid", "acpid", "Bouton d'alimentation", true, 0}, {"thermal", "thermal.sh", "Protection contre la surchauffe", true, 0},
	{"watchdog", "watchdog", "Redémarre la machine si elle se bloque", false, 0}, {"wpa_supplicant", "wpa_supplicant", "Wi-Fi", false, 0},
	{"bureau", "beretos-bureau", "Ce bureau", false, 0}};
#define NSERV ((int)(sizeof serv / sizeof *serv))
static void read_services(void) {
	for (int i = 0; i < NSERV; i++) serv[i].pid = 0;
	DIR *d = opendir("/proc");
	for (struct dirent *e; d && (e = readdir(d));) {
		if (!isdigit((unsigned char)e->d_name[0])) continue;
		char p[300], b[512];
		snprintf(p, sizeof p, "/proc/%s/cmdline", e->d_name);
		int n = read_file(p, b, sizeof b);
		if (n <= 0) continue;
		char *a = strrchr(b, '/'), *next = b + strlen(b) + 1;
		a = a ? a + 1 : b;
		if (!strcmp(a, "sh") || !strcmp(a, "busybox")) { // un script : son nom est l'argument
			if (next >= b + n) continue;
			char *s = strrchr(next, '/');
			a = s ? s + 1 : next;
		}
		for (int i = 0; i < NSERV; i++) if (!serv[i].pid && !strcmp(a, serv[i].match)) serv[i].pid = atoi(e->d_name);
	}
	if (d) closedir(d);
}

// --- puce graphique (i915) : compteurs d'occupation du pilote ------------------------------------
static int gpu_fd[2] = {-1, -1}, gpu_mhz, gpu_max;
static float gpu_h[2][HIST];
static uint64_t gpu_last[2];
static double gpu_t;
static int num(const char *path) { char b[32]; read_file(path, b, sizeof b); return atoi(b); }
static bool gpu_there(void) { static int t; if (!t) t = num("/sys/class/drm/card0/gt_max_freq_mhz") > 0 ? 1 : -1; return t > 0; }
static void gpu_sample(void) {
	static const char *const ev[] = {"rcs0-busy", "vcs0-busy"};
	double t = now(), dt = t - gpu_t;
	gpu_t = t;
	gpu_mhz = num("/sys/class/drm/card0/gt_cur_freq_mhz"); gpu_max = num("/sys/class/drm/card0/gt_max_freq_mhz");
	for (int k = 0; k < 2; k++) {
		if (gpu_fd[k] < 0) {
			char p[120], b[64];
			struct perf_event_attr a = {.size = sizeof a, .type = num("/sys/bus/event_source/devices/i915/type")};
			snprintf(p, sizeof p, "/sys/bus/event_source/devices/i915/events/%s", ev[k]);
			if (!a.type || !read_file(p, b, sizeof b) || !strchr(b, '=')) continue;
			a.config = strtoull(strchr(b, '=') + 1, NULL, 0);
			gpu_fd[k] = syscall(SYS_perf_event_open, &a, -1, 0, -1, PERF_FLAG_FD_CLOEXEC);
			gpu_last[k] = 0;
		}
		uint64_t v = 0;
		float pct = 0;
		if (gpu_fd[k] >= 0 && read(gpu_fd[k], &v, 8) == 8) {
			if (gpu_last[k] && dt > 0 && dt < 10 && v >= gpu_last[k]) pct = fminf(100, (v - gpu_last[k]) / dt / 1e7);
			gpu_last[k] = v;
		}
		memmove(gpu_h[k], gpu_h[k] + 1, (HIST - 1) * sizeof(float));
		gpu_h[k][HIST - 1] = pct;
	}
}
static void gpu_close(void) { for (int k = 0; k < 2; k++) { if (gpu_fd[k] >= 0) close(gpu_fd[k]); gpu_fd[k] = -1; } }

// --- performances --------------------------------------------------------------------------------
static bool wireless(void) { char p[96]; snprintf(p, sizeof p, "/sys/class/net/%s/phy80211", sys.ifc); return sys.ifc[0] == 'w' || !access(p, F_OK); }
static const char *res_name(int p) {
	static const char *const n[] = {"Processeur", "Mémoire", "Température", "Énergie", "Ethernet", "Disque", "Carte graphique"};
	return p == P_NET && wireless() ? "Wi-Fi" : n[p];
}
static const enum Icon res_icon[P_COUNT] = {I_CPU, I_MEM, I_TEMP, I_BOLT, I_NET, I_DISK, I_GPU};
static const int res_order[P_COUNT] = {P_CPU, P_MEM, P_DISK, P_NET, P_GPU, P_TEMP, P_WATT};
static int listed_res(int *out) {
	int n = 0;
	for (int i = 0; i < P_COUNT; i++) if (res_order[i] != P_GPU || gpu_there()) out[n++] = res_order[i];
	return n;
}
static const float *series(int p, int k) {
	static const int a[] = {S_CPU, S_MEM, S_TEMP, S_WATT, S_RX, S_READ}, b[] = {-1, -1, -1, -1, S_TX, S_WRITE};
	if (p == P_GPU) return gpu_h[k];
	int s = k ? b[p] : a[p];
	return s < 0 ? NULL : sys.h[s];
}
static void rate(char *b, size_t n, double v) { char t[24]; fmt_bytes(t, sizeof t, v); snprintf(b, n, "%s/s", t); }
static void value(int p, char *b, size_t n) {
	char x[24], y[24];
	switch (p) {
	case P_CPU:
		if (sys.mhz) snprintf(b, n, "%.0f %%  %d,%02d GHz", sys_last(S_CPU), sys.mhz / 1000, sys.mhz % 1000 / 10);
		else snprintf(b, n, "%.0f %%", sys_last(S_CPU));
		break;
	case P_MEM:
		fmt_bytes(x, sizeof x, (sys.mem_total - sys.mem_avail) * 1024.0); fmt_bytes(y, sizeof y, sys.mem_total * 1024.0);
		snprintf(b, n, "%s / %s", x, y);
		break;
	case P_TEMP: if (sys_last(S_TEMP) > 0) snprintf(b, n, "%.0f °C", sys_last(S_TEMP)); else snprintf(b, n, "Sans capteur"); break;
	case P_WATT:
		snprintf(b, n, "%.1f W", sys_last(S_WATT));
		for (char *c = b; *c; c++) if (*c == '.') *c = ',';
		break;
	case P_NET: rate(b, n, sys_last(S_RX) + sys_last(S_TX)); break;
	case P_DISK: rate(b, n, sys_last(S_READ) + sys_last(S_WRITE)); break;
	default: snprintf(b, n, "%.0f %%", gpu_h[0][HIST - 1]);
	}
}
static float peak(const float *a, const float *b) {
	float m = 0;
	for (int i = 0; i < HIST; i++) m = fmaxf(m, fmaxf(a[i], b[i]));
	float top = 64 * 1024;
	while (top < m) top *= 2;
	return top;
}
static float ceiling_of(int p) { return p == P_TEMP ? 110 : p == P_WATT ? 40 : p == P_NET || p == P_DISK ? peak(series(p, 0), series(p, 1)) : 100; }
static void curve(Rect r, const float *h, int count, float max, Color c, bool area) {
	float step = (float)r.w / (HIST - 1), px = 0, py = 0;
	int from = HIST - count;
	Rect old = gfx_clip(r);
#define Y(i) (r.y + r.h - 1 - fminf(1, h[i] / max) * (r.h - 3))
	if (area) for (int x = r.x + (int)(from * step); x < r.x + r.w; x++) {
		float f = (x - r.x) / step;
		int i = imin((int)f, HIST - 2);
		int y = i < from ? r.y + r.h : (int)(Y(i) + (Y(i + 1) - Y(i)) * (f - i));
		fill(rect(x, y, 1, r.y + r.h - y), T.soft);
	}
	for (int i = from; i < HIST; i++) {
		float x = r.x + i * step, y = Y(i);
		if (i > from) line(px, py, x, y, 1.6f, c);
		px = x; py = y;
	}
#undef Y
	gfx_unclip(old);
}
typedef struct { int x0, x, y, right; } Facts; // chiffres sous le graphique, a la ligne quand la place manque
static void fact(Facts *f, const char *label, const char *v) {
	int w = imax(imax(text_w(F_REG, 12, label), text_w(F_BOLD, 18, v)) + 36, 108);
	if (f->x > f->x0 && f->x + w > f->right) { f->x = f->x0; f->y += 50; }
	text(rect(f->x, f->y, w, 16), LEFT, F_REG, 12, T.dim, label);
	text(rect(f->x, f->y + 18, imin(w, f->right - f->x), 24), LEFT, F_BOLD, 18, T.text, v);
	f->x += w;
}
static const char *model(int p) {
	static char disk[96], gpu[40], net[96];
	if (p == P_CPU) return sys.cpu_name;
	if (p == P_DISK) {
		if (!disk[0] && sys.disk[0]) { char q[96]; snprintf(q, sizeof q, "/sys/block/%s/device/model", sys.disk); read_file(q, disk, sizeof disk); disk[strcspn(disk, "\n")] = 0; }
		return disk;
	}
	if (p == P_NET) { snprintf(net, sizeof net, "%s", wireless() && sys.wifi[0] ? sys.wifi : sys.ifc); return net; }
	if (p == P_GPU) { if (!gpu[0]) snprintf(gpu, sizeof gpu, "Intel (intégrée)"); return gpu; }
	return "";
}
static int nthreads;
static void draw_res(Rect r) {
	char b[96], c[48];
	int p = res;
	text(rect(r.x, r.y, r.w / 2, 36), LEFT, F_BOLD, 24, T.text, res_name(p));
	text(rect(r.x + r.w / 3, r.y + 4, r.w * 2 / 3, 32), RIGHT, F_REG, 14, T.dim, model(p));
	int cores = p == P_CPU && r.h > 380 ? 62 : 0;
	Rect g = rect(r.x, r.y + 60, r.w, iclamp(r.h - 60 - 24 - 112 - cores, 70, 420));
	static const char *const unit[] = {"Utilisation en %", "Mémoire utilisée", "Température (°C)", "Puissance (W)", "Débit", "Débit de transfert", "3D en %"};
	text(rect(g.x, g.y - 20, g.w / 2, 18), LEFT, F_REG, 12, T.dim, unit[p]);
	float max = ceiling_of(p);
	if (p == P_NET || p == P_DISK) rate(c, sizeof c, max);
	else if (p == P_MEM) fmt_bytes(c, sizeof c, sys.mem_total * 1024.0);
	else snprintf(c, sizeof c, "%.0f%s", max, p == P_TEMP ? " °C" : p == P_WATT ? " W" : " %");
	text(rect(g.x + g.w / 2, g.y - 20, g.w / 2, 18), RIGHT, F_REG, 12, T.dim, c);
	fill_round(g, 4, C_ALL, T.field);
	for (int i = 1; i < 5; i++) fill(rect(g.x, g.y + g.h * i / 5, g.w, 1), T.line);
	for (int i = 1; i < 8; i++) fill(rect(g.x + g.w * i / 8, g.y, 1, g.h), T.line);
	if (p == P_TEMP) { // seuil de la protection thermique
		int y = g.y + g.h - 1 - 88.f / max * (g.h - 3);
		fill(rect(g.x, y, g.w, 1), T.danger);
		text_at(F_REG, 12, g.x + 8, y - 5, T.danger, "Limite 88 °C");
	}
	int count = p == P_GPU ? HIST : sys.n;
	curve(g, series(p, 0), count, max, T.accent, true);
	if (p == P_NET || p == P_DISK) curve(g, series(p, 1), count, max, T.dim, false);
	stroke_round(g, 4, T.dim);
	int y = g.y + g.h + 6;
	snprintf(c, sizeof c, "%d secondes", HIST * 2);
	text(rect(r.x, y, 120, 18), LEFT, F_REG, 12, T.dim, c);
	text(rect(r.x + r.w - 40, y, 40, 18), RIGHT, F_REG, 12, T.dim, "0");
	y += 26;
	if (cores) {
		int n = imax(1, sys.cores), w = (r.w - (n - 1) * 12) / n;
		for (int i = 0; i < sys.cores; i++) {
			int x = r.x + i * (w + 12);
			snprintf(b, sizeof b, "Cœur %d", i + 1);
			if (w >= 90) text(rect(x, y, w, 18), LEFT, F_REG, 12, T.dim, b); // beaucoup de coeurs : les barres seules
			snprintf(b, sizeof b, "%.0f %%", sys.core[i]);
			if (w >= 44) text(rect(x, y, w, 18), RIGHT, F_BOLD, 12, T.text, b);
			fill_round(rect(x, y + 24, w, 6), 3, C_ALL, T.hover);
			int f = w * sys.core[i] / 100;
			if (f >= 6) fill_round(rect(x, y + 24, f, 6), 3, C_ALL, T.accent);
		}
		y += cores - 14;
	}
	Facts f = {r.x, r.x, y, r.x + r.w};
	switch (p) {
	case P_CPU: {
		snprintf(b, sizeof b, "%.0f %%", sys_last(S_CPU)); fact(&f, "Utilisation", b);
		if (sys.mhz) { snprintf(b, sizeof b, "%d,%02d GHz", sys.mhz / 1000, sys.mhz % 1000 / 10); fact(&f, "Vitesse", b); }
		int top = num("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq") / 1000;
		if (top) { snprintf(b, sizeof b, "%d,%02d GHz", top / 1000, top % 1000 / 10); fact(&f, "Vitesse maximale", b); }
		if (nthreads) { snprintf(b, sizeof b, "%d", nthreads); fact(&f, "Threads", b); }
		snprintf(b, sizeof b, "%d", sys.cores); fact(&f, "Processeurs logiques", b);
		snprintf(b, sizeof b, "%d:%02d:%02d:%02d", (int)sys.uptime / 86400, (int)sys.uptime % 86400 / 3600, (int)sys.uptime % 3600 / 60, (int)sys.uptime % 60);
		fact(&f, "Durée de fonctionnement", b);
		break;
	}
	case P_MEM: {
		char m[4096];
		read_file("/proc/meminfo", m, sizeof m);
		char *k = strstr(m, "\nCached:");
		fmt_bytes(b, sizeof b, (sys.mem_total - sys.mem_avail) * 1024.0); fact(&f, "Utilisée", b);
		fmt_bytes(b, sizeof b, sys.mem_avail * 1024.0); fact(&f, "Disponible", b);
		if (k) { fmt_bytes(b, sizeof b, strtol(k + 8, NULL, 10) * 1024.0); fact(&f, "En cache", b); }
		fmt_bytes(b, sizeof b, (sys.swap_total - sys.swap_free) * 1024.0); fact(&f, "Compressée", b);
		fmt_bytes(b, sizeof b, sys.mem_total * 1024.0); fact(&f, "Installée", b);
		break;
	}
	case P_TEMP: {
		bool hot = !strncmp(sys.thermal, "BRIDE", 5);
		fact(&f, "Vitesse", hot ? "Réduite pour refroidir" : "Normale");
		char *last = strstr(sys.thermal, "derniere a ");
		if (last) fact(&f, "Dernière alerte", last + 11);
		break;
	}
	case P_WATT: {
		static const char *const modes[] = {"Silencieux", "Équilibré", "Performance"};
		float sum = 0, top = 0;
		for (int i = HIST - sys.n + 1; i < HIST; i++) { sum += sys.h[S_WATT][i]; top = fmaxf(top, sys.h[S_WATT][i]); }
		snprintf(b, sizeof b, "%.1f W", sys.n > 1 ? sum / (sys.n - 1) : 0); b[strcspn(b, ".")] = ',';
		fact(&f, "Moyenne", b);
		snprintf(b, sizeof b, "%.1f W", top); b[strcspn(b, ".")] = ',';
		fact(&f, "Maximum", b);
		fact(&f, "Mode", modes[power_mode]);
		break;
	}
	case P_NET:
		rate(b, sizeof b, sys_last(S_RX)); fact(&f, "Réception", b);
		rate(b, sizeof b, sys_last(S_TX)); fact(&f, "Envoi (trait gris)", b);
		fact(&f, "Adresse IPv4", sys.ip[0] ? sys.ip : "Aucune");
		fact(&f, "Carte", sys.ifc[0] ? sys.ifc : "Aucune");
		break;
	case P_DISK: {
		rate(b, sizeof b, sys_last(S_READ)); fact(&f, "Lecture", b);
		rate(b, sizeof b, sys_last(S_WRITE)); fact(&f, "Écriture (trait gris)", b);
		fmt_bytes(b, sizeof b, sys.disk_total - sys.disk_used); fact(&f, "Libre", b);
		fmt_bytes(b, sizeof b, sys.disk_total); fact(&f, "Capacité", b);
		char q[96];
		snprintf(q, sizeof q, "/sys/block/%s/queue/rotational", sys.disk);
		if (sys.disk[0]) fact(&f, "Type", num(q) ? "Disque dur" : "SSD");
		break;
	}
	case P_GPU:
		snprintf(b, sizeof b, "%.0f %%", gpu_h[0][HIST - 1]); fact(&f, "3D", b);
		snprintf(b, sizeof b, "%.0f %%", gpu_h[1][HIST - 1]); fact(&f, "Décodage vidéo", b);
		snprintf(b, sizeof b, "%d MHz", gpu_mhz); fact(&f, "Fréquence", b);
		snprintf(b, sizeof b, "%d MHz", gpu_max); fact(&f, "Fréquence maximale", b);
		break;
	}
}
static void draw_perf(Rect r) {
	int list[P_COUNT], n = listed_res(list), lw = r.w >= 640 ? 220 : 60;
	int step = iclamp(r.h / imax(1, n), 34, 62), y = r.y;
	for (int k = 0; k < n; k++, y += step) {
		int p = list[k];
		Rect b = rect(r.x + 8, y, lw - 12, step - 4);
		bool h = ui_zone(b, Z_PAGE, p);
		if (p == res) fill_round(b, 5, C_ALL, T.soft); else if (h) fill_round(b, 5, C_ALL, T.hover);
		if (lw == 60) { icon(res_icon[p], b.x + b.w / 2, b.y + b.h / 2, 20, p == res ? T.text : T.dim); continue; }
		Rect g = rect(b.x + 8, b.y + (b.h - imin(44, b.h - 6)) / 2, 64, imin(44, b.h - 6));
		fill_round(g, 3, C_ALL, T.field);
		curve(g, series(p, 0), p == P_GPU ? HIST : sys.n, ceiling_of(p), T.accent, false);
		stroke_round(g, 3, T.dim);
		char v[64];
		value(p, v, sizeof v);
		int mid = b.y + b.h / 2;
		text(rect(b.x + 82, mid - 19, b.w - 84, 20), LEFT, F_BOLD, 14, T.text, res_name(p));
		text(rect(b.x + 82, mid + 1, b.w - 84, 18), LEFT, F_REG, 12, T.dim, v);
	}
	draw_res(rect(r.x + lw + 16, r.y, r.w - lw - 36, r.h - 12));
}

// --- liste des processus ---------------------------------------------------------------------------
static void heat(Rect r, double v) { // plus la mesure est forte, plus la case est grise
	int a = iclamp((int)(v * 90), 0, 90);
	dim_round(rect(r.x + 1, r.y + 1, r.w - 2, r.h - 2), 0, T.accent, 8 + a);
}
typedef struct { int name, state, pid, cpu, mem, disk, end; } Cols; // bords gauches ; 0 : colonne absente
static Cols cols(Rect r) {
	Cols c = {.name = r.x, .end = r.x + r.w - 12};
	c.disk = c.end - 86; c.mem = c.disk - 92; c.cpu = c.mem - 86;
	if (r.w >= 620) c.pid = c.cpu - 62;
	if (r.w >= 720) c.state = c.pid - 88;
	return c;
}
static const char *const headings[] = {"Nom", "PID", "Processeur", "Mémoire", "Disque"};
static void column(Rect h, int k, const char *total) {
	if (ui_zone(h, Z_SORT, k)) fill_round(h, 4, C_ALL, T.hover);
	bool on = sortk == k;
	if (on) icon(rising ? I_FOLD : I_DOWN, k ? h.x + h.w / 2 : h.x + 20, h.y + 7, 10, T.text);
	if (total) text(rect(h.x, h.y + 10, h.w - 8, 18), RIGHT, F_BOLD, 14, T.text, total);
	text(rect(h.x + (k ? 0 : 12), h.y + 28, h.w - (k ? 8 : 12), 16), k ? RIGHT : LEFT, F_REG, 12, on ? T.text : T.dim, headings[k]);
}
static void draw_procs(Win *w, Rect r) {
	char b[64];
	Cols c = cols(r);
	int first = c.state ? c.state : c.pid ? c.pid : c.cpu;
	column(rect(r.x, r.y, first - r.x, COLHEAD), 0, NULL);
	if (c.state) text(rect(c.state, r.y + 28, 80, 16), LEFT, F_REG, 12, T.dim, "État");
	if (c.pid) column(rect(c.pid, r.y, c.cpu - c.pid, COLHEAD), 1, NULL);
	snprintf(b, sizeof b, "%.0f %%", sys_last(S_CPU));
	column(rect(c.cpu, r.y, c.mem - c.cpu, COLHEAD), 2, b);
	snprintf(b, sizeof b, "%.0f %%", sys_last(S_MEM));
	column(rect(c.mem, r.y, c.disk - c.mem, COLHEAD), 3, b);
	rate(b, sizeof b, sys_last(S_READ) + sys_last(S_WRITE));
	column(rect(c.disk, r.y, c.end - c.disk, COLHEAD), 4, b);
	fill(rect(r.x, r.y + COLHEAD, r.w, 1), T.line);
	Rect v = rect(r.x, r.y + COLHEAD + 1, r.w, r.h - COLHEAD - 1);
	ui_scroll(w, v, nrows * ROW + 8);
	Rect old = gfx_clip(v);
	for (int i = w->scroll / ROW; i < nrows; i++) {
		Row *p = &rows[i];
		Rect l = rect(r.x, v.y + i * ROW - w->scroll, r.w - 12, ROW);
		if (l.y >= v.y + v.h) break;
		if (p->kind == R_HEAD) { text(rect(l.x + 12, l.y + 4, l.w, ROW - 4), LEFT, F_BOLD, 14, T.text, p->name); continue; }
		bool h = ui_zone(intersect(l, v), Z_ROW, p->key);
		if (p->key == sel) fill_round(l, 4, C_ALL, T.soft); else if (h) fill_round(l, 4, C_ALL, T.hover);
		int x = l.x + 8 + p->depth * 24;
		if (p->fold) {
			Rect a = rect(x, l.y + 4, 22, 24);
			if (ui_zone(intersect(a, v), Z_FOLD, p->key)) fill_round(a, 4, C_ALL, T.hover);
			icon(p->fold == 2 ? I_DOWN : I_RIGHT, a.x + 11, a.y + 12, 12, T.dim);
		}
		x += 26;
		if (p->kind == R_APP) app_tile(p->win->app, x + 9, l.y + ROW / 2, 18);
		else icon(I_APP, x + 9, l.y + ROW / 2, 16, T.dim);
		text(rect(x + 26, l.y, first - x - 30, ROW), LEFT, F_REG, 14, T.text, p->name);
		if (c.state && p->paused) { icon(I_LEAF, c.state + 7, l.y + ROW / 2, 14, T.dim); text(rect(c.state + 18, l.y, 70, ROW), LEFT, F_REG, 13, T.dim, "En pause"); }
		if (c.pid && p->pid) { snprintf(b, sizeof b, "%d", p->pid); text(rect(c.pid, l.y, c.cpu - c.pid - 8, ROW), RIGHT, F_REG, 13, T.dim, b); }
		if (!p->nometer) {
			heat(rect(c.cpu, l.y, c.mem - c.cpu, ROW), p->cpu / 25);
			heat(rect(c.mem, l.y, c.disk - c.mem, ROW), p->rss / 1048576.0);
			heat(rect(c.disk, l.y, c.end - c.disk, ROW), p->io / (10 << 20));
		}
		if (p->nometer) strcpy(b, "–"); else fmt_pct(b, sizeof b, p->cpu);
		text(rect(c.cpu, l.y, c.mem - c.cpu - 8, ROW), RIGHT, F_REG, 13, T.text, b);
		if (!p->nometer) fmt_bytes(b, sizeof b, p->rss * 1024.0);
		text(rect(c.mem, l.y, c.disk - c.mem - 8, ROW), RIGHT, F_REG, 13, T.text, b);
		if (!p->nometer) rate(b, sizeof b, p->io);
		text(rect(c.disk, l.y, c.end - c.disk - 8, ROW), RIGHT, F_REG, 13, T.text, b);
	}
	if (nrows <= 2 && filter[0]) text(v, CENTER, F_REG, 14, T.dim, "Aucun processus ne correspond");
	gfx_unclip(old);
}

static void draw_services(Win *w, Rect r) {
	int name = r.x + 16, pid = r.x + imin(180, r.w / 4), state = pid + 64, what = state + 96, bw = ui_button_w("Redémarrer");
	text(rect(name, r.y, 120, 28), LEFT, F_REG, 12, T.dim, "Nom");
	text(rect(pid, r.y, 60, 28), LEFT, F_REG, 12, T.dim, "PID");
	text(rect(state, r.y, 90, 28), LEFT, F_REG, 12, T.dim, "État");
	text(rect(what, r.y, 200, 28), LEFT, F_REG, 12, T.dim, "Description");
	fill(rect(r.x, r.y + 30, r.w, 1), T.line);
	Rect v = rect(r.x, r.y + 31, r.w, r.h - 31);
	ui_scroll(w, v, NSERV * 40);
	Rect old = gfx_clip(v);
	for (int i = 0; i < NSERV; i++) {
		Rect l = rect(r.x, v.y + i * 40 - w->scroll, r.w - 12, 40);
		char b[16];
		fill(rect(l.x, l.y + 39, l.w, 1), T.line);
		text(rect(name, l.y, pid - name - 8, 40), LEFT, F_REG, 14, T.text, serv[i].name);
		snprintf(b, sizeof b, "%d", serv[i].pid);
		if (serv[i].pid) text(rect(pid, l.y, 56, 40), LEFT, F_REG, 13, T.dim, b);
		text(rect(state, l.y, 92, 40), LEFT, F_REG, 13, serv[i].pid ? T.text : T.dim, serv[i].pid ? "En cours" : "Arrêté");
		bool can = serv[i].restart && serv[i].pid;
		text(rect(what, l.y, l.x + l.w - what - (can ? bw + 16 : 4), 40), LEFT, F_REG, 13, T.dim, serv[i].what);
		if (can && l.y >= v.y && l.y + 40 <= v.y + v.h) ui_button(l.x + l.w - bw - 4, l.y + 4, "Redémarrer", B_NORMAL, true, Z_RESTART, i);
	}
	gfx_unclip(old);
}

// --- fenetre ------------------------------------------------------------------------------------
static const struct { const char *name; enum Icon icon; } tabs[T_COUNT] = {{"Processus", I_LIST}, {"Performances", I_MONITOR}, {"Services", I_SERVICE}};
static void draw(Win *w, Rect r) {
	int rail = r.w >= 900 ? 168 : 52;
	fill_round(rect(r.x, r.y, rail, r.h), w->max ? 0 : 8, C_BL, T.panel);
	for (int i = 0; i < T_COUNT; i++) {
		Rect b = rect(r.x + 4, r.y + 8 + i * 40, rail - 8, 36);
		bool h = ui_zone(b, Z_TAB, i);
		if (i == tab) { fill_round(b, 5, C_ALL, T.soft); fill_round(rect(b.x, b.y + 10, 3, 16), 1, C_ALL, T.accent); }
		else if (h) fill_round(b, 5, C_ALL, T.hover);
		icon(tabs[i].icon, b.x + (rail == 52 ? 22 : 24), b.y + 18, 18, T.text);
		if (rail > 52) text(rect(b.x + 46, b.y, b.w - 50, 36), LEFT, i == tab ? F_BOLD : F_REG, 14, T.text, tabs[i].name);
	}
	Rect m = rect(r.x + rail, r.y, r.w - rail, r.h);
	int tw = text_w(F_BOLD, 18, tabs[tab].name);
	text(rect(m.x + 16, m.y, tw + 4, TOP), LEFT, F_BOLD, 18, T.text, tabs[tab].name);
	if (tab == T_PROC) {
		int bw = ui_button_w("Fin de tâche");
		ui_button(m.x + m.w - bw - 16, m.y + 12, "Fin de tâche", B_NORMAL, chosen() != NULL, Z_KILL, 0);
		int x = m.x + 16 + tw + 24, fw = imin(340, m.x + m.w - bw - 32 - x);
		if (fw > 100) ui_field(rect(x, m.y + 12, fw, BTN_H), "Rechercher un nom ou un PID", filter, true, Z_SEARCH, 0);
		if (note[0] && x + fw + 24 < m.x + m.w - bw - 100) text(rect(x + fw + 12, m.y + 12, m.x + m.w - bw - 28 - x - fw - 12, BTN_H), LEFT, F_REG, 13, T.dim, note);
	}
	Rect body = rect(m.x, m.y + TOP, m.w, m.h - TOP);
	fill(rect(body.x, body.y - 1, body.w, 1), T.line);
	w->scroll_max = 0;
	if (tab == T_PROC) draw_procs(w, body);
	else if (tab == T_PERF) draw_perf(rect(body.x, body.y + 12, body.w, body.h - 12));
	else draw_services(w, inset(body, 8));
	menu_draw(&menu, r, Z_MENU);
	ask_draw(&ask, r, Z_ASK);
}
static void sample(void) {
	if (tab == T_PROC) refresh();
	if (tab == T_SERV) read_services();
	if (tab == T_PERF) {
		if (gpu_there()) gpu_sample();
		char b[64];
		read_file("/proc/loadavg", b, sizeof b);
		char *s = strchr(b, '/');
		nthreads = s ? atoi(s + 1) : 0;
	}
}
static void tick(Win *w) {
	if (gel_hidden(w)) return; // recouverte : rien a lire
	if (note[0] && ++note_age > 4) note[0] = 0;
	if (!menu.on && !ask.on) sample();
	wm_damage_app(&app_suivi);
}
static void go_tab(Win *w, int t) { tab = t; w->scroll = 0; note[0] = filter[0] = 0; menu.on = false; if (t != T_PERF) gpu_close(); sample(); }
static void menu_done(int c) {
	Row *r = chosen();
	if (!r) return;
	if (c == 1 || c == 2) command(c);
	else if (c == 3) { char t[16]; snprintf(t, sizeof t, "%d", r->pid); clip_set(t, strlen(t)); }
	else if (c == 4) { fold(r->key); arrange(); }
	else if (c == 5) {
		char p[40], exe[512];
		snprintf(p, sizeof p, "/proc/%d/exe", r->pid);
		ssize_t n = readlink(p, exe, sizeof exe - 1);
		if (n <= 0) return;
		exe[n] = 0;
		char *s = strrchr(exe, '/');
		if (s) *s = 0;
		fichiers_dir(exe[0] ? exe : "/");
	} else if (c == 6 && r->win) wm_show((Win *)r->win);
}
static void action(Win *w, int id, int arg) {
	if (id == Z_ASK) {
		int c = ask.kind;
		if (ask_pick(&ask, arg) == A_OK) { Row *r = chosen(); force = c == 2; if (r) end_row(r); }
		return;
	}
	if (id == Z_MENU) { menu_done(menu_pick(&menu, arg)); return; }
	if (id == Z_TAB) go_tab(w, arg);
	if (id == Z_PAGE) res = arg;
	if (id == Z_ROW) { sel = arg; note[0] = 0; }
	if (id == Z_FOLD) { sel = arg; fold(arg); arrange(); }
	if (id == Z_SORT) { if (arg == sortk) rising = !rising; else { sortk = arg; rising = arg < 2; } arrange(); }
	if (id == Z_KILL) command(1);
	if (id == Z_RESTART && serv[arg].pid && serv[arg].restart) { // la supervision le relance aussitot
		kill(serv[arg].pid, SIGTERM);
		toast(I_SERVICE, "Service redémarré", serv[arg].what);
	}
}
static void mouse(Win *w, int x, int y, int what) { // clic droit sur une ligne
	if (ask.on || (what != MS_DOWN && what != MS_RIGHT)) return;
	menu.on = false;
	Rect r = wm_content(w);
	int top = r.y + TOP + COLHEAD + 1;
	if (what == MS_RIGHT && tab == T_PROC && y >= top) {
		int i = (y - top + w->scroll) / ROW;
		if (i >= 0 && i < nrows && rows[i].kind != R_HEAD) {
			Row *p = &rows[i];
			sel = p->key;
			menu_open(&menu, x, y);
			if (p->fold) menu_add(&menu, p->fold == 2 ? "Réduire" : "Développer", 4, true);
			if (p->kind == R_APP) menu_add(&menu, "Basculer vers la fenêtre", 6, true);
			menu_add(&menu, "Fin de tâche", 1, true);
			menu_add(&menu, "Forcer la fin", 2, p->pid != 0 || p->kind == R_GROUP);
			menu_add(&menu, NULL, 0, false);
			menu_add(&menu, "Ouvrir l'emplacement du fichier", 5, p->pid != 0);
			menu_add(&menu, "Copier le PID", 3, p->pid != 0);
		}
	}
	wm_damage(w->r);
}
static bool key(Win *w, Key k) {
	bool ctrl = k.mods & M_CTRL;
	if (ask.on) {
		int c = ask.kind;
		if (ask_key(&ask, k) == A_OK) { Row *r = chosen(); force = c == 2; if (r) end_row(r); }
	} else if (menu.on) { int c = menu_key(&menu, k); if (c > 0) menu_done(c); }
	else if (ctrl && (k.sym == XKB_KEY_Page_Down || k.sym == XKB_KEY_Page_Up || k.sym == XKB_KEY_Tab)) go_tab(w, (tab + (k.sym == XKB_KEY_Page_Up ? T_COUNT - 1 : 1)) % T_COUNT);
	else if (tab == T_PERF) {
		if (k.sym != XKB_KEY_Down && k.sym != XKB_KEY_Up) return false;
		int list[P_COUNT], n = listed_res(list), i = 0;
		while (i < n - 1 && list[i] != res) i++;
		res = list[iclamp(i + (k.sym == XKB_KEY_Down ? 1 : -1), 0, n - 1)];
	} else if (tab == T_SERV) return false;
	else if (k.sym == XKB_KEY_Down || k.sym == XKB_KEY_Up) {
		int d = k.sym == XKB_KEY_Down ? 1 : -1, i = 0;
		while (i < nrows && (rows[i].kind == R_HEAD || rows[i].key != sel)) i++;
		if (i == nrows) i = d > 0 ? -1 : 0;
		int j = i + d;
		while (j >= 0 && j < nrows && rows[j].kind == R_HEAD) j += d;
		if (j >= 0 && j < nrows) {
			sel = rows[j].key;
			int vh = wm_content(w).h - TOP - COLHEAD - 1;
			w->scroll = iclamp(w->scroll, (j + 1) * ROW - vh, j * ROW);
		}
	} else if ((k.sym == XKB_KEY_Right || k.sym == XKB_KEY_Left) && !filter[0]) { // filtre rempli : les fleches sont au champ
		Row *r = chosen();
		if (r && r->fold == (k.sym == XKB_KEY_Right ? 1 : 2)) { fold(r->key); arrange(); }
	}
	else if (k.sym == XKB_KEY_Escape) { filter[0] = 0; sel = 0; arrange(); }
	else if (field_key(filter, sizeof filter, k)) { w->scroll = 0; arrange(); }
	else if (k.sym == XKB_KEY_Delete) command(k.mods & M_SHIFT ? 2 : 1);
	else return false;
	wm_damage(w->r);
	return true;
}
static void opened(Win *w) { (void)w; note[0] = filter[0] = 0; sel = 0; menu.on = ask.on = false; sample(); }
static void closed(Win *w) { (void)w; nrows = nprocs = 0; gpu_close(); }
const App app_suivi = {.img = "suivi", .name = "Gestionnaire des tâches", .words = "gestionnaire taches suivi processeur memoire temperature energie reseau processus services performances", .icon = I_MONITOR, .tile = 0xff1d8a5b, .w = 980, .h = 660, .min_w = 640, .min_h = 420,
	.open = opened, .draw = draw, .action = action, .tick = tick, .key = key, .mouse = mouse, .close = closed};
