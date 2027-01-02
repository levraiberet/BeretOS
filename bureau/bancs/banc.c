// Bancs du dessin, sans ecran : le vrai bureau (Wayland, terminal compris) moins main.c et plat.c. Temps simule,
// memes gestes a chaque fois. banc <dossier> [scenario...] : temps par image, pixels presentes, empreinte de chaque
// image (<dossier>/<scenario>.h) pour verifier au pixel pres. BANC_IMAGES=1 : garde aussi des captures.
// BANC_PROFIL=1 : echantillons SIGPROF pendant les images seulement (<dossier>/<scenario>.prof).
#include "app_commun.h"
#include "gel.h"
#include "acces.h"
#include "app_commun.h"
#include "wm_int.h"
#include <xkbcommon/xkbcommon-keysyms.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <ucontext.h>

// --- ce que main.c donne au bureau ------------------------------------------------------------
static double sim = 100;
double now(void) { return sim; }
time_t time(time_t *t) { time_t v = 1830000000 + (time_t)(sim - 100); if (t) *t = v; return v; } // heure fixe
int sleep_min;
bool kbd_us, want_nap;
char compte[32] = "Administrateur";
void config_save(void) {}
void gfx_secours_absent(void) {}

// --- ce que plat.c donne au bureau -------------------------------------------------------------
int W = 1920, H = 1080, cursor_kind;
uint32_t *screen_px;
static uint32_t *ecran; // l'ecran : recoit les zones presentees, comme les tampons KMS
static long long presente;
static bool montre;
void plat_present(const Rect *d, int n) {
	for (int i = 0; i < n; i++) {
		Rect r = intersect(d[i], rect(0, 0, W, H));
		for (int y = r.y; y < r.y + r.h; y++) memcpy(ecran + (size_t)y * W + r.x, screen_px + (size_t)y * W + r.x, r.w * 4);
		presente += (long long)r.w * r.h;
	}
	montre = n > 0;
}
bool plat_ready(void) { return true; }
bool plat_live(void) { return true; }
bool plat_screen(void) { return true; }
void plat_cursor(int k) { cursor_kind = k; }
void plat_cursor_image(const uint32_t *px, int w, int h, int hx, int hy) { (void)px; (void)w; (void)h; (void)hx; (void)hy; }
void plat_cursor_move(int x, int y) { (void)x; (void)y; }
void plat_power(bool on) { (void)on; }
void plat_mods(uint32_t *d, uint32_t *l, uint32_t *k, uint32_t *g) { *d = *l = *k = *g = 0; }
void plat_layout(int i) { (void)i; }
void plat_key_code(int c, bool d) { (void)c; (void)d; }
void plat_virtual(int w, int h) { (void)w; (void)h; }

// --- profil : echantillons pendant les images ---------------------------------------------------
#define NS (1 << 20)
static void **ech;
static volatile int nech, mesure;
static void prof(int s, siginfo_t *i, void *u) {
	(void)s; (void)i;
	if (!mesure || nech + 2 > NS) return;
	greg_t *g = ((ucontext_t *)u)->uc_mcontext.gregs;
	ech[nech++] = (void *)g[REG_RIP];
	ech[nech++] = (uintptr_t)g[REG_RIP] >= 0x10000000 ? *(void **)g[REG_RSP] : NULL; // dans la libc (memcpy) : qui l'appelle
}
static void prof_init(void) { // horloge fine (les minuteurs du processeur n'ont que 4 ms de grain)
	ech = malloc(NS * sizeof *ech);
	struct sigaction a = {.sa_sigaction = prof, .sa_flags = SA_SIGINFO | SA_RESTART};
	sigaction(SIGPROF, &a, NULL);
	struct sigevent ev = {.sigev_notify = SIGEV_SIGNAL, .sigev_signo = SIGPROF};
	timer_t t;
	timer_create(CLOCK_MONOTONIC, &ev, &t);
	timer_settime(t, 0, &(struct itimerspec){{0, 50000}, {0, 50000}}, NULL);
}
static void prof_ecrire(const char *f) { // par echantillon : "adresse" ou "lib nom adresse_de_l_appelant"
	FILE *o = fopen(f, "w");
	for (int i = 0; i < nech; i += 2) {
		Dl_info d;
		if (ech[i] >= (void *)0x10000000 && dladdr(ech[i], &d) && d.dli_sname) fprintf(o, "lib %s %p\n", d.dli_sname, ech[i + 1]);
		else fprintf(o, "%p\n", ech[i]);
	}
	fclose(o);
	nech = 0;
}

