// Lecteur multimedia : les sons et videos, lus dans la fenetre. Le decodage est fait par un petit programme a part
// (aide/lecteur.c), lance le temps d'une lecture dans les logiciels du SSD (FFmpeg, ALSA) et sans aucun droit.
// Le bureau ne lit jamais le fichier : il montre les images recues en memoire partagee et envoie les commandes.
#define _GNU_SOURCE
#include "app_commun.h"
#include "acces.h"
#include "aide/lecteur.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#define NF 400
#define ROW 44
#define BARH_ 92
#define COPIE "/run/beretos/aide-lecteur"
enum { ZL_TAB = 1, ZL_PLAY, ZL_OPEN, ZL_PICK, ZL_TOGGLE, ZL_PREV, ZL_NEXT, ZL_LIST, ZL_FULL, ZL_MUTE, ZL_BACKP, ZL_SEEK, ZL_VOLUME };
#define SONS "mp3 ogg oga opus flac wav m4a aac wma aiff"
#define VIDEOS "mp4 webm m4v mkv avi mov wmv flv mpg mpeg 3gp m2ts vob ogv"

extern const uint8_t lecteur_debut[], lecteur_fin[]; // aide-bin.S

typedef struct { char path[512]; time_t at; bool video; } Media;
static Media *list, *queue; // bibliotheque et liste de lecture
static int nl, nq, cur = -1, tab;
static Pick pick;

// la lecture en cours
static int sock = -1, volume = 80, muted;
static pid_t pid;
static uint8_t *shm;
static int img = -1, iw, ih, flags, bw, bh, hidden_;
static int64_t pos, dur;
static bool paused_, ended_, view_list, show_bar = true;
static char title[128], error[128];
static double active, seek_sent;
static int drag_, seen_x, seen_y;
static double drag_pct;
static Rect video, seekr, volr, barr;

static bool among(const char *ext, const char *all) {
	size_t k = strlen(ext);
	for (const char *p = all; k && (p = strcasestr(p, ext)); p += k) if ((p == all || p[-1] == ' ') && (!p[k] || p[k] == ' ')) return true;
	return false;
}
static int kind_of(const char *name) { // 1 son, 2 video, 0 autre
	const char *x = strrchr(name, '.');
	return !x ? 0 : among(x + 1, SONS) ? 1 : among(x + 1, VIDEOS) ? 2 : 0;
}
bool lecteur_type(const char *name) { return kind_of(name) != 0; }
static const char *base_(const char *p) { const char *s = strrchr(p, '/'); return s ? s + 1 : p; }

// --- listes --------------------------------------------------------------------------------------
static void add_dir(Media *to, int *n, const char *dir, int depth) {
	DIR *d = opendir(dir);
	if (!d) return;
	struct dirent *e;
	while (*n < NF && (e = readdir(d))) {
		if (e->d_name[0] == '.') continue;
		Media m;
		struct stat s;
		if (snprintf(m.path, sizeof m.path, "%s/%s", strcmp(dir, "/") ? dir : "", e->d_name) >= (int)sizeof m.path || lstat(m.path, &s)) continue;
		if (S_ISDIR(s.st_mode)) { if (depth > 0) add_dir(to, n, m.path, depth - 1); continue; }
		int k = kind_of(e->d_name);
		if (!k || !S_ISREG(s.st_mode)) continue;
		m.video = k == 2;
		m.at = s.st_mtime;
		to[(*n)++] = m;
	}
	closedir(d);
}
static int recent(const void *a, const void *b) { const Media *x = a, *y = b; return x->at < y->at ? 1 : x->at > y->at ? -1 : strcmp(x->path, y->path); }
static int by_name(const void *a, const void *b) { const Media *x = a, *y = b; return strcoll(x->path, y->path); }
static bool room(void) { return (list || (list = malloc(NF * sizeof *list))) && (queue || (queue = malloc(NF * sizeof *queue))); }
static void scan(void) {
	static const char *const dirs[] = {"/data/Musique", "/data/Vidéos", "/data/Téléchargements", "/data/Bureau", "/data/Documents"};
	if (!room()) return;
	nl = 0;
	for (int i = 0; i < 5; i++) add_dir(list, &nl, dirs[i], 3);
	qsort(list, nl, sizeof *list, recent);
}

