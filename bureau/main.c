// Boucle principale : attend un evenement, ne fait rien le reste du temps.
#include "app_commun.h"
#include "acces.h"
#include "wm_int.h"
#include "gel.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>

#define PERIOD 2.0
int sleep_min = 10; // ecran eteint apres ce delai sans action ; 0 : jamais (Parametres)
bool kbd_us;
static volatile sig_atomic_t quit;
static double last_input;
static bool asleep, dark; // dark : ecran eteint ; asleep : plus rien a dessiner du tout
static int ctl = -1;

double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static const char *conf(void) { return getenv("BUREAU_CONF") ?: "/data/beretos/bureau.conf"; }
char compte[32] = "Administrateur";
static void config_load(void) {
	char b[400];
	read_file(conf(), b, sizeof b);
	char *n = strstr(b, "compte="); // toujours en dernier : ce nom libre ne peut pas passer pour un autre reglage
	if (n) { n[7 + strcspn(n + 7, "\n")] = 0; if (n[7]) snprintf(compte, sizeof compte, "%s", n + 7); *n = 0; }
	char *e = strstr(b, "energie=");
	theme_set(strstr(b, "theme=clair") != NULL);
	char *v = strstr(b, "volume="), *o = strstr(b, "sortie=");
	if (v) { sound_volume = iclamp(atoi(v + 7), 0, 100); sound_mute = strstr(b, "muet=1") != NULL; }
	if (o) sound_want = iclamp(atoi(o + 7), -1, 2);
	if (e) power_mode_set(atoi(e + 8));
	kbd_us = strstr(b, "clavier=us") != NULL;
	gel_on = !strstr(b, "gel=0");
	char *d = strstr(b, "veille=");
	if (d) sleep_min = iclamp(atoi(d + 7), 0, 240);
}
void config_save(void) {
	FILE *f = fopen(conf(), "we"); // sans disque de donnees, le choix vaut jusqu'au redemarrage
	if (!f) return;
	fprintf(f, "theme=%s\nclavier=%s\nenergie=%d\nvolume=%d\nmuet=%d\nsortie=%d\ngel=%d\nveille=%d\ncompte=%s\n", theme_light ? "clair" : "sombre", kbd_us ? "us" : "fr", power_mode, sound_volume, sound_mute, sound_want, gel_on, sleep_min, compte);
	fclose(f);
}
static void on_signal(int s) { (void)s; quit = 1; }

