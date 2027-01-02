// Terminal facon Windows Terminal : onglets, menu, copier et coller, recherche, zoom, liens. Chaque onglet est un bash
// dans son pseudo-terminal, affiche par libvterm, avec 2000 lignes d'historique.
#include "app_commun.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pty.h>
#include <signal.h>
#include <sys/epoll.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <vterm.h>
#include <xkbcommon/xkbcommon-keysyms.h>

enum { Z_TAB = 1, Z_SHUT, Z_NEW, Z_ASK, Z_DROP, Z_MENU, Z_FIND, Z_FPREV, Z_FNEXT, Z_FCLOSE };
enum { T_NEW = 1, T_COPY, T_PASTE, T_ALL, T_FIND, T_CLEAR, T_IN, T_OUT, T_RESET, T_CLOSE, T_SUGG };
static int fs = 15; // taille du texte : Ctrl + / - / 0, Ctrl+molette
#define FS fs
#define CW ((fs * 3 + 2) / 5)
#define CH (fs * 4 / 3)
#define PAD 10
#define BACK 2000
#define TABS 8
#define BARH 34
typedef struct {
	VTerm *vt;
	VTermScreen *scr;
	int pty, back, head, view; // view : lignes remontees
	pid_t child;
	VTermPos cursor;
	bool cursor_on;
	long sa, sb; // selection, en cellules depuis le haut de l'ecran (negatif : historique) ; egales : aucune
	bool keep, done; // programme lance directement : l'onglet reste lisible apres sa fin
	int prow, pcol;   // fin de l'invite, la ou commence la saisie ; prow < 0 : pas a l'invite
	char typed[256], ghost[256]; // ce qui est tape, et la suite proposee en grise
	char title[40], later[64]; // later : commande a envoyer quand le shell aura affiche son invite
	struct { VTermScreenCell *c; int n; } hist[BACK];
} Tab;
static Tab *tab[TABS];
static int ntab, act, rows = 24, cols = 80, ep = -1;
static pid_t dead[16]; // shells fermes pas encore ramasses
static Ask ask;
static Menu menu;
static bool finding, missed; // barre de recherche ouverte ; rien trouve
static char needle[128];

static Rect screen_rect(Rect r) { return rect(r.x, r.y + BARH, r.w, r.h - BARH); }
// Seules les lignes r0 a r1 - 1 de l'ecran ont change : inutile de refaire toute la fenetre. Une ligne de marge de
// chaque cote (un accent ou un emoji peut depasser de sa case). Historique, selection, recherche, menu ou question
// affiches : la fenetre entiere, comme avant.
static void damage_rows(int r0, int r1) {
	Tab *t = tab[act];
	if (!wm_visible(&app_terminal)) return;
	if (t->view || t->sa != t->sb || finding || menu.on || ask.on) { wm_damage_app(&app_terminal); return; }
	Win *w = wm_win(&app_terminal);
	wm_damage(rect(w->r.x, screen_rect(wm_content(w)).y + PAD + (r0 - 1) * CH, w->r.w, (r1 - r0 + 2) * CH));
}
static int on_damage(VTermRect r, void *u) { if (ntab && u == tab[act]) damage_rows(r.start_row, r.end_row); return 1; }
static int on_cursor(VTermPos p, VTermPos o, int vis, void *u) {
	(void)vis;
	((Tab *)u)->cursor = p;
	if (ntab && u == tab[act]) { damage_rows(o.row, o.row + 1); damage_rows(p.row, p.row + 1); }
	return 1;
}
static int on_prop(VTermProp p, VTermValue *v, void *u) {
	Tab *t = u;
	if (p == VTERM_PROP_CURSORVISIBLE) { t->cursor_on = v->boolean; if (ntab && t == tab[act]) damage_rows(t->cursor.row, t->cursor.row + 1); }
	return 1;
}
static int on_push(int n, const VTermScreenCell *c, void *u) {
	Tab *t = u;
	int h = t->head;
	free(t->hist[h].c);
	t->hist[h].c = malloc(n * sizeof *c);
	t->hist[h].n = t->hist[h].c ? n : 0;
	if (t->hist[h].c) memcpy(t->hist[h].c, c, n * sizeof *c);
	t->head = (h + 1) % BACK;
	if (t->back < BACK) t->back++;
	if (t->view) t->view = imin(t->view + 1, t->back);
	if (t->prow >= 0) t->prow--; // la ligne d'invite remonte avec le reste
	if (t->sa != t->sb) { t->sa -= cols; t->sb -= cols; }
	return 1;
}
static int on_pop(int n, VTermScreenCell *c, void *u) {
	Tab *t = u;
	if (!t->back) return 0;
	t->head = (t->head + BACK - 1) % BACK; t->back--;
	for (int i = 0; i < n; i++)
		if (i < t->hist[t->head].n) c[i] = t->hist[t->head].c[i];
		else { memset(&c[i], 0, sizeof *c); c[i].width = 1; vterm_state_get_default_colors(vterm_obtain_state(t->vt), &c[i].fg, &c[i].bg); }
	t->view = imin(t->view, t->back);
	return 1;
}
static const VTermScreenCallbacks cbs = {.damage = on_damage, .movecursor = on_cursor, .settermprop = on_prop, .sb_pushline = on_push, .sb_popline = on_pop};