// --- l'aide ---------------------------------------------------------------------------------------
static void tell(int type, int a, int b, int64_t t) {
	LecMsg m = {type, a, b, 0, t, ""};
	if (sock >= 0) (void)!send(sock, &m, sizeof m, MSG_DONTWAIT | MSG_NOSIGNAL);
}
static int stop(void) { // rend le code de sortie de l'aide
	int status = 0;
	if (sock >= 0) close(sock);
	sock = -1;
	if (pid > 0) {
		if (waitpid(pid, &status, WNOHANG) == 0) { kill(-pid, SIGKILL); kill(pid, SIGKILL); while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {} }
	}
	pid = 0;
	if (shm) munmap(shm, 2 * LEC_IMAGE);
	shm = NULL; img = -1; flags = 0; hidden_ = 0;
	return WIFEXITED(status) ? WEXITSTATUS(status) : -WTERMSIG(status);
}
static bool copy_helper(void) {
	static bool done;
	size_t n = lecteur_fin - lecteur_debut;
	if (done) return true;
	if (!n) return false;
	mkdir("/run/beretos", 0755);
	unlink(COPIE);
	int f = open(COPIE, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0755);
	done = f >= 0 && write(f, lecteur_debut, n) == (ssize_t)n && !fchmod(f, 0755);
	if (f >= 0) close(f);
	return done;
}
static void start(const char *path) {
	stop();
	pos = dur = 0; paused_ = ended_ = false; title[0] = error[0] = 0; bw = bh = 0;
	active = now(); show_bar = true;
	struct stat s;
	int file = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (file < 0 || fstat(file, &s) || !S_ISREG(s.st_mode)) { snprintf(error, sizeof error, "Ce fichier n'est plus là."); if (file >= 0) close(file); return; }
	if (!copy_helper()) { snprintf(error, sizeof error, "Le lecteur n'est pas installé sur ce système."); close(file); return; }
	int m = memfd_create("lecture", MFD_CLOEXEC | MFD_ALLOW_SEALING), so[2] = {-1, -1};
	void *p = MAP_FAILED;
	if (m >= 0 && !ftruncate(m, 2 * LEC_IMAGE) && !fcntl(m, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL) && // l'aide ne peut pas la raccourcir
		!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, so)) p = mmap(NULL, 2 * LEC_IMAGE, PROT_READ, MAP_SHARED, m, 0);
	if (p != MAP_FAILED) {
		char a[3][16];
		snprintf(a[0], 16, "%d", video.w > 0 ? video.w : 640); snprintf(a[1], 16, "%d", video.h > 0 ? video.h : 360); snprintf(a[2], 16, "%d", muted ? 0 : volume);
		pid = fork();
		if (!pid) {
			setpgid(0, 0);
			signal(SIGPIPE, SIG_DFL);
			int in = fcntl(so[1], F_DUPFD, 10), mem = fcntl(m, F_DUPFD, 10), media = fcntl(file, F_DUPFD, 10), null = open("/dev/null", O_WRONLY);
			fcntl(media, F_SETFL, 0);
			dup2(in, 0); dup2(null, 1); dup2(mem, 3); dup2(media, 4);
			syscall(SYS_close_range, 5, ~0u, 0); // rien d'autre du bureau
			execlp("atelier", "atelier", COPIE, a[0], a[1], a[2], (char *)NULL);
			_exit(127);
		}
		if (pid > 0) { sock = so[0]; so[0] = -1; shm = p; bw = atoi(a[0]); bh = atoi(a[1]); }
		else { pid = 0; munmap(p, 2 * LEC_IMAGE); }
	}
	if (sock < 0) snprintf(error, sizeof error, "La lecture n'a pas pu démarrer.");
	if (so[0] >= 0) close(so[0]);
	if (so[1] >= 0) close(so[1]);
	if (m >= 0) close(m);
	close(file);
}
static void play_at(int i) {
	if (i < 0 || i >= nq) return;
	cur = i;
	start(queue[i].path);
}
static void damage_app(void);
void lecteur_open(const char *path) { // depuis l'Explorateur : la liste est le dossier du fichier
	if (!room()) return;
	char dir[512];
	snprintf(dir, sizeof dir, "%s", path);
	char *s = strrchr(dir, '/');
	if (s) s[s == dir] = 0;
	nq = 0;
	add_dir(queue, &nq, dir, 0);
	qsort(queue, nq, sizeof *queue, by_name);
	int i = 0;
	while (i < nq && strcmp(queue[i].path, path)) i++;
	if (i == nq) { nq = 1; i = 0; snprintf(queue->path, sizeof queue->path, "%s", path); queue->video = kind_of(path) == 2; }
	wm_launch(&app_lecteur);
	view_list = false;
	play_at(i);
	damage_app();
}
static void damage_app(void) { wm_damage_app(&app_lecteur); }