static void save_ppm(const char *path) { // sous un autre nom puis renomme : l'essai attend une image entiere
	char tmp[220];
	snprintf(tmp, sizeof tmp, "%s~", path);
	FILE *f = fopen(tmp, "we");
	if (!f) return;
	fprintf(f, "P6\n%d %d\n255\n", W, H);
	for (int i = 0; i < W * H; i++) { uint8_t c[3] = {screen_px[i] >> 16, screen_px[i] >> 8, screen_px[i]}; fwrite(c, 3, 1, f); }
	fclose(f);
	rename(tmp, path);
}
// Commandes locales (fichier socket reserve a root) : essais automatiques et captures a distance.
bool want_nap; // eteindre l'ecran tout de suite
static void control(char *l) {
	int x, y, n = 0;
	char s[200];
	if (sscanf(l, "move %d %d", &x, &y) == 2) wm_motion(x, y);
	else if (!strncmp(l, "down", 4)) wm_button(0, true);
	else if (!strncmp(l, "up", 2)) wm_button(0, false);
	else if (sscanf(l, "bdown %d", &x) == 1) wm_button(iclamp(x, 0, 2), true); // 0 gauche, 1 droite, 2 milieu
	else if (sscanf(l, "bup %d", &x) == 1) wm_button(iclamp(x, 0, 2), false);
	else if (sscanf(l, "kdown %d", &x) == 1) plat_key_code(x & 255, true); // touche tenue : Ctrl+clic, Maj+clic
	else if (sscanf(l, "kup %d", &x) == 1) plat_key_code(x & 255, false);
	else if (sscanf(l, "wheelf %d", &x) == 1) wm_wheel_fine(x);
	else if (sscanf(l, "screen %d %d", &x, &y) == 2) { if (!plat_screen()) plat_virtual(iclamp(x, 1024, 3840), iclamp(y, 600, 2400)); }
	else if (sscanf(l, "click %d %d", &x, &y) == 2) { wm_motion(x, y); wm_button(0, true); wm_button(0, false); }
	else if (sscanf(l, "rclick %d %d", &x, &y) == 2) { wm_motion(x, y); wm_button(1, true); wm_button(1, false); }
	else if (sscanf(l, "wheel %d", &x) == 1) wm_wheel(x);
	else if (!strncmp(l, "toast ", 6)) toast(I_INFO, l + 6, l + 6); // essais : une notification a ce texte
	else if (!strncmp(l, "key ", 4)) { // codes evdev separes par '+', enfonces ensemble
		int c[8];
		for (char *p = l + 4; *p && n < 8;) { c[n++] = strtol(p, &p, 10); if (*p != '+') break; p++; }
		for (int i = 0; i < n; i++) plat_key_code(c[i], true);
		for (int i = n; i--;) plat_key_code(c[i], false);
	} else if (sscanf(l, "shot %199s", s) == 1) { wm_frame(); save_ppm(s); }
	else if (!strncmp(l, "controles", 9)) ui_demo(); // tous les controles, pour l'essai
	else if (sscanf(l, "ouvre %199s", s) == 1) { for (int i = 0; i < NAPPS; i++) if (strstr(apps[i]->img, s)) wm_launch(apps[i]); }
	else if (!strncmp(l, "gel ", 4)) gel_on = atoi(l + 4);
	else if (!strncmp(l, "veille", 6)) want_nap = true;
	else if (!strncmp(l, "quit", 4)) quit = 1;
}
// Une application (compte 1000) confie un fichier : /usr/local/bin/ouvrir. Le chemin est verifie, l'expediteur aussi :
// un programme Windows en bac a sable (no_new_privs) ne peut rien faire ouvrir.
static int ask = -1;
static void ask_open_(void) {
	struct sockaddr_un a = {.sun_family = AF_UNIX};
	const char *wl = getenv("BUREAU_WL") ?: "/run/beretos/wl/wayland-0", *s = strrchr(wl, '/');
	snprintf(a.sun_path, sizeof a.sun_path, "%.*s/ouvrir", (int)(s - wl), wl);
	unlink(a.sun_path);
	ask = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	int on = 1;
	mode_t m = umask(0177);
	if (setsockopt(ask, SOL_SOCKET, SO_PASSCRED, &on, sizeof on) || bind(ask, (void *)&a, sizeof a) || (chown(a.sun_path, 1000, 1000) && !geteuid() && !getenv("BUREAU_WL"))) { perror("ouvrir"); close(ask); ask = -1; }
	umask(m);
}
static void ask_read(void) {
	char p[1024], q[PATH_MAX], st[64], b[4096];
	union { char c[CMSG_SPACE(sizeof(struct ucred))]; struct cmsghdr h; } u;
	struct iovec io = {p, sizeof p - 1};
	struct msghdr mh = {.msg_iov = &io, .msg_iovlen = 1, .msg_control = &u, .msg_controllen = sizeof u};
	ssize_t n;
	while ((n = recvmsg(ask, &mh, 0)) > 0) {
		static double last;
		struct cmsghdr *h = CMSG_FIRSTHDR(&mh);
		p[n] = 0;
		mh.msg_controllen = sizeof u;
		if (!h || h->cmsg_type != SCM_CREDENTIALS || now() - last < 0.3) continue;
		snprintf(st, sizeof st, "/proc/%d/status", (int)((struct ucred *)CMSG_DATA(h))->pid);
		if (read_file(st, b, sizeof b) <= 0 || strstr(b, "NoNewPrivs:\t1")) continue;
		if (p[0] != '/' || !realpath(p, q) || strlen(q) >= sizeof p) continue;
		static const char *const ok[] = {"/data/Téléchargements", "/data/Bureau", "/data/Documents", "/data/Images", "/data/captures", "/data/maison", "/mnt/bulk", "/tmp"};
		for (size_t i = 0; i < sizeof ok / sizeof *ok; i++) {
			size_t k = strlen(ok[i]);
			if (!strncmp(q, ok[i], k) && (!q[k] || q[k] == '/')) { last = now(); fichiers_open(q); break; }
		}
	}
}
static void ctl_open(void) {
	struct sockaddr_un a = {.sun_family = AF_UNIX};
	snprintf(a.sun_path, sizeof a.sun_path, "%s", getenv("BUREAU_SOCK") ?: "/run/beretos/bureau.sock");
	unlink(a.sun_path);
	ctl = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	mode_t m = umask(0177);
	if (bind(ctl, (void *)&a, sizeof a)) { perror("socket"); close(ctl); ctl = -1; }
	umask(m);
}

// Un caractere sans police : les logiciels du SSD, qui en ont, sont montes en arriere-plan (une seule fois).
static void polices_montees(char *out, int status, int arg) {
	(void)out; (void)arg;
	if (!status) { gfx_secours_relire(); wm_damage_all(); }
}
void gfx_secours_absent(void) {
	if (access("/data/logiciels/logiciels.sqsh", R_OK)) return;
	static const char *const c[] = {"atelier", "true", NULL};
	job_run(c, polices_montees, 0);
}