// --- la boucle, comme main.c -------------------------------------------------------------------
static double reel(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
#define NF 20000
static double ms[NF], ms_way;
static int nimg, ntours, images;
static FILE *empreintes;
static const char *dos, *nom;
static bool compter;
static double tick_a;
static void ppm(const char *n, const uint32_t *x) {
	char p[300]; snprintf(p, sizeof p, "%s/%s.ppm", dos, n);
	FILE *f = fopen(p, "w");
	fprintf(f, "P6\n%d %d\n255\n", W, H);
	for (int i = 0; i < W * H; i++) { uint8_t c[3] = {x[i] >> 16, x[i] >> 8, x[i]}; fwrite(c, 3, 1, f); }
	fclose(f);
}
static uint64_t empreinte(void) {
	uint64_t h = 1469598103934665603u;
	for (int i = 0; i < W * H; i++) h = (h ^ (ecran[i] & 0xffffff)) * 1099511628211u;
	return h;
}
static void attendre(int delai) { // les descripteurs : terminal et Wayland
	struct pollfd p[32];
	int n = wm_poll_fds(p, 30), w = n;
	if (way_fd() >= 0) p[n++] = (struct pollfd){way_fd(), POLLIN, 0};
	poll(p, n, delai);
	wm_readable(p, w);
	double t = reel();
	mesure = compter;
	way_handle();
	mesure = 0;
	if (compter) ms_way += (reel() - t) * 1000;
}
static void tour(double dt) { // un tour de la boucle principale
	sim += dt;
	shell_animating();
	way_sync();
	attendre(0);
	if (sim >= tick_a) { sys_sample(); wm_tick(); tick_a = sim + 2; }
	montre = false;
	double t = reel();
	mesure = compter;
	wm_frame();
	mesure = 0;
	double d = (reel() - t) * 1000;
	if (compter) {
		ntours++;
		if (montre) {
			if (nimg < NF) ms[nimg] = d;
			nimg++;
			fprintf(empreintes, "%016llx\n", (unsigned long long)empreinte());
			if (images && (nimg == 5 || nimg == 40)) { char b[80]; snprintf(b, sizeof b, "%s-%d", nom, nimg); ppm(b, ecran); }
		}
	}
}
static void tours(double s) { for (double t = 0; t < s; t += 1 / 60.) tour(1 / 60.); }
static void calme(double s) { bool c = compter; compter = false; for (int i = 0; i < 10; i++) { attendre(20); tour(0.001); } tours(s); compter = c; }
static void touche(uint32_t sym, uint32_t cp, int code, int mods) {
	wm_key((Key){.sym = sym, .cp = cp, .code = code, .mods = mods}, true);
	wm_key((Key){.sym = sym, .code = code, .mods = mods}, false);
}
static void lettre(char c) { touche((unsigned char)c, (unsigned char)c, 30, 0); }
static void fermer_tout(void) {
	shell_open(POP_NONE);
	for (int i = 0; i < NSLOT; i++) { Win *w = wm_slot(i); if (w && !w->ext) wm_close(w); }
	calme(1);
}
static Win *ouvrir(const char *img) {
	for (int i = 0; i < NAPPS; i++) if (apps[i]->img && !strcmp(apps[i]->img, img)) { wm_launch(apps[i]); calme(1); return wm_top(); }
	return NULL;
}
// --- fenetre Wayland : un autre programme (banc-wl) ---------------------------------------------
static pid_t client;
static void video(int n);
static void lancer_client(const char *mode) {
	client = fork();
	if (!client) { // banc-wl est a cote de banc
		char p[300] = {0};
		if (readlink("/proc/self/exe", p, sizeof p - 16) > 0) strcpy(strrchr(p, '/') + 1, "banc-wl");
		execl(p, "banc-wl", mode, NULL);
		_exit(127);
	}
	for (int i = 0; i < 300 && !(wm_top() && wm_top()->ext); i++) { attendre(20); tour(0.001); }
	if (!wm_top() || !wm_top()->ext) printf("RATE le client Wayland n'a pas ouvert de fenetre\n");
	video(100); // taille finale, arrivee terminee : une image du client par tour, quelle que soit la charge
}
static void fin_client(void) { kill(client, SIGKILL); waitpid(client, NULL, 0); for (int i = 0; i < 30; i++) { attendre(5); tour(1 / 60.); } }
static void video(int n) { // chaque image du client : on attend son envoi, puis on dessine
	for (int i = 0; i < n; i++) {
		sim += 1 / 60.;
		way_sync();
		for (int k = 0; k < 200 && !wm_dirty(); k++) attendre(10);
		tour(0);
	}
}

// --- scenarios ----------------------------------------------------------------------------------
static void s_repos(void) { compter = true; for (int i = 0; i < 600; i++) tour(1 / 60.); }
static void s_demarrer(void) {
	compter = true;
	for (int i = 0; i < 12; i++) { shell_start(false); tours(0.4); shell_open(POP_NONE); tours(0.3); }
}
static void glisser(int x0, int y0, int dx, int dy, int n) {
	wm_motion(x0, y0); wm_button(0, true);
	for (int i = 1; i <= n; i++) { wm_motion(x0 + dx * i / n, y0 + dy * i / n); tour(1 / 60.); }
	for (int i = n - 1; i >= 0; i--) { wm_motion(x0 + dx * i / n, y0 + dy * i / n); tour(1 / 60.); }
	wm_button(0, false); tour(1 / 60.);
}
static void s_deplacer(void) {
	ouvrir("fichiers");
	Win *w = ouvrir("editeur");
	compter = true;
	for (int i = 0; i < 2; i++) glisser(w->r.x + 120, w->r.y + 20, 500, 200, 90);
}
static void s_redim(void) {
	Win *w = ouvrir("fichiers");
	compter = true;
	for (int i = 0; i < 2; i++) glisser(w->r.x + w->r.w + 1, w->r.y + w->r.h + 1, 300, 160, 70);
}
static void s_liste(void) {
	Win *w = ouvrir("fichiers");
	fichiers_open("/data/Documents/banc");
	calme(1);
	wm_motion(w->r.x + w->r.w / 2, w->r.y + w->r.h / 2);
	compter = true;
	for (int i = 0; i < 160; i++) { wm_wheel(i / 40 % 2 ? 1 : -1); tour(1 / 60.); }
}
static void s_defile(void) { // terminal : remonter et redescendre l'historique
	terminal_lance((const char *[]){"sh", "-c", "cat /tmp/banc-long; exec sleep 1000", NULL});
	calme(2);
	Win *w = wm_top();
	wm_motion(w->r.x + w->r.w / 2, w->r.y + w->r.h / 2);
	compter = true;
	for (int i = 0; i < 160; i++) { wm_wheel(i / 40 % 2 ? 1 : -1); tour(1 / 60.); }
}
static void s_sortie(void) { // terminal : un programme qui ecrit, 20 lignes par image
	terminal_lance((const char *[]){"sh", "-c", "stty -echo; i=0; while read x; do i=$((i+1)); sed -n \"$i,$((i+19))p\" /tmp/banc-long; done", NULL});
	calme(2);
	compter = true;
	for (int i = 0; i < 150; i++) {
		touche(XKB_KEY_Return, 13, 28, 0);
		for (int k = 0; k < 100 && !wm_dirty(); k++) attendre(10);
		usleep(3000); attendre(0);
		tour(1 / 60.);
	}
}
static void taper(void) {
	static const char t[] = "Le bureau de BeretOS est dessine par le processeur, sans carte graphique. ";
	for (int i = 0; i < 300; i++) { lettre(t[i % (sizeof t - 1)]); tour(1 / 60.); }
}
static void s_frappe(void) { ouvrir("editeur"); compter = true; taper(); }
static void s_frappeterm(void) {
	terminal_lance((const char *[]){"sh", "-c", "exec cat >/dev/null", NULL});
	calme(2);
	compter = true;
	for (int i = 0; i < 200; i++) {
		lettre(i % 60 == 59 ? '\r' : 'a' + i % 26);
		for (int k = 0; k < 100 && !wm_dirty(); k++) attendre(10);
		tour(1 / 60.);
	}
}
static void s_survol(void) { // la souris parcourt des fenetres et la barre
	ouvrir("calculatrice"); ouvrir("fichiers");
	compter = true;
	for (int i = 0; i < 400; i++) { wm_motion(200 + i * 4, i < 200 ? 300 + i * 2 : H - 20); tour(1 / 60.); }
}
static void s_video(void) { lancer_client("video"); compter = true; video(200); compter = false; fin_client(); }
static void s_fenwl(void) { lancer_client("fenetre"); compter = true; video(200); compter = false; fin_client(); }
static void s_entier(void) { // tout redessiner : cinq fenetres
	ouvrir("fichiers"); ouvrir("calculatrice"); ouvrir("editeur"); ouvrir("journal"); ouvrir("pensebete");
	compter = true;
	for (int i = 0; i < 60; i++) { wm_damage_all(); tour(1 / 60.); }
}
static const struct { const char *n; void (*f)(void); } sc[] = {{"repos", s_repos}, {"demarrer", s_demarrer}, {"deplacer", s_deplacer}, {"redim", s_redim},
	{"liste", s_liste}, {"defile", s_defile}, {"sortie", s_sortie}, {"frappe", s_frappe}, {"frappeterm", s_frappeterm}, {"survol", s_survol},
	{"video", s_video}, {"fenwl", s_fenwl}, {"entier", s_entier}};

static int cmp(const void *a, const void *b) { double d = *(const double *)a - *(const double *)b; return (d > 0) - (d < 0); }
static void preparer(void) {
	mkdir("/data", 0755); mkdir("/data/Documents", 0755); mkdir("/data/Documents/banc", 0755); mkdir("/data/Bureau", 0755);
	static const char *const ext[] = {"txt", "pdf", "png", "mp3", "zip", "c", "docx", "mp4"};
	for (int i = 0; i < 300; i++) {
		char p[200]; snprintf(p, sizeof p, "/data/Documents/banc/document %03d.%s", i, ext[i % 8]);
		int fd = open(p, O_WRONLY | O_CREAT, 0644);
		if (fd >= 0) { if (ftruncate(fd, i * 1371)) {} close(fd); }
		struct timeval tv[2] = {{1700000000 + i * 5000, 0}, {1700000000 + i * 5000, 0}}; utimes(p, tv);
	}
	FILE *f = fopen("/tmp/banc-long", "w");
	for (int i = 0; i < 4000; i++) fprintf(f, "\033[3%dm%5d\033[0m  drwxr-xr-x  beret  beret  %7d  fichier-%d.txt \033[1mgras\033[0m %s\n", i % 7 + 1, i, i * 977 % 100000, i, i % 3 ? "une ligne ordinaire de sortie" : "=================================================");
	fclose(f);
}
int main(int argc, char **argv) {
	dos = argc > 1 ? argv[1] : "/tmp";
	images = getenv("BANC_IMAGES") != NULL;
	bool profil = getenv("BANC_PROFIL") != NULL;
	setvbuf(stdout, NULL, _IOLBF, 0);
	signal(SIGPIPE, SIG_IGN);
	preparer();
	screen_px = calloc((size_t)W * H, 4); ecran = calloc((size_t)W * H, 4);
	theme_set(false);
	if (!gfx_init(getenv("BUREAU_DATA") ?: "/polices")) return 1;
	gel_on = false;
	sys_sample();
	wm_init();
	way_init();
	horloge_init();
	calme(3);
	if (profil) prof_init();
	printf("%-11s %6s %9s %9s %9s %9s %10s %8s\n", "scenario", "images", "med ms", "moy ms", "p90 ms", "max ms", "Mpx/image", "way ms");
	for (size_t s = 0; s < sizeof sc / sizeof *sc; s++) {
		bool voulu = argc <= 2;
		for (int a = 2; a < argc; a++) voulu |= !strcmp(argv[a], sc[s].n);
		if (!voulu) continue;
		nom = sc[s].n;
		char p[300]; snprintf(p, sizeof p, "%s/%s.h", dos, nom);
		empreintes = fopen(p, "w");
		compter = false; fermer_tout();
		wm_motion(W - 5, 5);
		calme(1);
		sim = 1000 + 500 * s; tick_a = sim + 2; calme(0.5); // meme depart, quel que soit l'ordre des essais
		nimg = ntours = 0; presente = 0; ms_way = 0;
		sc[s].f();
		compter = false;
		if (images) { ppm(nom, ecran); }
		double som = 0;
		int n = imin(nimg, NF);
		for (int i = 0; i < n; i++) som += ms[i];
		qsort(ms, n, sizeof *ms, cmp);
		printf("%-11s %6d %9.3f %9.3f %9.3f %9.3f %10.3f %8.3f\n", nom, nimg, n ? ms[n / 2] : 0, n ? som / n : 0, n ? ms[n * 9 / 10] : 0, n ? ms[n - 1] : 0,
			n ? presente / 1e6 / n : 0, n ? ms_way / n : 0);
		fclose(empreintes);
		if (profil) { snprintf(p, sizeof p, "%s/%s.prof", dos, nom); prof_ecrire(p); }
	}
	char st[4096];
	read_file("/proc/self/status", st, sizeof st);
	for (char *l = strtok(st, "\n"); l; l = strtok(NULL, "\n")) if (!strncmp(l, "VmRSS", 5) || !strncmp(l, "RssAnon", 7) || !strncmp(l, "VmHWM", 5)) puts(l);
	return 0;
}