static void readable(void) {
	LecMsg m;
	ssize_t n;
	Win *w = wm_win(&app_lecteur);
	while (sock >= 0 && (n = recv(sock, &m, sizeof m, MSG_DONTWAIT)) != -1) {
		if (n != sizeof m) { // partie
			int code = stop();
			if (code) fprintf(stderr, "lecteur : aide partie, code %d\n", code); // au journal du bureau
			if (!*error && !ended_) snprintf(error, sizeof error, "%s", code == 3 ? "Les logiciels du SSD sont absents." : code == 127 || code == 126 ? "Mettez à jour les logiciels du SSD (FFmpeg)." : "La lecture s'est interrompue.");
			damage_app();
			return;
		}
		m.s[sizeof m.s - 1] = 0;
		if (m.type == E_INFO) { dur = m.t; flags = m.c; snprintf(title, sizeof title, "%s", m.s); damage_app(); }
		else if (m.type == E_ERR) { snprintf(error, sizeof error, "%s", m.s); damage_app(); }
		else if (m.type == E_POS) { pos = m.t; paused_ = m.a != 0; if (!w->min && show_bar) wm_damage(view_list ? w->r : barr); }
		else if (m.type == E_END) {
			ended_ = true;
			if (cur + 1 < nq) play_at(cur + 1);
			show_bar = true;
			damage_app();
		} else if (m.type == E_FRAME && (m.a == 0 || m.a == 1) && m.b > 0 && m.c > 0 && m.b <= LEC_W && m.c <= LEC_W && (int64_t)m.b * m.c * 4 <= (int64_t)LEC_IMAGE) {
			bool first = img < 0;
			if (img >= 0 && img != m.a) tell(L_ACK, img, 0, 0);
			img = m.a; iw = m.b; ih = m.c;
			if (!w->min && !view_list) { if (first) damage_app(); else wm_damage(video); }
		}
	}
	if (w->min && !hidden_ && sock >= 0) { hidden_ = 1; bw = bh = 0; tell(L_BOX, 0, 0, 0); } // reduite : le son seul
	// plein ecran : la barre s'efface apres 3 s sans geste, la souris qui bouge la ramene
	if (mouse_x != seen_x || mouse_y != seen_y) { seen_x = mouse_x; seen_y = mouse_y; active = now(); if (!show_bar) { show_bar = true; damage_app(); } }
	else if (w->full && show_bar && !paused_ && !drag_ && flags & E_VIDEO && now() - active > 3) { show_bar = false; damage_app(); }
}
static int fd(void) { return sock; }

// --- commandes -----------------------------------------------------------------------------------
static void toggle(void) {
	if (sock < 0) { if (cur >= 0) play_at(cur); return; }
	if (ended_) { ended_ = false; paused_ = true; }
	paused_ = !paused_;
	tell(L_PAUSE, paused_, 0, 0);
}
static void seek(int64_t t) {
	pos = t < 0 ? 0 : t > dur ? dur : t;
	if (ended_) { ended_ = false; paused_ = true; }
	tell(L_SEEK, 0, 0, pos);
}
static void set_volume(int v) { volume = iclamp(v, 0, 100); muted = 0; tell(L_VOL, volume, 0, 0); }
static void full(Win *w) { wm_ext_state(w, w->full ? X_UNFULL : X_FULL); active = now(); show_bar = true; }