int main(int argc, char **argv) {
	if (argc > 1 && !strcmp(argv[1], "--texte")) { gel_thaw_all(); plat_text_mode(); return 0; } // apres un plantage
	if (argc > 1 && !strcmp(argv[1], "--pont")) return distant_bridge(false);
	if (argc > 1 && !strcmp(argv[1], "--direct")) return distant_bridge(true);
	bool headless = argc > 1 && !strcmp(argv[1], "--essai");
	if (argc > 1 && !headless) { fprintf(stderr, "beretos-bureau: unknown option %s\n", argv[1]); return 2; } // un second bureau prendrait les prises du premier
	const char *dir = getenv("BUREAU_DATA") ?: "/usr/share/beretos";
	signal(SIGPIPE, SIG_IGN);
	signal(SIGTERM, on_signal);
	signal(SIGINT, on_signal);
	config_load();
	power_elan = !headless;
	if (!gfx_init(dir) || !plat_init(headless)) return 1;
	plat_layout(kbd_us);
	sys_sample();
	bool shown = plat_open_display();
	wm_init();
	if (!shown) fprintf(stderr, "aucun ecran branche, en attente\n");
	ctl_open();
	distant_init();
	gel_init();
	way_init();
	ask_open_();
	horloge_init();
	double next = now() + 0.5; // premiere mesure rapide, puis toutes les 2 s
	last_input = now();
	while (!quit) {
		way_sync();
		if (!asleep) wm_frame();
		distant_flush();
		struct pollfd p[64];
		int in = plat_poll_fds(p, 48), n = in;
		n += job_poll_fds(p + n, 64 - n);
		int w0 = n;
		n += wm_poll_fds(p + n, 60 - n);
		int w1 = n;
		n += distant_poll_fds(p + n);
		if (way_fd() >= 0) p[n++] = (struct pollfd){way_fd(), POLLIN, 0};
		int at_ask = ask >= 0 && n < 63 ? n : -1;
		if (at_ask >= 0) p[n++] = (struct pollfd){ask, POLLIN, 0};
		int at_clock = horloge_fd() >= 0 && n < 63 ? n : -1;
		if (at_clock >= 0) p[n++] = (struct pollfd){horloge_fd(), POLLIN, 0};
		if (ctl >= 0 && n < 64) p[n++] = (struct pollfd){ctl, POLLIN, 0};
		int wait = imax(0, (next - now()) * 1000 + 1), rep = plat_repeat_timeout();
		if (rep >= 0) wait = imin(wait, rep);
		if (shell_animating()) wait = imin(wait, 6);
		int ui_t = ui_over_timeout();
		if (ui_t >= 0) wait = imin(wait, ui_t);
		int far_t = distant_timeout();
		if (far_t >= 0) wait = imin(wait, far_t);
		if (asleep) wait = -1;
		int elan = power_timeout(); // meme ecran eteint : le processeur revient a l'economie
		if (elan >= 0 && (wait < 0 || elan < wait)) wait = elan;
		int cold = gel_timeout(); // les applications cachees se figent aussi ecran eteint
		if (cold >= 0 && (wait < 0 || cold < wait)) wait = cold;
		if (poll(p, n, wait) < 0 && errno != EINTR) { perror("poll"); break; }
		bool touched = false;
		for (int i = 2; i < in; i++) touched |= p[i].revents != 0;
		plat_handle();
		plat_repeat();
		job_handle();
		for (int i = in; i < w0; i++) if (p[i].revents) { surface_load(false); break; } // fin de copie : le Bureau suit aussitot
		wm_readable(p + w0, w1 - w0);
		if (at_ask >= 0 && p[at_ask].revents) ask_read();
		if (at_clock >= 0 && p[at_clock].revents) horloge_fire();
		if (ctl >= 0 && p[n - 1].revents) {
			char b[256];
			ssize_t r;
			while ((r = recv(ctl, b, sizeof b - 1, 0)) > 0) { b[r] = 0; control(b); touched = true; }
		}
		double t = now();
		bool far = distant_handle();
		way_handle();
		if (want_nap) { want_nap = false; dark = true; asleep = !distant_on(); plat_power(false); }
		else if (touched) {
			last_input = t;
			if (dark) { asleep = dark = false; plat_power(true); wm_damage_all(); next = t; }
		} else if (far) last_input = t; // depuis le PC : l'ecran du mini PC reste eteint s'il l'etait
		else if (!dark && sleep_min && t - last_input > sleep_min * 60.0) { dark = true; plat_power(false); }
		if (dark && asleep == distant_on()) { asleep = !asleep; if (!asleep) { wm_damage_all(); next = t; } }
		if (!asleep && t >= next) {
			sys_sample();
			wm_tick();
			next = t + PERIOD;
		}
	}
	editor_flush();
	paint_flush();
	pensebete_flush();
	gel_thaw_all();
	plat_close();
	return 0;
}