static void tsend(Tab *t, const char *s, size_t n);
// --- suggestion : la suite probable de la commande, en grise apres le curseur ----------------------
// Le shell dit ou finit son invite (OSC 133;B) et quand la commande part (133;C) : /etc/profile.d/beretos-shell.sh. Le reste se
// lit a l'ecran. Rien n'est tape a la place de l'utilisateur tant qu'il n'appuie pas sur Tab ou sur la fleche droite.
#define PAST 400
static char *past[PAST]; // commandes deja tapees, la plus recente en dernier
static int npast;
static bool sugg = true, asking; // asking : beretos __complete en cours
static char asked[256];
static void remember(const char *s, size_t n) {
	while (n && s[n - 1] == ' ') n--;
	if (n < 3 || *s == ' ' || n > 250) return; // une espace devant : la commande ne se retient pas, comme dans bash
	for (int i = 0; i < npast; i++)
		if (!strncmp(past[i], s, n) && !past[i][n]) { char *p = past[i]; memmove(past + i, past + i + 1, (npast - 1 - i) * sizeof *past); past[npast - 1] = p; return; }
	if (npast == PAST) { free(past[0]); memmove(past, past + 1, --npast * sizeof *past); }
	if ((past[npast] = strndup(s, n))) npast++;
}
static void sugg_load(void) { // le reglage, relu a chaque invite (beretos config suggestions off) ; l'historique, une fois
	static bool once;
	char b[2048];
	const char *f = getenv("BERETOS_OPTIONS") ?: "/data/beretos/options";
	sugg = !(read_file(f, b, sizeof b) && strstr(b, "suggestions=non"));
	if (once) return;
	once = true;
	FILE *h = fopen(getenv("BUREAU_HISTORIQUE") ?: "/root/.bash_history", "re");
	char l[1024];
	while (h && fgets(l, sizeof l, h)) if (*l != '#') remember(l, strcspn(l, "\n"));
	if (h) fclose(h);
}
static void sugg_saved(char *out, int status, int arg) { (void)out; (void)arg; if (status) toast(I_TERM, "Réglage non enregistré", "Il ne vaut que jusqu'au redémarrage."); }
static size_t screen_text(Tab *t, VTermPos to, char *out, size_t max) { // de la fin de l'invite jusqu'a to
	size_t n = 0;
	for (long i = (long)t->prow * cols + t->pcol, end = (long)to.row * cols + to.col; i < end; i++) {
		VTermScreenCell c;
		if (n + 5 >= max || !vterm_screen_get_cell(t->scr, (VTermPos){i / cols, i % cols}, &c)) return 0;
		if (c.chars[0] == (uint32_t)-1) continue; // seconde moitie d'un caractere large
		n += utf8_put(out + n, c.chars[0] ? c.chars[0] : ' ');
	}
	out[n] = 0;
	return n;
}
static int on_osc(int command, VTermStringFragment f, void *u) {
	Tab *t = u;
	if (command != 133 || !f.initial || !f.len) return 0;
	VTermPos p;
	vterm_screen_flush_damage(t->scr);
	vterm_state_get_cursorpos(vterm_obtain_state(t->vt), &p);
	if (*f.str == 'B') { t->prow = p.row; t->pcol = p.col; sugg_load(); }
	if (*f.str == 'C') { // la commande part : on la retient
		char l[256];
		if (t->prow >= 0) remember(l, screen_text(t, p, l, sizeof l));
		t->prow = -1;
	}
	if (*f.str == 'B' || *f.str == 'C') t->ghost[0] = t->typed[0] = 0;
	return 1;
}
static const VTermStateFallbacks marks = {.osc = on_osc};
static bool tame(const char *s) { // rien a proteger par des guillemets
	for (; *s; s++) if ((unsigned char)*s < 128 && !isalnum((unsigned char)*s) && !strchr("._/+-@%,:=", *s)) return false;
	return true;
}
// Le nom le plus court du dossier qui commence par pre ; rend sa suite.
static void from_dir(const char *dir, const char *pre, bool programs, char *best, size_t max) {
	DIR *d = opendir(dir);
	size_t n = strlen(pre);
	int seen = 0;
	for (struct dirent *e; d && seen++ < 4000 && (e = readdir(d));) {
		if (strncmp(e->d_name, pre, n) || !e->d_name[n] || (e->d_name[0] == '.' && !n) || !tame(e->d_name)) continue;
		char r[256];
		snprintf(r, sizeof r, "%s%s", e->d_name + n, programs ? "" : e->d_type == DT_DIR ? "/" : "");
		size_t a = strlen(r), b = strlen(best);
		if (a < max && (!b || a < b || (a == b && strcmp(r, best) < 0))) strcpy(best, r);
	}
	if (d) closedir(d);
}
static void ask_beretos(Tab *t);
static void answered_beretos(char *out, int status, int arg) { // une proposition par ligne : la premiere
	(void)arg;
	asking = false;
	Tab *t = ntab ? tab[act] : NULL;
	if (!t || t->prow < 0 || !sugg || !t->typed[0]) return;
	if (strcmp(t->typed, asked)) { if (!t->ghost[0] && !strncmp(t->typed, "beretos ", 8)) ask_beretos(t); return; } // il a continue a taper
	const char *w = strrchr(asked, ' ') + 1;
	size_t n = strlen(w), l = out ? strcspn(out, "\n") : 0;
	if (status || l <= n || l >= sizeof t->ghost || strncmp(out, w, n) || !strncmp(out, "__files", 7)) return;
	snprintf(t->ghost, sizeof t->ghost, "%.*s", (int)(l - n), out + n);
	damage_rows(t->cursor.row, t->cursor.row + 1);
}
static void ask_beretos(Tab *t) {
	static char words[256], at[8];
	const char *argv[24] = {"beretos", "__complete", at};
	int n = 3;
	if (asking) return;
	strcpy(asked, t->typed); strcpy(words, t->typed);
	char *p = words + 8;
	for (char *w; n < 22 && (w = strsep(&p, " "));) if (*w || !p) argv[n++] = w; // le dernier mot, meme vide
	snprintf(at, sizeof at, "%d", n - 3);
	asking = true;
	job_run(argv, answered_beretos, 0);
}
static void suggest(Tab *t) {
	char l[256];
	size_t n = 0;
	VTermScreenCell c;
	if (sugg && t->prow >= 0 && ntab && t == tab[act]) {
		n = screen_text(t, t->cursor, l, sizeof l);
		for (int x = t->cursor.col; n && x < cols; x++) // curseur au milieu de la ligne : rien a proposer
			if (vterm_screen_get_cell(t->scr, (VTermPos){t->cursor.row, x}, &c) && c.chars[0] && c.chars[0] != ' ') n = 0;
	}
	if (!n) l[0] = 0;
	if (!strcmp(l, t->typed)) return;
	strcpy(t->typed, l);
	bool had = t->ghost[0];
	t->ghost[0] = 0;
	if (had) damage_rows(t->cursor.row, t->cursor.row + 1);
	if (!n || l[0] == ' ') return;
	for (int i = npast - 1; i >= 0 && !t->ghost[0]; i--) // deja tape un jour : le plus recent
		if (!strncmp(past[i], l, n) && past[i][n]) snprintf(t->ghost, sizeof t->ghost, "%s", past[i] + n);
	const char *w = strrchr(l, ' ');
	if (!t->ghost[0] && !strncmp(l, "beretos ", 8)) { ask_beretos(t); return; }
	if (!t->ghost[0] && !w && n >= 2 && !strchr(l, '/')) { // nom d'un programme
		if (!strncmp("beretos", l, n) && n < 7) strcpy(t->ghost, "beretos" + n);
		static const char *const bin[] = {"/usr/bin", "/bin", "/usr/sbin", "/sbin"};
		for (int i = 0; i < 4 && !t->ghost[0]; i++) from_dir(bin[i], l, true, t->ghost, sizeof t->ghost);
	} else if (!t->ghost[0]) { // nom d'un fichier, depuis le dossier du shell
		w = w ? w + 1 : l;
		const char *s = strrchr(w, '/'), *pre = s ? s + 1 : w;
		char dir[600];
		pid_t f = tcgetpgrp(t->pty);
		if (tame(w) && (*pre || s) && *w != '-') {
			if (*w == '/') snprintf(dir, sizeof dir, "%.*s", (int)(s - w + 1), w);
			else snprintf(dir, sizeof dir, "/proc/%d/cwd/%.*s", (int)(f > 0 ? f : t->child), s ? (int)(s - w + 1) : 0, w);
			from_dir(dir, pre, false, t->ghost, sizeof t->ghost);
		}
	}
	if (t->ghost[0]) damage_rows(t->cursor.row, t->cursor.row + 1);
}
static void feed(Tab *t) { // ce que le shell a ecrit
	char b[16384];
	ssize_t n = 0;
	int budget = 8; // garder la main pour l'affichage
	bool got = false;
	while (budget-- && (n = read(t->pty, b, sizeof b)) > 0) vterm_input_write(t->vt, b, n), got = true;
	vterm_screen_flush_damage(t->scr);
	if (got) suggest(t);
	if (got && t->later[0]) { tsend(t, t->later, strlen(t->later)); t->later[0] = 0; }
}
// Ecrit tout vers le shell ; si son tampon est plein, on le vide en lisant sa sortie.
static void tsend(Tab *t, const char *s, size_t n) {
	for (int tries = 0; n && tries < 200;) {
		ssize_t w = write(t->pty, s, n);
		if (w > 0) { s += w; n -= w; continue; }
		if (w < 0 && errno != EAGAIN && errno != EINTR) return;
		struct pollfd p = {t->pty, POLLIN | POLLOUT, 0};
		poll(&p, 1, 10);
		if (p.revents & POLLIN) feed(t);
		tries++;
	}
}
static void flush(Tab *t) {
	char b[4096];
	size_t n;
	while ((n = vterm_output_read(t->vt, b, sizeof b)) > 0) tsend(t, b, n);
}
static void reap(void) {
	for (int i = 0; i < 16; i++)
		if (dead[i]) { if (waitpid(dead[i], NULL, WNOHANG)) dead[i] = 0; else kill(-dead[i], SIGKILL); }
}
static void tab_free(int i) {
	Tab *t = tab[i];
	if (t->child > 0) { kill(t->child, SIGHUP); kill(t->child, SIGCONT); }
	epoll_ctl(ep, EPOLL_CTL_DEL, t->pty, NULL);
	close(t->pty);
	if (t->child > 0 && !waitpid(t->child, NULL, WNOHANG)) for (int k = 0; k < 16; k++) if (!dead[k]) { dead[k] = t->child; break; }
	vterm_free(t->vt);
	for (int k = 0; k < BACK; k++) free(t->hist[k].c);
	free(t);
	memmove(tab + i, tab + i + 1, (--ntab - i) * sizeof *tab);
	if (act > i || act >= ntab) act = imax(0, act - 1);
}
static void tab_new(const char *dir, const char *const argv[]) {
	reap();
	if (ntab == TABS) { toast(I_TERM, "Trop d'onglets", "Fermez-en un d'abord."); return; }
	if (ep < 0 && (ep = epoll_create1(EPOLL_CLOEXEC)) < 0) return;
	Tab *t = calloc(1, sizeof *t);
	if (!t) return;
	struct winsize ws = {.ws_row = rows, .ws_col = cols};
	t->child = forkpty(&t->pty, NULL, NULL, &ws);
	if (t->child == 0) {
		sigset_t none;
		sigemptyset(&none);
		sigprocmask(SIG_SETMASK, &none, NULL);
		signal(SIGPIPE, SIG_DFL);
		setenv("TERM", "xterm-256color", 1);
		setenv("COLORTERM", "truecolor", 1);
		setenv("TERM_PROGRAM", "beretos", 1); // l'invite y signale ou commence la saisie
		setenv("HOME", "/root", 1);
		if ((!dir || chdir(dir)) && chdir("/root") && chdir("/")) _exit(1);
		if (argv) { execvp(argv[0], (char *const *)argv); perror(argv[0]); _exit(127); }
		execlp("atelier", "atelier", "--terminal", NULL); // vim, gcc... si le SSD les a, sinon bash seul
		execlp("bash", "bash", "-l", NULL);
		execlp("sh", "sh", "-l", NULL);
		_exit(127);
	}
	if (t->child < 0) { free(t); toast(I_TERM, "Terminal indisponible", "Impossible de lancer un shell."); return; }
	fcntl(t->pty, F_SETFL, O_NONBLOCK);
	fcntl(t->pty, F_SETFD, FD_CLOEXEC);
	epoll_ctl(ep, EPOLL_CTL_ADD, t->pty, &(struct epoll_event){.events = EPOLLIN, .data.fd = t->pty});
	t->cursor_on = true;
	t->prow = -1;
	strcpy(t->title, "Terminal");
	if (argv) { // titre : le nom du dernier argument (le programme ouvert)
		int k = 0;
		while (argv[k + 1]) k++;
		const char *b = strrchr(argv[k], '/');
		snprintf(t->title, sizeof t->title, "%s", b ? b + 1 : argv[k]);
		t->keep = true;
	}
	t->vt = vterm_new(rows, cols);
	vterm_set_utf8(t->vt, 1);
	t->scr = vterm_obtain_screen(t->vt);
	vterm_screen_set_callbacks(t->scr, &cbs, t);
	vterm_screen_enable_altscreen(t->scr, 1);
	vterm_screen_set_unrecognised_fallbacks(t->scr, &marks, t);
	vterm_screen_set_damage_merge(t->scr, VTERM_DAMAGE_SCROLL);
	vterm_screen_reset(t->scr, 1);
	act = ntab;
	tab[ntab++] = t;
}
static void tab_close(int i) {
	tab_free(i);
	if (ntab) wm_damage_app(&app_terminal);
	else wm_close(wm_win(&app_terminal));
}
static void stop(Win *w) {
	(void)w;
	while (ntab) tab_free(ntab - 1);
	if (ep >= 0) close(ep);
	ep = -1; ask.on = menu.on = finding = false;
	reap();
}
static void fit(Win *w) {
	Rect r = wm_content(w);
	int c = imax(20, (r.w - 2 * PAD) / CW), l = imax(4, (r.h - BARH - 2 * PAD) / CH);
	if (c == cols && l == rows) return;
	cols = c; rows = l;
	for (int i = 0; i < ntab; i++) {
		tab[i]->sa = tab[i]->sb = 0;
		tab[i]->prow = -1; tab[i]->ghost[0] = tab[i]->typed[0] = 0; // bash redessine son invite a la nouvelle taille
		vterm_set_size(tab[i]->vt, rows, cols);
		ioctl(tab[i]->pty, TIOCSWINSZ, &(struct winsize){.ws_row = rows, .ws_col = cols});
	}
}
static void start(Win *w) { fit(w); tab_new(NULL, NULL); }
static pid_t front(const Tab *t) { if (t->keep) return t->done ? 0 : t->child; pid_t f = tcgetpgrp(t->pty); return f > 0 && f != t->child ? f : 0; } // programme en cours
static void title(Tab *t) {
	char p[64], b[40];
	if (t->keep) return;
	pid_t f = front(t);
	snprintf(p, sizeof p, "/proc/%d/comm", (int)(f ? f : t->child));
	if (!read_file(p, b, sizeof b)) return;
	b[strcspn(b, "\n")] = 0;
	if (strcmp(b, t->title)) { strcpy(t->title, b); wm_damage_app(&app_terminal); }
}
// Les 16 couleurs de base : douces et lisibles sur nos fonds (celles de libvterm sont pures et criardes).
static const Color pal[2][16] = {
	{0xff3c4048, 0xfff0808a, 0xff93d197, 0xffe6c384, 0xff82b4f5, 0xffc7a0ee, 0xff78cfd4, 0xffd4d4d4, 0xff8b9099, 0xffff9fa6, 0xffabe3ae, 0xfff5d8a0, 0xffa6cbff, 0xffdcbcff, 0xff9ce4e8, 0xffffffff},
	{0xff24292f, 0xffb3261e, 0xff23702a, 0xff855600, 0xff1d5bb8, 0xff853aa8, 0xff0c6a73, 0xff5c6167, 0xff666b72, 0xffc4352b, 0xff2a7d32, 0xff916000, 0xff2767ca, 0xff9647ba, 0xff10747d, 0xff1a1a1a},
};
static Color rgb(Tab *t, VTermColor c, bool fg, bool plain) { // plain : sur le fond normal
	if (fg ? VTERM_COLOR_IS_DEFAULT_FG(&c) : VTERM_COLOR_IS_DEFAULT_BG(&c)) return fg ? T.text : T.panel;
	if (VTERM_COLOR_IS_INDEXED(&c) && c.indexed.idx < 16) return pal[theme_light][c.indexed.idx];
	vterm_screen_convert_color_to_rgb(t->scr, &c);
	Color v = 0xff000000u | c.rgb.red << 16 | c.rgb.green << 8 | c.rgb.blue;
	// Lisibilite : un bleu sombre sur fond noir, ou un jaune pale sur fond clair, est rapproche de la couleur du texte.
	int lum = (c.rgb.red * 3 + c.rgb.green * 6 + c.rgb.blue) / 10;
	if (fg && plain && (theme_light ? lum > 110 : lum < 110)) v = 0xff000000u | ((v >> 1 & 0x7f7f7f) + (T.text >> 1 & 0x7f7f7f));
	return v;
}
static bool cell_at(Tab *t, int hl, int x, VTermScreenCell *c) {
	if (hl >= 0) return hl < rows && vterm_screen_get_cell(t->scr, (VTermPos){hl, x}, c);
	if (-hl > t->back) return false;
	int k = (t->head + hl + BACK) % BACK;
	if (x >= t->hist[k].n) return false;
	*c = t->hist[k].c[x];
	return true;
}
// Une ligne en texte simple : un octet par cellule (les lettres hors ASCII deviennent « ? »).
static void line_text(Tab *t, int hl, char *out, int n) {
	VTermScreenCell c;
	int x = 0;
	for (; x < cols && x < n - 1; x++) out[x] = cell_at(t, hl, x, &c) && c.chars[0] >= 32 && c.chars[0] < 127 ? (char)c.chars[0] : c.chars[0] > 127 ? '?' : ' ';
	out[x] = 0;
}
// L'adresse web qui commence a partir de from : son debut, ou -1 ; *len recoit sa longueur.
static int link_at(const char *l, int from, int *len) {
	for (const char *h = strstr(l + from, "http"); h; h = strstr(h + 4, "http")) {
		if (strncmp(h, "http://", 7) && strncmp(h, "https://", 8)) continue;
		int n = strcspn(h, " \"'<>`|{}^\\");
		while (n && strchr(".,;:!?)]", h[n - 1])) n--;
		if (n > 8) { *len = n; return h - l; }
	}
	return -1;
}
static void link_done(char *out, int status, int arg) {
	(void)out; (void)arg;
	if (status == 3) toast(I_GLOBE, "Firefox n'est pas installé", "Le lien reste dans le terminal.");
}
static void find(Tab *t, int way) { // way : -1 vers le haut (le plus recent d'abord), 1 vers le bas
	size_t k = strlen(needle);
	missed = false;
	if (!k || (int)k > cols) { t->sa = t->sb = 0; return; }
	char l[512];
	long from = t->sa != t->sb ? t->sa : way < 0 ? (long)rows * cols : -(long)t->back * cols - 1;
	long best = 0;
	bool got = false;
	for (int turn = 0; turn < 2 && !got; turn++) { // puis en repartant de l'autre bout
		for (int i = 0; i < t->back + rows && !got; i++) {
			int hl = way < 0 ? rows - 1 - i : i - t->back;
			line_text(t, hl, l, sizeof l);
			for (const char *h = l; (h = strcasestr(h, needle)); h++) {
				long at = (long)hl * cols + (h - l);
				if (turn || (way < 0 ? at < from : at > from)) { best = at; got = true; if (way > 0) break; }
			}
		}
	}
	if (!got) { missed = true; t->sa = t->sb = 0; return; }
	t->sa = best; t->sb = best + k;
	int x = ((best % cols) + cols) % cols, hl = (best - x) / cols;
	if (hl + t->view < 0 || hl + t->view >= rows) t->view = iclamp(rows / 2 - hl, 0, t->back);
}
static void draw_find(Rect r) {
	Rect b = rect(r.x + r.w - imin(380, r.w - 16) - 12, r.y + BARH + 6, imin(380, r.w - 16), 44);
	ui_zone(b, Z_FIND, 1);
	shadow(b, 8, 12, T.shadow);
	fill_round(b, 8, C_ALL, T.surface);
	stroke_round(b, 8, missed ? T.danger : T.line);
	ui_field(rect(b.x + 6, b.y + 6, b.w - 114, BTN_H), "Rechercher", needle, true, Z_FIND, 0);
	ui_icon_button(rect(b.x + b.w - 102, b.y + 7, 30, 30), I_UP, true, Z_FPREV, 0);
	Rect dn = rect(b.x + b.w - 70, b.y + 7, 30, 30);
	if (ui_zone(dn, Z_FNEXT, 0)) fill_round(dn, 5, C_ALL, T.hover);
	icon(I_DOWN, dn.x + 15, dn.y + 15, 18, T.text);
	ui_icon_button(rect(b.x + b.w - 36, b.y + 7, 30, 30), I_CLOSE, true, Z_FCLOSE, 0);
}
static void draw_tabs(Rect r) {
	fill(rect(r.x, r.y, r.w, BARH), T.surface);
	int tw = imin(200, (r.w - 92) / imax(1, ntab)), x = r.x + 8;
	for (int i = 0; i < ntab; i++, x += tw) {
		Rect b = rect(x, r.y + 4, tw - 4, BARH - 8), c = rect(x + tw - 30, r.y + 7, 22, BARH - 14);
		bool h = ui_zone(b, Z_TAB, i);
		if (i == act) fill_round(b, 5, C_ALL, T.panel); else if (h) fill_round(b, 5, C_ALL, T.hover);
		icon(I_TERM, b.x + 14, b.y + b.h / 2, 14, i == act ? T.accent : T.dim);
		text(rect(b.x + 28, b.y, b.w - 56, b.h), LEFT, i == act ? F_BOLD : F_REG, 13, T.text, tab[i]->title);
		if (ui_zone(c, Z_SHUT, i)) fill_round(c, 4, C_ALL, T.hover);
		icon(I_CLOSE, c.x + 11, c.y + c.h / 2, 12, T.dim);
	}
	Rect p = rect(x + 2, r.y + 4, 28, BARH - 8);
	if (ui_zone(p, Z_NEW, 0)) fill_round(p, 5, C_ALL, T.hover);
	text(p, CENTER, F_REG, 20, T.text, "+");
	Rect dd = rect(p.x + p.w + 2, r.y + 4, 28, BARH - 8);
	if (ui_zone(dd, Z_DROP, 0)) fill_round(dd, 5, C_ALL, T.hover);
	icon(I_DOWN, dd.x + 14, dd.y + dd.h / 2, 12, T.text);
	fill(rect(r.x, r.y + BARH - 1, r.w, 1), T.line);
}
static void draw(Win *w, Rect r) {
	fill_round(r, w->max ? 0 : 8, C_BL | C_BR, T.panel);
	if (!ntab) { text(r, CENTER, F_REG, 14, T.dim, "Entrée pour ouvrir une nouvelle session"); return; }
	fit(w);
	draw_tabs(r);
	Tab *t = tab[act];
	Rect s = screen_rect(r);
	long lo = t->sa < t->sb ? t->sa : t->sb, hi = t->sa < t->sb ? t->sb : t->sa;
	Rect clipped = gfx_clip(rect(-99999, -99999, 199999, 199999)); // la zone redessinee, sans la changer
	gfx_unclip(clipped);
	for (int y = 0; y < rows; y++) {
		int top = s.y + PAD + y * CH, hl = y - t->view;
		if (top + 2 * CH <= clipped.y || top - CH >= clipped.y + clipped.h) continue; // rien d'elle n'y parviendrait
		char plain[512];
		line_text(t, hl, plain, sizeof plain);
		for (int at = 0, ln; (at = link_at(plain, at, &ln)) >= 0; at += ln) // liens : Ctrl+clic les ouvre
			fill(rect(s.x + PAD + at * CW, s.y + PAD + y * CH + CH - 2, ln * CW, 1), T.dim);
		for (int x = 0; x < cols; x++) {
			VTermScreenCell cell;
			if (!cell_at(t, hl, x, &cell)) continue;
			Rect b = rect(s.x + PAD + x * CW, s.y + PAD + y * CH, CW * imax(1, cell.width), CH);
			Color fg = rgb(t, cell.fg, true, VTERM_COLOR_IS_DEFAULT_BG(&cell.bg) && !cell.attrs.reverse), bg = rgb(t, cell.bg, false, false);
			if (cell.attrs.reverse) { Color c = fg; fg = bg; bg = c; }
			long at = (long)hl * cols + x;
			if (at >= lo && at < hi) bg = T.line;
			if (t->cursor_on && hl == t->cursor.row && x == t->cursor.col) { bg = T.accent; fg = T.on_accent; }
			if (bg != T.panel) fill(b, bg);
			if (cell.chars[0] && cell.chars[0] != ' ' && cell.chars[0] != (uint32_t)-1) {
				char ch[4 * VTERM_MAX_CHARS_PER_CELL + 1]; // la lettre et ses accents
				int n = 0;
				for (int i = 0; i < VTERM_MAX_CHARS_PER_CELL && cell.chars[i]; i++) n += utf8_put(ch + n, cell.chars[i]);
				ch[n] = 0;
				glyph_s(cell.attrs.bold ? F_MONOB : F_MONO, FS, b.x, b.y + FS, fg, ch);
			}
			if (cell.attrs.underline) fill(rect(b.x, b.y + CH - 3, b.w, 1), fg);
		}
	}
	if (t->ghost[0] && !t->view && t->cursor_on) { // la suite proposee, apres le curseur
		const char *g = t->ghost;
		Color ink = 0xff000000u | (((T.text >> 2 & 0x3f3f3f) + (T.text >> 3 & 0x1f1f1f) + (T.panel >> 1 & 0x7f7f7f) + (T.panel >> 3 & 0x1f1f1f)) & 0xffffff);
		for (int x = t->cursor.col; *g && x < cols; x++) {
			const char *at = g;
			utf8_next(&g);
			glyph_s(F_MONO, FS, s.x + PAD + x * CW, s.y + PAD + t->cursor.row * CH + FS, x == t->cursor.col ? T.on_accent : ink, at);
		}
	}
	if (t->view) { // position dans l'historique
		int h = imax(24, (s.h - 8) * rows / (rows + t->back)), y = s.y + 4 + (s.h - 8 - h) * (t->back - t->view) / imax(1, t->back);
		fill_round(rect(s.x + s.w - 7, y, 4, h), 2, C_ALL, T.dim);
	}
	if (finding) draw_find(r);
	menu_draw(&menu, r, Z_MENU);
	ask_draw(&ask, r, Z_ASK);
}
static void copy_sel(Tab *t) {
	long lo = t->sa < t->sb ? t->sa : t->sb, hi = t->sa < t->sb ? t->sb : t->sa;
	if (lo == hi) return;
	char *out = malloc((size_t)(hi - lo) * 5 + 1);
	size_t n = 0, solid = 0;
	if (!out) return;
	for (long i = lo; i < hi; i++) {
		int x = ((i % cols) + cols) % cols, hl = (i - x) / cols;
		VTermScreenCell c;
		if (cell_at(t, hl, x, &c) && c.chars[0] != (uint32_t)-1) {
			n += utf8_put(out + n, c.chars[0] ? c.chars[0] : ' ');
			if (c.chars[0] && c.chars[0] != ' ') solid = n;
		}
		if (x == cols - 1 && i + 1 < hi) { n = solid; out[n++] = '\n'; solid = n; } // sans les blancs de fin
	}
	clip_set(out, solid);
	free(out);
}
static void paste(Tab *t) {
	const char *s = clip_get();
	if (!*s) return;
	char *c = malloc(strlen(s) + 1);
	if (!c) return;
	size_t n = 0;
	for (; *s; s++) if (*s != 27) c[n++] = *s == '\n' ? '\r' : *s; // pas de sequence cachee dans le collage
	vterm_keyboard_start_paste(t->vt);
	flush(t);
	tsend(t, c, n);
	vterm_keyboard_end_paste(t->vt);
	flush(t);
	free(c);
	t->view = 0;
}
static int fd(void) { return ep; }
static void finished(Tab *t) { // le programme est parti : sa sortie reste a l'ecran
	static const char end[] = "\r\n\033[90m[Programme terminé. Entrée pour fermer l'onglet.]\033[0m";
	epoll_ctl(ep, EPOLL_CTL_DEL, t->pty, NULL);
	vterm_input_write(t->vt, end, sizeof end - 1);
	vterm_screen_flush_damage(t->scr);
	t->done = true; t->view = 0; t->cursor_on = false;
	if (waitpid(t->child, NULL, WNOHANG)) t->child = 0; // sinon tab_free s'en charge
	wm_damage_app(&app_terminal);
}
static void readable(void) {
	struct epoll_event ev[TABS];
	int n = epoll_wait(ep, ev, TABS, 0);
	for (int k = 0; k < n; k++)
		for (int i = 0; i < ntab; i++) {
			if (tab[i]->pty != ev[k].data.fd) continue;
			ssize_t before = 0;
			if (ev[k].events & EPOLLIN) { feed(tab[i]); flush(tab[i]); }
			char probe;
			if (ev[k].events & (EPOLLHUP | EPOLLERR)) { before = read(tab[i]->pty, &probe, 1); if (before > 0) vterm_input_write(tab[i]->vt, &probe, 1); else if (before == 0 || errno != EAGAIN) { if (tab[i]->keep) finished(tab[i]); else tab_close(i); } }
			break;
		}
}
static void ask_quit(int i) { // i : onglet, ou -1 pour la fenetre
	ask_open(&ask, i + 1, i < 0 ? "Fermer le Terminal ?" : "Fermer cet onglet ?", "Un programme y est encore en cours.", "Fermer", true);
}
static void shut(int i) { if (front(tab[i])) { act = i; ask_quit(i); } else tab_close(i); }
static void answered(Win *w, int code, int kind) {
	if (code != A_OK) return;
	if (kind) { if (kind - 1 < ntab) tab_close(kind - 1); }
	else wm_close(w);
}
static bool closing(Win *w) {
	(void)w;
	for (int i = 0; i < ntab; i++) if (front(tab[i])) { ask_quit(-1); return false; }
	return true;
}
static void zoom(Win *w, int size) { fs = iclamp(size, 9, 32); fit(w); }
static void command(Win *w, int c) {
	if (!ntab) return;
	Tab *t = tab[act];
	if (c == T_NEW) tab_new(NULL, NULL);
	if (c == T_COPY) copy_sel(t);
	if (c == T_PASTE) paste(t);
	if (c == T_ALL) { t->sa = -(long)t->back * cols; t->sb = (long)rows * cols; }
	if (c == T_FIND) { finding = true; missed = false; }
	if (c == T_CLEAR) { // l'ecran et l'historique, puis l'invite revient
		for (int i = 0; i < BACK; i++) { free(t->hist[i].c); t->hist[i].c = NULL; t->hist[i].n = 0; }
		t->back = t->head = t->view = 0; t->sa = t->sb = 0;
		if (!front(t) && !t->done) tsend(t, "\f", 1);
	}
	if (c == T_IN) zoom(w, fs + 1);
	if (c == T_OUT) zoom(w, fs - 1);
	if (c == T_RESET) zoom(w, 15);
	if (c == T_CLOSE) shut(act);
	if (c == T_SUGG) {
		sugg = !sugg;
		for (int i = 0; i < ntab; i++) tab[i]->typed[0] = tab[i]->ghost[0] = 0;
		suggest(t);
		job_run((const char *const[]){"beretos-options", "suggestions", sugg ? "oui" : "non", NULL}, sugg_saved, 0);
	}
}
static void drop_menu(Win *w, int x, int y) {
	bool sel = ntab && tab[act]->sa != tab[act]->sb;
	menu_open(&menu, x, y);
	menu_add(&menu, "Nouvel onglet\tCtrl+Maj+T", T_NEW, ntab < TABS);
	menu_add(&menu, NULL, 0, false);
	menu_add(&menu, "Copier\tCtrl+Maj+C", T_COPY, sel);
	menu_add(&menu, "Coller\tCtrl+Maj+V", T_PASTE, *clip_get());
	menu_add(&menu, "Tout sélectionner", T_ALL, ntab);
	menu_add(&menu, "Rechercher\tCtrl+Maj+F", T_FIND, ntab);
	menu_add(&menu, "Effacer le tampon", T_CLEAR, ntab);
	menu_add(&menu, NULL, 0, false);
	menu_add(&menu, sugg ? "Couper les suggestions" : "Activer les suggestions", T_SUGG, true);
	menu_add(&menu, NULL, 0, false);
	menu_add(&menu, "Zoom avant\tCtrl +", T_IN, fs < 32);
	menu_add(&menu, "Zoom arrière\tCtrl -", T_OUT, fs > 9);
	menu_add(&menu, "Zoom par défaut\tCtrl 0", T_RESET, true);
	menu_add(&menu, NULL, 0, false);
	menu_add(&menu, "Fermer l'onglet\tCtrl+Maj+W", T_CLOSE, ntab);
	wm_damage(w->r);
}
static bool key(Win *w, Key k) {
	bool ctrl = k.mods & M_CTRL, shift = k.mods & M_SHIFT;
	uint32_t s = lower_sym(k.sym);
	if (ask.on) { int kind = ask.kind; answered(w, ask_key(&ask, k), kind); if (w->open) wm_damage(w->r); return true; }
	if (!ntab) { if (s == XKB_KEY_Return) { start(w); wm_damage(w->r); } return s == XKB_KEY_Return; }
	Tab *t = tab[act];
	if (menu.on) { int c = menu_key(&menu, k); if (c > 0) command(w, c); if (w->open) wm_damage(w->r); return true; }
	if (ctrl && shift && s == XKB_KEY_f) { finding = !finding; missed = false; goto out; }
	if (finding) {
		if (s == XKB_KEY_Escape) { finding = false; t->sa = t->sb = 0; }
		else if (s == XKB_KEY_Return || s == XKB_KEY_KP_Enter) find(t, shift ? 1 : -1);
		else if (field_key(needle, sizeof needle, k)) { t->sa = t->sb = 0; find(t, -1); }
		goto out;
	}
	if (ctrl && (s == XKB_KEY_plus || s == XKB_KEY_equal || s == XKB_KEY_KP_Add)) { zoom(w, fs + 1); goto out; }
	if (ctrl && (s == XKB_KEY_minus || s == XKB_KEY_KP_Subtract)) { zoom(w, fs - 1); goto out; }
	if (ctrl && !shift && (k.code == 11 || k.code == 82)) { zoom(w, 15); goto out; }
	if (ctrl && (k.mods & M_ALT) && k.code >= 2 && k.code <= 9) { if (k.code - 2 < ntab) act = k.code - 2; goto out; }
	if (ctrl && !shift && s == XKB_KEY_c && t->sa != t->sb) { copy_sel(t); t->sa = t->sb = 0; goto out; } // sans choix : interrompre
	if (ctrl && !shift && s == XKB_KEY_v) { paste(t); goto out; }
	if (ctrl && shift && s == XKB_KEY_t) { tab_new(NULL, NULL); goto out; }
	if (ctrl && shift && s == XKB_KEY_w) { shut(act); if (w->open) wm_damage(w->r); return true; }
	if (ctrl && (s == XKB_KEY_Tab || s == XKB_KEY_ISO_Left_Tab || s == XKB_KEY_Page_Down || s == XKB_KEY_Page_Up)) {
		act = (act + (shift || s == XKB_KEY_Page_Up ? ntab - 1 : 1)) % ntab;
		goto out;
	}
	if (shift && (s == XKB_KEY_Page_Up || s == XKB_KEY_Page_Down)) {
		t->view = iclamp(t->view + (s == XKB_KEY_Page_Up ? rows - 1 : 1 - rows), 0, t->back);
		goto out;
	}
	static const struct { uint32_t sym; VTermKey k; } map[] = {{XKB_KEY_Return, VTERM_KEY_ENTER}, {XKB_KEY_KP_Enter, VTERM_KEY_ENTER},
		{XKB_KEY_Tab, VTERM_KEY_TAB}, {XKB_KEY_ISO_Left_Tab, VTERM_KEY_TAB}, {XKB_KEY_BackSpace, VTERM_KEY_BACKSPACE}, {XKB_KEY_Escape, VTERM_KEY_ESCAPE},
		{XKB_KEY_Up, VTERM_KEY_UP}, {XKB_KEY_Down, VTERM_KEY_DOWN}, {XKB_KEY_Left, VTERM_KEY_LEFT}, {XKB_KEY_Right, VTERM_KEY_RIGHT},
		{XKB_KEY_Insert, VTERM_KEY_INS}, {XKB_KEY_Delete, VTERM_KEY_DEL}, {XKB_KEY_Home, VTERM_KEY_HOME}, {XKB_KEY_End, VTERM_KEY_END},
		{XKB_KEY_Page_Up, VTERM_KEY_PAGEUP}, {XKB_KEY_Page_Down, VTERM_KEY_PAGEDOWN}};
	if ((ctrl && shift && s == XKB_KEY_c) || (ctrl && s == XKB_KEY_Insert)) { copy_sel(t); return true; }
	if ((ctrl && shift && s == XKB_KEY_v) || (shift && s == XKB_KEY_Insert)) { paste(t); goto out; }
	if (t->done) { // plus rien ne lit : Entree ou Echap ferme
		if (s == XKB_KEY_Return || s == XKB_KEY_KP_Enter || s == XKB_KEY_Escape) { tab_close(act); if (w->open) wm_damage(w->r); }
		return true;
	}
	if (t->ghost[0] && !ctrl && !(k.mods & M_ALT)) { // Tab ou fleche droite : on prend la suite ; Maj+Tab : le Tab habituel de bash
		if (!shift && (s == XKB_KEY_Tab || s == XKB_KEY_Right)) {
			char g[sizeof t->ghost];
			strcpy(g, t->ghost);
			t->ghost[0] = 0;
			tsend(t, g, strlen(g));
			goto out;
		}
		if (s == XKB_KEY_ISO_Left_Tab || (shift && s == XKB_KEY_Tab)) { tsend(t, "\t", 1); goto out; }
	}
	VTermModifier m = (shift ? VTERM_MOD_SHIFT : 0) | (ctrl ? VTERM_MOD_CTRL : 0) | (k.mods & M_ALT ? VTERM_MOD_ALT : 0);
	VTermKey vk = VTERM_KEY_NONE;
	for (size_t i = 0; i < sizeof map / sizeof *map; i++) if (map[i].sym == k.sym) vk = map[i].k;
	if (k.sym >= XKB_KEY_F1 && k.sym <= XKB_KEY_F12) vk = VTERM_KEY_FUNCTION(k.sym - XKB_KEY_F1 + 1);
	if (vk != VTERM_KEY_NONE) vterm_keyboard_key(t->vt, vk, m);
	else if (k.cp) {
		// Avec Ctrl, xkb a deja calcule le caractere de controle ; Maj est deja applique.
		uint32_t c = k.cp;
		if (c < 32) { char b = c; tsend(t, &b, 1); }
		else vterm_keyboard_unichar(t->vt, c, m & VTERM_MOD_ALT);
	} else return true;
	t->sa = t->sb = 0;
	if (t->view) { t->view = 0; wm_damage(w->r); }
	flush(t);
	return true;
out:
	wm_damage(w->r);
	return true;
}
void terminal_run(const char *cmd) { // dans l'onglet courant s'il est libre, sinon dans un nouveau
	bool was = wm_win(&app_terminal)->open;
	wm_launch(&app_terminal);
	bool fresh = !ntab || tab[act]->keep || front(tab[act]);
	if (fresh) tab_new(NULL, NULL);
	if (!ntab) return;
	char b[64];
	int n = snprintf(b, sizeof b, "\025%s\r", cmd); // Ctrl+U efface une saisie commencee
	if (fresh || !was) strcpy(tab[act]->later, b); // shell pas encore pret : sinon la commande s'affiche deux fois
	else tsend(tab[act], b, imin(n, sizeof b - 1));
	wm_damage_app(&app_terminal);
}
void terminal_lance(const char *const argv[]) { // sans interpreteur de commandes
	bool was = wm_win(&app_terminal)->open;
	wm_launch(&app_terminal);
	if (!was && ntab) tab_free(0); // l'onglet ouvert d'office est remplace
	tab_new(NULL, argv);
	wm_damage_app(&app_terminal);
}
void terminal_open_at(const char *dir) {
	bool was = wm_win(&app_terminal)->open;
	wm_launch(&app_terminal);
	if (!was && ntab) tab_free(0); // l'onglet ouvert d'office est remplace
	tab_new(dir, NULL);
	wm_damage_app(&app_terminal);
}
static void mouse(Win *w, int x, int y, int what) { // selection copiee au relachement ; clic droit : copier ou coller
	static double last;
	static long last_at;
	static int clicks;
	if (!ntab || ask.on || menu.on) return;
	Tab *t = tab[act];
	Rect s = screen_rect(wm_content(w));
	if (y < s.y && what != MS_UP && what != MS_MOVE) return;
	if (what == MS_DOWN && (held_mods() & M_CTRL)) { // Ctrl+clic : ouvrir le lien
		char plain[512], url[512];
		int cx = (x - s.x - PAD) / CW, hl = (y - s.y - PAD) / CH - t->view;
		line_text(t, hl, plain, sizeof plain);
		for (int at = 0, ln; (at = link_at(plain, at, &ln)) >= 0; at += ln)
			if (cx >= at && cx < at + ln) {
				snprintf(url, sizeof url, "%.*s", ln, plain + at);
				job_run((const char *const[]){"atelier", "firefox", url, NULL}, link_done, 0);
				toast(I_GLOBE, "Ouverture du lien", "Un instant.");
				return;
			}
	}
	if (what == MS_RIGHT) {
		if (t->sa != t->sb) { copy_sel(t); t->sa = t->sb = 0; } else paste(t);
		wm_damage(w->r);
		return;
	}
	if (what == MS_MOVE && (y < s.y || y > s.y + s.h)) t->view = iclamp(t->view + (y < s.y ? 1 : -1), 0, t->back);
	int c = iclamp((x - s.x - PAD + CW / 2) / CW, 0, cols), l = iclamp((y - s.y - PAD) / CH, 0, rows - 1);
	long at = (long)(l - t->view) * cols + c;
	if (what == MS_DOWN) {
		long cell = (long)(l - t->view) * cols + iclamp((x - s.x - PAD) / CW, 0, cols - 1);
		clicks = cell == last_at && now() - last < 0.4 ? clicks % 3 + 1 : 1;
		last = now(); last_at = cell;
		t->sa = t->sb = at;
		if (clicks == 2) { // mot
			int hl = l - t->view, a = iclamp((x - s.x - PAD) / CW, 0, cols - 1), z = a;
			VTermScreenCell v;
#define WORD(i) (cell_at(t, hl, i, &v) && v.chars[0] > ' ' && !(v.chars[0] < 128 && strchr("\"'()[]{}<>|;,", (int)v.chars[0])))
			while (a > 0 && WORD(a - 1)) a--;
			while (z < cols && WORD(z)) z++;
			t->sa = (long)hl * cols + a; t->sb = (long)hl * cols + z;
		} else if (clicks == 3) { t->sa = (long)(l - t->view) * cols; t->sb = t->sa + cols; }
	} else if (clicks == 1) t->sb = at;
	if (what == MS_UP) copy_sel(t);
	wm_damage(w->r);
}
static void wheel(Win *w, int d) {
	if (!ntab) return;
	if (held_mods() & M_CTRL) { zoom(w, fs + d); return; }
	tab[act]->view = iclamp(tab[act]->view + d * 3, 0, tab[act]->back);
}
static void action(Win *w, int id, int arg) {
	if (id == Z_ASK) { int kind = ask.kind; answered(w, ask_pick(&ask, arg), kind); return; }
	if (id == Z_MENU) { int c = menu_pick(&menu, arg); if (c) command(w, c); return; }
	if (id == Z_DROP) { Rect r = wm_content(w); drop_menu(w, r.x + imin(8 + ntab * imin(200, (r.w - 92) / imax(1, ntab)) + 30, r.w - 40), r.y + BARH - 2); }
	if (id == Z_FPREV && ntab) find(tab[act], -1);
	if (id == Z_FNEXT && ntab) find(tab[act], 1);
	if (id == Z_FCLOSE) finding = false;
	if (id == Z_TAB && arg < ntab) act = arg;
	if (id == Z_SHUT && arg < ntab) shut(arg);
	if (id == Z_NEW) tab_new(NULL, NULL);
}
static void tick(Win *w) { (void)w; reap(); for (int i = 0; i < ntab; i++) title(tab[i]); }
const App app_terminal = {.img = "terminal", .name = "Terminal", .words = "console invite bash commandes shell powershell cmd", .icon = I_TERM, .tile = 0xff33443c, .w = 900, .h = 560, .min_w = 420, .min_h = 240,
	.open = start, .draw = draw, .action = action, .key = key, .wheel = wheel, .mouse = mouse, .tick = tick, .closing = closing, .close = stop, .fd = fd, .readable = readable};