// --- dessin ----------------------------------------------------------------------------------------
static void triangle(int cx, int cy, int s, int dir, Color c) { // plein, pointe a droite (1) ou a gauche (-1)
	for (int i = -s; i <= s; i++) {
		int len = (s - abs(i)) * 3 / 2 + 1;
		fill(rect(dir > 0 ? cx - s * 2 / 3 : cx + s * 2 / 3 - len, cy + i, len, 1), c);
	}
}
static void button(Rect r, int id, int shape, bool en, const char *tip) {
	bool h = en && ui_zone(r, id, 0);
	if (h) fill_round(r, 6, C_ALL, T.hover);
	Color c = en ? T.text : T.dim;
	int x = r.x + r.w / 2, y = r.y + r.h / 2;
	if (shape == 0) triangle(x + 1, y, 7, 1, c);                                                      // lecture
	else if (shape == 1) { fill_round(rect(x - 6, y - 7, 4, 15), 1, C_ALL, c); fill_round(rect(x + 2, y - 7, 4, 15), 1, C_ALL, c); } // pause
	else if (shape == 2) { fill(rect(x - 7, y - 6, 2, 13), c); triangle(x + 2, y, 6, -1, c); }          // precedent
	else if (shape == 3) { fill(rect(x + 5, y - 6, 2, 13), c); triangle(x - 2, y, 6, 1, c); }           // suivant
	else if (shape == 4) for (int i = 0; i < 4; i++) { // plein ecran : quatre coins
		int sx = i & 1 ? 1 : -1, sy = i & 2 ? 1 : -1;
		fill(rect(sx < 0 ? x - 8 : x + 3, y + sy * 6 - (sy > 0), 6, 2), c);
		fill(rect(x + sx * 8 - (sx > 0 ? 1 : 0), sy < 0 ? y - 6 : y + 1, 2, 6), c);
	} else if (shape == 5) for (int i = -1; i <= 1; i++) { fill(rect(x - 8, y + i * 5 - 1, 2, 2), c); fill(rect(x - 3, y + i * 5 - 1, 11, 2), c); } // liste
	if (tip) ui_tip(r, tip);
}
static void clock_(char *b, size_t n, int64_t ms) {
	int s = ms / 1000;
	if (s >= 3600) snprintf(b, n, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
	else snprintf(b, n, "%02d:%02d", s / 60, s % 60);
}
static void slider(Rect r, double pct, int id) { // fin, repere a la WinUI
	ui_zone(r, id | UI_DRAG, 0);
	int y = r.y + r.h / 2, x = r.x + 6 + (int)((r.w - 12) * (pct < 0 ? 0 : pct > 1 ? 1 : pct));
	fill_round(rect(r.x + 6, y - 2, r.w - 12, 4), 2, C_ALL, T.track);
	fill_round(rect(r.x + 6, y - 2, imax(0, x - r.x - 6), 4), 2, C_ALL, T.accent);
	ellipse(x, y, 7, 7, T.accent);
}
static void draw_bar(Win *w, Rect r) {
	barr = r;
	fill(r, T.panel);
	fill(rect(r.x, r.y, r.w, 1), T.line);
	char a[16], b[16];
	double p = drag_ == 1 ? drag_pct : dur ? (double)pos / dur : 0;
	clock_(a, sizeof a, drag_ == 1 ? (int64_t)(p * dur) : pos);
	clock_(b, sizeof b, dur);
	text(rect(r.x + 8, r.y + 8, 56, 24), RIGHT, F_REG, 12, T.dim, a);
	text(rect(r.x + r.w - 64, r.y + 8, 56, 24), LEFT, F_REG, 12, T.dim, b);
	seekr = rect(r.x + 68, r.y + 8, r.w - 136, 24);
	slider(seekr, p, ZL_SEEK);
	int y = r.y + 42, cx = r.x + r.w / 2;
	bool wide = r.w >= 560;
	const char *name = cur >= 0 ? (*title ? title : base_(queue[cur].path)) : "";
	if (wide) text(rect(r.x + 16, y, cx - 76 - r.x - 16, 36), LEFT, F_REG, 13, T.text, name);
	else cx = r.x + 76;
	button(rect(cx - 68, y, 36, 36), ZL_PREV, 2, cur > 0, "Précédent (P)");
	button(rect(cx - 20, y, 40, 36), ZL_TOGGLE, paused_ || ended_ || sock < 0 ? 0 : 1, cur >= 0, "Lecture, pause (Espace)");
	button(rect(cx + 32, y, 36, 36), ZL_NEXT, 3, cur + 1 < nq, "Suivant (N)");
	int x = r.x + r.w - 44;
	button(rect(x, y, 36, 36), ZL_FULL, 4, true, w->full ? "Quitter le plein écran (Échap)" : "Plein écran (F)");
	button(rect(x -= 40, y, 36, 36), ZL_LIST, 5, true, "Liste de lecture");
	if (r.w >= 440) {
		volr = rect(x - 104, y + 6, 96, 24);
		slider(volr, (muted ? 0 : volume) / 100.0, ZL_VOLUME);
		Rect mr = rect(volr.x - 36, y, 36, 36);
		ui_icon_button(mr, muted || !volume ? I_MUTE : I_SOUND, true, ZL_MUTE, 0);
		ui_tip(mr, muted ? "Rétablir le son (M)" : "Couper le son (M)");
	} else volr = rect(0, 0, 0, 0);
}
static void draw_rows(Win *w, Rect v, Media *m, int n, int filter, int id) {
	int shown = 0;
	for (int i = 0; i < n; i++) shown += !filter || m[i].video == (filter == 2);
	ui_scroll(w, v, shown * ROW);
	Rect old = gfx_clip(v);
	for (int i = 0, y = v.y - w->scroll; i < n; i++) {
		if (filter && m[i].video != (filter == 2)) continue;
		Rect c = rect(v.x + 8, y, v.w - 16, ROW - 4), seen = intersect(c, v);
		y += ROW;
		if (empty(seen)) continue;
		if (ui_zone(seen, id, i)) fill_round(c, 6, C_ALL, T.hover);
		if (m == queue && i == cur) { fill_round(c, 6, C_ALL, T.pick); fill_round(rect(c.x, c.y + 11, 3, 18), 1, C_ALL, T.accent); }
		const char *pic = m[i].video ? "f-video" : "f-son";
		picture(pic, c.x + 24, c.y + c.h / 2, 28);
		char dir[512];
		snprintf(dir, sizeof dir, "%s", m[i].path);
		char *name = strrchr(dir, '/');
		if (!name) continue;
		*name++ = 0;
		text(rect(c.x + 48, c.y + 2, c.w - 60, 20), LEFT, F_REG, 14, T.text, name);
		text(rect(c.x + 48, c.y + 20, c.w - 60, 18), LEFT, F_REG, 12, T.dim, dir);
	}
	gfx_unclip(old);
}
static void draw_library(Win *w, Rect r) {
	static const char *const tabs[] = {"Tout", "Musique", "Vidéos"};
	ui_tabs(r.x + 12, r.y + 6, tabs, 3, tab, ZL_TAB);
	const char *open_ = "Ouvrir un fichier…";
	ui_button(r.x + r.w - ui_button_w(open_) - 12, r.y + 8, open_, B_NORMAL, true, ZL_OPEN, 0);
	fill(rect(r.x, r.y + 48, r.w, 1), T.line);
	Rect v = rect(r.x, r.y + 52, r.w, r.h - 56);
	draw_rows(w, v, list, nl, tab, ZL_PLAY);
	bool none = true;
	for (int i = 0; i < nl && none; i++) none = tab && list[i].video != (tab == 2);
	if (none) ui_wrap(rect(r.x + 40, v.y + 40, r.w - 80, 60), F_REG, 14, 20, T.dim, "Aucun son ni vidéo dans Musique, Vidéos, Téléchargements, Bureau ou Documents.");
}
static void draw(Win *w, Rect r) {
	bool fs = w->full;
	if (cur < 0) {
		video = rect(r.x, r.y, r.w, r.h - BARH_);
		fill_round(r, fs ? 0 : 8, C_BL | C_BR, T.surface);
		draw_library(w, r);
	} else if (view_list) {
		fill_round(r, fs ? 0 : 8, C_BL | C_BR, T.surface);
		ui_icon_button(rect(r.x + 8, r.y + 8, 36, 32), I_BACK, true, ZL_LIST, 0);
		ui_button(r.x + 56, r.y + 8, "Bibliothèque", B_GHOST, true, ZL_BACKP, 0);
		draw_rows(w, rect(r.x, r.y + 48, r.w, r.h - 48 - BARH_), queue, nq, 0, ZL_PLAY);
		draw_bar(w, rect(r.x, r.y + r.h - BARH_, r.w, BARH_));
	} else {
		Rect v = rect(r.x, r.y, r.w, fs ? r.h : r.h - BARH_);
		video = v;
		fill(v, 0xff000000);
		Rect old = gfx_clip(v);
		if (*error) {
			icon(I_WARN, v.x + v.w / 2, v.y + v.h / 2 - 24, 32, 0xffffffff);
			text(rect(v.x + 8, v.y + v.h / 2, v.w - 16, 28), CENTER, F_REG, 14, 0xffffffff, error);
		} else if (img >= 0 && shm) {
			const uint32_t *px = (const uint32_t *)(shm + img * LEC_IMAGE);
			double z = (double)v.w / iw < (double)v.h / ih ? (double)v.w / iw : (double)v.h / ih;
			int dw = (int)(iw * z + .5), dh = (int)(ih * z + .5);
			if (abs(dw - iw) <= 2 && abs(dh - ih) <= 2) blit(px, iw, ih, v.x + (v.w - iw) / 2, v.y + (v.h - ih) / 2, false); // deja a la taille
			else img_show(px, iw, ih, rect(v.x + (v.w - dw) / 2, v.y + (v.h - dh) / 2, dw, dh), v);
		} else if (!(flags & E_VIDEO) && cur >= 0) {
			picture("f-son", v.x + v.w / 2, v.y + v.h / 2 - 28, 64);
			text(rect(v.x + 16, v.y + v.h / 2 + 16, v.w - 32, 24), CENTER, F_REG, 16, 0xffffffff, *title ? title : base_(queue[cur].path));
		}
		if (flags & E_MUET) text(rect(v.x + 8, v.y + 8, v.w - 16, 20), LEFT, F_REG, 12, 0xffc5c5c5, "Aucune sortie son : lecture muette.");
		gfx_unclip(old);
		ui_zone(v, ZL_TOGGLE | UI_DRAG, 1);
		if (!fs || show_bar) draw_bar(w, rect(r.x, r.y + r.h - BARH_, r.w, BARH_));
		else { barr = seekr = volr = rect(0, 0, 0, 0); }
		int nw = v.w, nh = v.h;
		if (sock >= 0 && (nw != bw || nh != bh)) { bw = nw; bh = nh; hidden_ = 0; tell(L_BOX, nw, nh, 0); }
	}
	if (pick.on) pick_draw(&pick, r, ZL_PICK);
}

// --- entrees -------------------------------------------------------------------------------------
static void picked(Win *w, int a) {
	if (a == 1) { lecteur_open(pick.path); return; }
	wm_damage(w->r);
}
static void action(Win *w, int id, int arg) {
	if (id == ZL_PICK) { picked(w, pick_action(&pick, arg)); return; }
	active = now();
	if (id == ZL_TAB) { tab = arg; w->scroll = 0; }
	else if (id == ZL_OPEN) pick_open(&pick, false, NULL, SONS " " VIDEOS);
	else if (id == ZL_PLAY && view_list && cur >= 0) play_at(arg);
	else if (id == ZL_PLAY && arg < nl) { // la liste montree devient la liste de lecture
		int i = 0;
		nq = 0;
		for (int k = 0; k < nl; k++) if (!tab || list[k].video == (tab == 2)) { if (k == arg) i = nq; queue[nq++] = list[k]; }
		w->scroll = 0;
		play_at(i);
	} else if (id == ZL_PREV) { if (pos > 3000) seek(0); else play_at(cur - 1); }
	else if (id == ZL_NEXT) play_at(cur + 1);
	else if (id == ZL_TOGGLE) toggle();
	else if (id == ZL_LIST) { view_list = !view_list; w->scroll = 0; if (view_list && w->full) full(w); }
	else if (id == ZL_BACKP) { stop(); cur = -1; view_list = false; w->scroll = 0; scan(); }
	else if (id == ZL_FULL) full(w);
	else if (id == ZL_MUTE) { muted = !muted; tell(L_VOL, muted ? 0 : volume, 0, 0); }
	wm_damage(w->r);
}
static double along(Rect r, int x) { double p = (double)(x - r.x - 6) / imax(1, r.w - 12); return p < 0 ? 0 : p > 1 ? 1 : p; }
static void mouse(Win *w, int x, int y, int what) {
	static double clicked;
	if (pick.on) return;
	active = now();
	if (what == MS_DOWN) {
		if (inside(seekr, x, y) && dur) drag_ = 1;
		else if (inside(volr, x, y)) drag_ = 2;
		else if (cur >= 0 && !view_list && inside(video, x, y)) { // un clic : pause ; deux : plein ecran
			if (!show_bar) show_bar = true;
			else if (now() - clicked < 0.4) { toggle(); full(w); clicked = 0; }
			else { toggle(); clicked = now(); }
		}
	}
	if (drag_ == 1) {
		drag_pct = along(seekr, x);
		if (what == MS_UP || now() - seek_sent > 0.15) { seek((int64_t)(drag_pct * dur)); seek_sent = now(); }
	} else if (drag_ == 2) set_volume((int)(along(volr, x) * 100 + .5));
	if (what == MS_UP) drag_ = 0;
	wm_damage(w->r);
}
static bool key(Win *w, Key k) {
	if (pick.on) { picked(w, pick_key(&pick, k)); return true; }
	uint32_t s = lower_sym(k.sym);
	active = now(); show_bar = true;
	if ((k.mods & M_CTRL) && s == XKB_KEY_o) pick_open(&pick, false, NULL, SONS " " VIDEOS);
	else if (k.mods & (M_CTRL | M_ALT) || cur < 0) return false;
	else if (s == XKB_KEY_space || s == XKB_KEY_k) toggle();
	else if (s == XKB_KEY_Left) seek(pos - (k.mods & M_SHIFT ? 30000 : 10000));
	else if (s == XKB_KEY_Right) seek(pos + (k.mods & M_SHIFT ? 30000 : 10000));
	else if (s == XKB_KEY_Up) set_volume(volume + 5);
	else if (s == XKB_KEY_Down) set_volume(volume - 5);
	else if (s == XKB_KEY_f || s == XKB_KEY_F11) full(w);
	else if (s == XKB_KEY_Escape && w->full) full(w);
	else if (s == XKB_KEY_m) action(w, ZL_MUTE, 0);
	else if (s == XKB_KEY_n) play_at(cur + 1);
	else if (s == XKB_KEY_p) action(w, ZL_PREV, 0);
	else return false;
	wm_damage(w->r);
	return true;
}
static void wheel(Win *w, int d) {
	if (pick.on) pick_wheel(&pick, d);
	else if (cur >= 0 && !view_list) set_volume(volume + d * 5);
	else w->scroll = iclamp(w->scroll - d * ROW * 2, 0, w->scroll_max);
}
static void opened(Win *w) { (void)w; scan(); }
static void closed(Win *w) {
	(void)w;
	stop();
	pick_close(&pick);
	free(list); free(queue); list = queue = NULL;
	nl = nq = 0; cur = -1; view_list = false; show_bar = true;
}
const App app_lecteur = {.img = "lecteur", .name = "Lecteur multimédia", .words = "musique video son film audio media player", .icon = I_SOUND, .tile = 0xff6a6a6a,
	.w = 800, .h = 540, .min_w = 420, .min_h = 320, .open = opened, .draw = draw, .action = action, .key = key, .mouse = mouse, .wheel = wheel, .close = closed,
	.fd = fd, .readable = readable};
