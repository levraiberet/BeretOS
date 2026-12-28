// L'habillage du bureau : ce qui s'ouvre au-dessus des fenetres (un panneau a la fois), le menu contextuel, les
// icones du bureau, l'ancrage, le presse-papiers, Executer et le fond. Les habitudes sont celles de Windows 11 ;
// tout est gris, sauf les icones. La barre est dans barre.c, Demarrer dans demarrer.c, les reglages dans panneaux.c.
#include "shell_int.h"
#include "gel.h"
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <time.h>

int pop, sel;
static double pop_at;
static int pop_shift; // decalage vertical pendant l'ouverture
#define ANIM 0.15
static uint32_t *fade_px; // le panneau qui se ferme, tel qu'il etait a l'ecran
static Rect fade_r;
static double fade_at;
#define FADE 0.09
Menu ctx;
Win *ctx_win;
const App *ctx_app;
char ctx_paths[8][1024];

// Une surface posee sur le bureau : ombre douce, verre, contour tres fin.
void panel(Rect r, int rad, int spread) {
	shadow(r, rad, spread, T.shadow);
	glass(r, rad, C_ALL);
	stroke_round(r, rad, T.edge);
}
void shell_bar_damage(void) { wm_damage(rect(0, H - BAR - 1, W, BAR + 1)); }
void chosen(Rect r, int rad, bool selected, bool hover) {
	if (selected) { fill_round(r, rad, C_ALL, T.soft); stroke_round(r, rad, T.edge); }
	else if (hover) fill_round(r, rad, C_ALL, T.hover);
}
void app_pic(const App *a, int cx, int cy, int size) { // certaines icones du Magasin n'ont pas les petites tailles
	if (picture(a->img, cx, cy, size)) return;
	if (size == 16 && picture(a->img, cx, cy, 20)) return;
	if (size == 24 && (picture(a->img, cx, cy, 28) || picture(a->img, cx, cy, 20))) return;
	app_tile(a, cx, cy, size);
}
void close_mark(Rect x, bool hover) {
	if (hover) fill_round(x, 4, C_ALL, 0xffc42b1c);
	Color c = hover ? 0xffffffff : T.text;
	float cx = x.x + x.w / 2, cy = x.y + x.h / 2;
	line(cx - 4.5f, cy - 4.5f, cx + 4.5f, cy + 4.5f, 1.1f, c); line(cx + 4.5f, cy - 4.5f, cx - 4.5f, cy + 4.5f, 1.1f, c);
}

// --- epingles --------------------------------------------------------------------------------------------------
static char pin_name[2][MAXPIN][48];
static int npin[2] = {-1, -1};
static const char *pin_file(void) { return getenv("BUREAU_EPINGLES") ?: "/data/beretos/epingles"; }
static void pins_load(void) {
	if (npin[0] >= 0) return;
	npin[0] = npin[1] = 0;
	static char b[2 * MAXPIN * 52];
	if (read_file(pin_file(), b, sizeof b) > 0) {
		for (char *l = strtok(b, "\n"); l; l = strtok(NULL, "\n")) {
			int k = l[0] == 'B';
			if ((l[0] == 'B' || l[0] == 'D') && l[1] == ' ' && npin[k] < MAXPIN) snprintf(pin_name[k][npin[k]++], 48, "%s", l + 2);
		}
		return;
	}
	for (int i = 0; i < NAPPS; i++) snprintf(pin_name[PIN_START][npin[PIN_START]++], 48, "%s", apps[i]->name);
	for (int i = 0; i < NPIN; i++) snprintf(pin_name[PIN_BAR][npin[PIN_BAR]++], 48, "%s", apps[i]->name);
}
static void pins_save(void) {
	FILE *f = fopen(pin_file(), "we");
	if (!f) return;
	for (int k = 0; k < 2; k++) for (int i = 0; i < npin[k]; i++) fprintf(f, "%c %s\n", k ? 'B' : 'D', pin_name[k][i]);
	fclose(f);
}
static int pin_at(int k, const App *a) {
	pins_load();
	for (int i = 0; i < npin[k]; i++) if (!strncmp(pin_name[k][i], a->name, 47)) return i;
	return -1;
}
bool pinned(int k, const App *a) { return pin_at(k, a) >= 0; }
static void pin_remove(int k, int i) { memmove(pin_name[k] + i, pin_name[k] + i + 1, (--npin[k] - i) * sizeof *pin_name[k]); }
void pin_toggle(int k, const App *a) {
	int i = pin_at(k, a);
	if (i >= 0) pin_remove(k, i);
	else if (npin[k] < MAXPIN) snprintf(pin_name[k][npin[k]++], 48, "%s", a->name);
	pins_save();
	wm_damage_all();
}
void pin_first(int k, const App *a) {
	int i = pin_at(k, a);
	if (i <= 0) return;
	char n[48];
	memcpy(n, pin_name[k][i], 48);
	memmove(pin_name[k] + 1, pin_name[k], i * sizeof *pin_name[k]);
	memcpy(pin_name[k][0], n, 48);
	pins_save();
	wm_damage_all();
}
int pin_apps(int k, const App **out) { // une application desinstallee reste notee, sans se montrer
	pins_load();
	int n = 0, all = app_count();
	for (int i = 0; i < npin[k]; i++)
		for (int j = 0; j < all; j++) if (!strncmp(pin_name[k][i], app_at(j)->name, 47)) { out[n++] = app_at(j); break; }
	return n;
}

// (declarations avant usage)
extern void suivi_select(int);

// --- dispositions d'ancrage : au survol d'Agrandir, ou Super+Z ----------------------------
static const struct { uint8_t n; uint8_t c[4][4]; } snaps[6] = { // en douziemes : x, y, l, h
	{2, {{0, 0, 6, 12}, {6, 0, 6, 12}}}, {2, {{0, 0, 8, 12}, {8, 0, 4, 12}}}, {3, {{0, 0, 4, 12}, {4, 0, 4, 12}, {8, 0, 4, 12}}},
	{3, {{0, 0, 6, 12}, {6, 0, 6, 6}, {6, 6, 6, 6}}}, {4, {{0, 0, 6, 6}, {6, 0, 6, 6}, {0, 6, 6, 6}, {6, 6, 6, 6}}}, {3, {{0, 0, 3, 12}, {3, 0, 6, 12}, {9, 0, 3, 12}}}};
static Win *snap_w;
static Rect snap_r; // le bouton survole ; vide au clavier
static double snap_at;
static Rect snap_cell(Rect a, int l, int c, int gap) {
	const uint8_t *s = snaps[l].c[c];
	int x = a.x + a.w * s[0] / 12, y = a.y + a.h * s[1] / 12, x2 = a.x + a.w * (s[0] + s[2]) / 12, y2 = a.y + a.h * (s[1] + s[3]) / 12;
	return rect(x + (s[0] ? gap : 0), y + (s[1] ? gap : 0), x2 - x - (s[0] ? gap : 0), y2 - y - (s[1] ? gap : 0));
}

// --- historique du presse-papiers (Super+V) : en memoire seulement, rien sur le disque -------
#define CLIPS 12
static struct { char *s; size_t n; } clips[CLIPS];
static int nclips;
static double paste_at;
void shell_clip_note(const char *s, size_t n) {
	if (!n || n > 256 << 10) return;
	int k = 0;
	while (k < nclips && (clips[k].n != n || memcmp(clips[k].s, s, n))) k++;
	char *c;
	if (k < nclips) c = clips[k].s; // deja la : revient en tete
	else {
		if (!(c = malloc(n + 1))) return;
		memcpy(c, s, n); c[n] = 0;
		if (nclips == CLIPS) free(clips[--nclips].s);
		k = nclips++;
	}
	memmove(clips + 1, clips, k * sizeof *clips);
	clips[0].s = c; clips[0].n = n;
}
static int clips_shown(void) { return imin(nclips, iclamp((H - BAR - 90) / 48, 1, 8)); }
// --- fond d'ecran ------------------------------------------------------------
// Peint une fois par taille et par theme ; ensuite ce n'est plus qu'une recopie. Le verre en derive.
static uint8_t *wall; // demi-resolution, 3 octets par point
static uint32_t *mica;
void shell_prepare(void) {
	static int w, h, light;
	if (wall && w == W && h == H && light == theme_light) return;
	int mw = W / MICA + 1, mh = H / MICA + 1;
	free(wall); free(mica);
	int sw = W / 2 + 2;
	wall = theme_paint(W, H);
	mica = malloc((size_t)mw * mh * 4);
	uint32_t *tmp = malloc((size_t)mw * mh * 4);
	w = W; h = H; light = theme_light;
	if (!wall || !mica || !tmp) { free(wall); free(mica); free(tmp); wall = NULL; mica = NULL; gfx_mica(NULL, 0, 0); return; }
	for (int y = 0; y < mh; y++) for (int x = 0; x < mw; x++) { // moyenne de chaque carre
		unsigned r = 0, g = 0, b = 0, n = 0;
		for (int j = imin(y * MICA, H - 1); j < imin((y + 1) * MICA, H); j += 2)
			for (int i = imin(x * MICA, W - 1); i < imin((x + 1) * MICA, W); i += 2) {
				const uint8_t *c = &wall[((size_t)(j / 2) * sw + i / 2) * 3];
				r += c[2]; g += c[1]; b += c[0]; n++;
			}
		if (!n) n = 1;
		mica[y * mw + x] = (r / n) << 16 | (g / n) << 8 | b / n;
	}
	for (int pass = 0; pass < 4; pass++) { // flou : horizontal puis vertical, deux fois
		bool v = pass & 1;
		for (int y = 0; y < mh; y++) for (int x = 0; x < mw; x++) {
			unsigned r = 0, g = 0, b = 0;
			for (int d = -4; d <= 4; d++) {
				uint32_t c = mica[v ? iclamp(y + d, 0, mh - 1) * mw + x : y * mw + iclamp(x + d, 0, mw - 1)];
				r += c >> 16 & 255; g += c >> 8 & 255; b += c & 255;
			}
			tmp[y * mw + x] = (r / 9) << 16 | (g / 9) << 8 | b / 9;
		}
		memcpy(mica, tmp, (size_t)mw * mh * 4);
	}
	unsigned k = theme_light ? 214 : 222; // part de la couleur du theme, sur 256 : le texte reste lisible
	for (int i = 0; i < mw * mh; i++) {
		uint32_t c = mica[i], t = T.bar;
		mica[i] = ((((c & 0xff00ff) * (256 - k) + (t & 0xff00ff) * k) >> 8) & 0xff00ff) | ((((c & 0xff00) * (256 - k) + (t & 0xff00) * k) >> 8) & 0xff00);
	}
	free(tmp);
	gfx_mica(mica, mw, mh);
}
// --- position des panneaux, ouverture et fermeture ----------------------------------------------------------
Rect pop_rect(void) {
	Rect r;
	switch (pop) {
	case POP_MENU: r = start_rect(); break;
	case POP_QUICK: r = quick_rect(); break;
	case POP_CAL: r = cal_rect(); break;
	case POP_CLIP: { int w = 360, h = 56 + (nclips ? clips_shown() * 48 + 8 : 72); r = rect((W - w) / 2, H - BAR - 12 - h, w, h); break; }
	case POP_TASKVIEW: return rect(0, 0, W, H - BAR);
	case POP_POWER: return rect(0, 0, W, H);
	case POP_SNAP: {
		int w = 360, h = 172;
		int x = snap_w ? empty(snap_r) ? snap_w->r.x + (snap_w->r.w - w) / 2 : snap_r.x + snap_r.w / 2 - w / 2 : 0;
		int y = snap_w ? empty(snap_r) ? snap_w->r.y + 44 : snap_r.y + snap_r.h + 6 : 0;
		return rect(iclamp(x, 8, W - w - 8), iclamp(y, 8, H - BAR - h - 8) + pop_shift / 2, w, h);
	}
	default: return rect(0, 0, 0, 0);
	}
	r.y += pop_shift;
	return r;
}
void pop_damage(void) { if (pop) wm_damage(inset(pop_rect(), -SHADOW - 8)); }
static Rect fade_area(void) { return rect(fade_r.x, fade_r.y, fade_r.w, fade_r.h + 10); }
static void fade_end(void) {
	if (!fade_px) return;
	wm_damage(fade_area());
	free(fade_px);
	fade_px = NULL;
}
static void fade_start(void) { // recopie ce que montre l'ecran a la place du panneau
	fade_end();
	if (pop == POP_TASKVIEW || pop == POP_POWER) return;
	Rect r = intersect(pop_rect(), rect(0, 0, W, H));
	if (empty(r) || !screen_px || !(fade_px = malloc((size_t)r.w * r.h * 4))) return;
	for (int y = 0; y < r.h; y++) memcpy(fade_px + (size_t)y * r.w, screen_px + (size_t)(r.y + y) * W + r.x, (size_t)r.w * 4);
	fade_r = r; fade_at = now();
}
void shell_open(int which) {
	shell_preview_drop();
	bar_unfocus();
	shell_menu_close();
	pop_damage();
	if (which == pop) { if (which != POP_NONE) return; }
	else if (pop && !pop_shift) fade_start();
	if (pop == POP_TASKVIEW) view_close();
	pop = which;
	sel = 0;
	if (which == POP_MENU) start_reset(false);
	if (which == POP_QUICK) quick_reset();
	if (which == POP_CAL) cal_reset();
	if (which == POP_TASKVIEW) view_open();
	pop_at = now(); pop_shift = which && which != POP_TASKVIEW && which != POP_POWER ? 14 : 0;
	pop_damage();
	shell_bar_damage();
}
void shell_start(bool search) {
	if (pop == POP_MENU && start_searching() == search) { shell_open(POP_NONE); return; }
	shell_open(POP_MENU);
	start_reset(search);
	wm_damage_all();
}
void shell_taskview(void) { shell_open(pop == POP_TASKVIEW ? POP_NONE : POP_TASKVIEW); }
static float ease(double at) { float k = 1 - fmin(1, (now() - at) / ANIM); return k * k * k * k; }
void shell_snap_hover(Win *w, Rect b) {
	if (pop == POP_SNAP) return;
	if (w && !pop && !ctx.on) { if (snap_w != w || !same(snap_r, b)) { snap_w = w; snap_r = b; snap_at = now(); } }
	else snap_w = NULL;
}
void shell_snap_open(Win *w) { shell_open(POP_NONE); snap_w = w; snap_r = rect(0, 0, 0, 0); shell_open(POP_SNAP); }
void shell_motion(void) { // le panneau suit la souris : il part quand elle s'eloigne
	if (pop != POP_SNAP || empty(snap_r)) return;
	if (!inside(inset(pop_rect(), -12), mouse_x, mouse_y) && !inside(inset(snap_r, -6), mouse_x, mouse_y)) { shell_open(POP_NONE); snap_w = NULL; }
}
void shell_hover(int id, int arg) {
	surface_hover(id == Z_DESK ? arg : -1);
	toasts_hover(id, arg);
	bar_hover(id, arg);
}
void shell_forget(const Win *w) {
	if (snap_w == w) { if (pop == POP_SNAP) shell_open(POP_NONE); snap_w = NULL; }
	if (ctx_win == w) { shell_menu_close(); ctx_win = NULL; }
	bar_forget(w);
}
bool shell_animating(void) {
	bool busy = wm_animate();
	if (fade_px) {
		if (now() - fade_at >= FADE) fade_end(); else wm_damage(fade_area());
		busy = true;
	}
	if (snap_w && !pop) {
		if (now() - snap_at >= 0.45) shell_open(POP_SNAP);
		busy = true;
	}
	if (paste_at) { // le temps que l'application apprenne le nouveau contenu
		if (now() >= paste_at) { paste_at = 0; plat_key_code(29, true); plat_key_code(47, true); plat_key_code(47, false); plat_key_code(29, false); }
		busy = true;
	}
	busy |= bar_animate();
	if (pop_shift) {
		pop_damage();
		pop_shift = 14 * ease(pop_at);
		pop_damage();
		busy = true;
	}
	busy |= toasts_animate();
	return busy;
}
bool shell_hit(int x, int y) {
	if (ctx.on || (y >= H - BAR && !wm_full()) || (pop && inside(pop_rect(), x, y))) return true;
	return bar_hit(x, y) || toasts_hit(x, y);
}
void shell_wall(void) {
	if (wall) gfx_wall(wall, W, H); else fill(rect(0, 0, W, H), T.panel);
	surface_draw();
}
void wall_mini(Rect r) { // le fond en petit, pour les bureaux virtuels
	uint32_t *p;
	if (!wall || empty(r) || !(p = malloc((size_t)r.w * r.h * 4))) { fill_round(r, 4, C_ALL, T.panel); return; }
	for (int y = 0; y < r.h; y++) for (int x = 0; x < r.w; x++) {
		const uint8_t *c = &wall[((size_t)(y * H / r.h / 2) * (W / 2 + 2) + x * W / r.w / 2) * 3];
		p[y * r.w + x] = c[0] | c[1] << 8 | (uint32_t)c[2] << 16;
	}
	blit_fade(p, r.w, r.h, r.x, r.y, 4, 256);
	free(p);
	stroke_round(r, 4, T.edge);
}

// --- menu contextuel : un seul, pose par-dessus tout --------------------------------------------------------
void ctx_begin(int x, int y) { shell_preview_drop(); menu_open(&ctx, x, y); ctx_win = NULL; ctx_app = NULL; }
void ctx_show(void) { if (!ctx.n) ctx.on = false; wm_damage_all(); }
bool shell_menu_open(void) { return ctx.on; }
void shell_menu_close(void) {
	if (!ctx.on) return;
	ctx.on = false;
	wm_zones_drop(Z_ITEM); // le voile qui retenait les clics part tout de suite
	wm_damage_all();
}
static void entry(const char *label, int cmd, bool en, int icon) { // une entree avec son icone (-1 : celle du libelle)
	menu_add(&ctx, label, cmd, en);
	if (icon >= 0) menu_icon(&ctx, icon);
}
static void win_items(Win *w) {
	if (!w->fixed) {
		entry("Restaurer", M_MAX, w->max, I_RESTORE);
		entry("Réduire", M_MIN, true, I_MIN);
		entry("Agrandir", M_MAX, !w->max, I_MAX);
		menu_add(&ctx, NULL, 0, false);
	}
	entry("Fermer", M_CLOSE, true, I_CLOSE);
	menu_keys(&ctx, "Alt+F4");
}
void shell_context_win(Win *w, int x, int y) { // barre de titre
	ctx_begin(x, y);
	ctx_win = w; ctx_app = w->app;
	win_items(w);
	ctx_show();
}
void shell_winx(void) {
	shell_open(POP_NONE);
	ctx_begin(imax(8, bar_start_x() - 8), H - BAR - 6);
	static const struct { const char *l; int c; } l[] = {{"Applications installées", M_APPS}, {"Système", M_SETTINGS}, {"Observateur d'événements", M_JOURNAL},
		{"Connexions réseau", M_NET}, {"Gestionnaire des tâches", M_MONITOR}, {NULL, 0}, {"Terminal", M_TERM}, {"Explorateur de fichiers", M_FILES},
		{"Rechercher", M_SEARCH}, {"Exécuter", M_RUN}, {NULL, 0}};
	for (size_t i = 0; i < sizeof l / sizeof *l; i++) menu_add(&ctx, l[i].l, l[i].c, true);
	menu_sub(&ctx, "Arrêter ou mettre en veille", true);
	entry("Veille de l'écran", M_NAP, true, I_MOON);
	entry("Arrêter", M_OFF, true, I_POWER);
	entry("Redémarrer", M_REBOOT, true, I_RESTART);
	menu_end(&ctx);
	menu_add(&ctx, "Bureau", M_DESKTOP, true);
	ctx_show();
}
void shell_context(int id, int arg, int x, int y) { // clic droit sur le bureau, la barre ou un panneau
	if (pop == POP_POWER) return;
	if (pop == POP_MENU && (id == Z_APP || id == Z_FOUND || id == Z_RECENT)) { start_context(id, arg, x, y); return; }
	if (pop == POP_TASKVIEW && id == Z_TV) { view_context(arg, x, y); return; }
	if (id == Z_START) { shell_winx(); return; }
	if (id == Z_TASK || (y >= H - BAR)) { if (pop) shell_open(POP_NONE); bar_context(id, arg, x); return; }
	if (!pop && (id == Z_DESK || id == 0)) surface_context(id == Z_DESK ? arg : -1, x, y);
}
static void run_item(int cmd) {
	Win *w = ctx_win && ctx_win->open ? ctx_win : NULL;
	const App *a = ctx_app;
	if (!cmd) return; // sous-menu ou marge : le menu reste
	wm_zones_drop(Z_ITEM);
	wm_damage_all();
	if (cmd >= M_PATH0) { char p[1024]; snprintf(p, sizeof p, "%s", ctx_paths[cmd - M_PATH0]); shell_open(POP_NONE); fichiers_open(p); return; }
	if (cmd >= M_DESK0) { if (w) wm_desk_send(w, cmd - M_DESK0); view_refresh(); return; }
	switch (cmd) {
	case M_PIN_START: if (a) pin_toggle(PIN_START, a); return;
	case M_PIN_BAR: if (a) pin_toggle(PIN_BAR, a); return;
	case M_PIN_TOP: if (a) pin_first(PIN_START, a); return;
	case M_NEWDESK: if (w && wm_ndesk < NDESK) { int at = wm_desk; wm_desk_new(); wm_desk_go(at); wm_desk_send(w, wm_ndesk - 1); view_refresh(); } return;
	case M_CLOSE: if (w) wm_request_close(w); return;
	case M_SNAP_L: case M_SNAP_R:
		if (w) { shell_open(POP_NONE); wm_show(w); wm_place(w, rect(cmd == M_SNAP_L ? 0 : W / 2, 0, cmd == M_SNAP_L ? W / 2 : W - W / 2, H - BAR)); }
		return;
	case M_LOCATE: {
		char p[1024];
		snprintf(p, sizeof p, "%s", ctx_paths[0]);
		char *s = strrchr(p, '/');
		if (s && s != p) *s = 0;
		shell_open(POP_NONE); fichiers_dir(p);
		return;
	}
	case M_CLOSEALL:
		for (int i = nopen - 1; i >= 0; i--) if (i < nopen && order[i]->desk == wm_desk && a && wm_matches(a, order[i])) wm_request_close(order[i]);
		return;
	}
	shell_open(POP_NONE);
	if (surface_command(cmd)) return;
	switch (cmd) {
	case M_OPEN: if (a) wm_launch(a); break;
	case M_MIN: if (w) wm_minimize(w); break;
	case M_MAX: if (w) { wm_show(w); wm_toggle_max(w); } break;
	case M_TERM: wm_launch(&app_terminal); break;
	case M_FILES: wm_launch(&app_fichiers); break;
	case M_SETTINGS: params_page(PG_SYSTEME); break;
	case M_DISPLAY: params_page(PG_ECRAN); break;
	case M_PERSO: params_page(PG_PERSO); break;
	case M_APPS: params_page(PG_INSTALLEES); break;
	case M_MONITOR: wm_launch(&app_suivi); break;
	case M_STORE: wm_launch(&app_magasin); break;
	case M_JOURNAL: wm_launch(&app_journal); break;
	case M_NET: params_page(PG_RESEAU); break;
	case M_SEARCH: shell_start(true); break;
	case M_RUN: shell_run(); break;
	case M_NAP: want_nap = true; break;
	case M_OFF: power_ask(2); break;
	case M_REBOOT: power_ask(1); break;
	case M_SHOT: fade_end(); capture_start(); break;
	case M_DESKTOP: wm_show_desktop(); break;
	}
}

// --- arret et redemarrage ----------------------------------------------------------------------------------
static void power_do(int what) {
	const char *const re[] = {"reboot", NULL}, *const off[] = {"poweroff", NULL};
	job_run(what == 1 ? re : off, NULL, 0);
}
// Comme Windows : aucune question, sauf si une application refuse de se fermer (travail non enregistre).
static Win *blockers[6];
static int nblock, block_what, block_hi; // block_hi : 0 Annuler, 1 quand meme
void power_ask(int what) {
	shell_open(POP_NONE);
	nblock = 0;
	for (int i = nopen - 1; i >= 0; i--) {
		Win *w = order[i];
		if (w->app->closing && !w->app->closing(w) && nblock < 6) blockers[nblock++] = w;
	}
	if (!nblock) { power_do(what); return; }
	block_what = what; block_hi = 0;
	shell_open(POP_POWER);
}
static void draw_blocked(void) {
	int n = 0;
	for (int i = 0; i < nblock; i++) n += blockers[i]->open;
	fill(rect(0, 0, W, H), 0xfa101010);
	ui_zone(rect(0, 0, W, H), Z_NONE, 0);
	int w = imin(560, W - 48), x = (W - w) / 2, y = imax(24, (H - (170 + n * 56)) / 2);
	const char *title = n > 1 ? "Ces applications empêchent " : "Cette application empêche ";
	char t[96];
	snprintf(t, sizeof t, "%s%s", title, block_what == 1 ? "le redémarrage" : "l'arrêt");
	text(rect(x, y, w, 36), CENTER, F_BOLD, 22, 0xffffffff, t);
	text(rect(x, y + 40, w, 22), CENTER, F_REG, 14, 0xffc8c8c8, "Annulez pour enregistrer votre travail.");
	y += 80;
	for (int i = 0; i < nblock; i++) {
		Win *b = blockers[i];
		if (!b->open) continue;
		app_pic(b->app, x + 28, y + 24, 32);
		text(rect(x + 60, y + 4, w - 68, 22), LEFT, F_BOLD, 14, 0xffffffff, b->app->name);
		text(rect(x + 60, y + 26, w - 68, 20), LEFT, F_REG, 12, 0xffc8c8c8, b->app == &app_terminal ? "Un programme est en cours." : "Des modifications ne sont pas enregistrées.");
		y += 56;
	}
	y += 24;
	for (int i = 0; i < 2; i++) { // 0 : Annuler, a droite
		Rect r = rect(W / 2 + (i ? -208 : 8), y, 200, 36);
		bool h = ui_zone(r, i ? Z_PWFORCE : Z_PWCANCEL, 0);
		fill_round(r, 4, C_ALL, h ? 0xff4a4a4a : 0xff383838);
		if (block_hi == i) stroke_round(inset(r, -3), 6, 0xffffffff);
		text(r, CENTER, F_REG, 14, 0xffffffff, !i ? "Annuler" : block_what == 1 ? "Redémarrer quand même" : "Arrêter quand même");
	}
}
static void blocked_cancel(void) {
	shell_open(POP_NONE);
	for (int i = 0; i < nblock; i++) if (blockers[i]->open) { wm_show(blockers[i]); break; } // sa question y attend
}
static void blocked_key(Key k) {
	if (k.sym == XKB_KEY_Tab || k.sym == XKB_KEY_ISO_Left_Tab || k.sym == XKB_KEY_Left || k.sym == XKB_KEY_Right) { block_hi ^= 1; pop_damage(); }
	else if (k.sym == XKB_KEY_Return || k.sym == XKB_KEY_space) { if (block_hi) { shell_open(POP_NONE); power_do(block_what); } else blocked_cancel(); }
	else if (k.sym == XKB_KEY_Escape) blocked_cancel();
}

// --- Executer (Win+R) : une petite fenetre en bas a gauche -------------------------------------------------
enum { Z_RUN_OK = 1, Z_RUN_CANCEL, Z_RUN_BROWSE, Z_RUN_FIELD };
#define RUN_W 416
#define RUN_H 204
static char run_cmd[200], run_err[80];
static Win *run_w;
static void run_go(Win *w) {
	static const struct { const char *name; const App *app; } alias[] = {{"cmd", &app_terminal}, {"powershell", &app_terminal}, {"wt", &app_terminal},
		{"explorer", &app_fichiers}, {"notepad", &app_editeur}, {"calc", &app_calculatrice}, {"taskmgr", &app_suivi}, {"control", &app_systeme},
		{"ms-settings:", &app_systeme}, {"eventvwr", &app_journal}, {"msedge", &app_firefox}, {"firefox", &app_firefox}};
	char c[200];
	snprintf(c, sizeof c, "%s", run_cmd);
	size_t n = strlen(c);
	while (n && c[n - 1] == ' ') c[--n] = 0;
	if (!n) return;
	const App *a = NULL;
	for (size_t i = 0; i < sizeof alias / sizeof *alias && !a; i++) if (!strcasecmp(c, alias[i].name)) a = alias[i].app;
	for (int i = 0, all = app_count(); i < all && !a; i++) if (!strcasecmp(c, app_at(i)->name)) a = app_at(i);
	struct stat st;
	bool path = c[0] == '/' && !stat(c, &st), url = !strncasecmp(c, "http://", 7) || !strncasecmp(c, "https://", 8) || !strncasecmp(c, "www.", 4);
	if (!a && c[0] == '/' && !path) {
		snprintf(run_err, sizeof run_err, "Introuvable. Vérifiez le nom et réessayez.");
		wm_damage(w->r);
		return;
	}
	wm_close(w);
	if (a) wm_launch(a);
	else if (path) fichiers_open(c);
	else if (url) { const char *const v[] = {"atelier", "firefox", c, NULL}; job_run(v, NULL, 0); toast(I_GLOBE, "Ouverture dans Firefox", c); }
	else terminal_run(c);
}
static void run_draw(Win *w, Rect r) {
	app_pic(&app_terminal, r.x + 36, r.y + 34, 32);
	text(rect(r.x + 68, r.y + 14, r.w - 84, 20), LEFT, F_REG, 12, T.text, "Entrez le nom d'un programme, d'un dossier, d'un");
	text(rect(r.x + 68, r.y + 34, r.w - 84, 20), LEFT, F_REG, 12, T.text, "document ou d'une adresse Internet à ouvrir.");
	text(rect(r.x + 16, r.y + 72, 56, 32), LEFT, F_REG, 12, T.text, "Ouvrir :");
	ui_field(rect(r.x + 76, r.y + 72, r.w - 92, 32), "", run_cmd, w->focus < 0, Z_RUN_FIELD, 0);
	text(rect(r.x + 76, r.y + 106, r.w - 92, 18), LEFT, F_REG, 12, T.warn, run_err);
	int by = r.y + r.h - 56, x = r.x + r.w - 16;
	fill_round(rect(r.x, by, r.w, 56), 7, C_BL | C_BR, T.panel);
	fill(rect(r.x, by, r.w, 1), T.line);
	static const char *const b[] = {"Parcourir", "Annuler", "OK"};
	static const int z[] = {Z_RUN_BROWSE, Z_RUN_CANCEL, Z_RUN_OK};
	for (int i = 0; i < 3; i++) {
		x -= imax(88, ui_button_w(b[i]));
		ui_button(x, by + 12, b[i], i == 2 ? B_PRIMARY : B_NORMAL, i < 2 || run_cmd[0], z[i], 0);
		x -= 8;
	}
}
static void run_action(Win *w, int id, int arg) {
	(void)arg;
	if (id == Z_RUN_OK) run_go(w);
	else if (id == Z_RUN_CANCEL) wm_close(w);
	else if (id == Z_RUN_BROWSE) { wm_close(w); wm_launch(&app_fichiers); }
}
static bool run_key(Win *w, Key k) {
	if (k.sym == XKB_KEY_Escape) { wm_close(w); return true; }
	if (k.sym == XKB_KEY_Tab || k.sym == XKB_KEY_ISO_Left_Tab || w->focus >= 0) return false;
	if (k.sym == XKB_KEY_Return || k.sym == XKB_KEY_KP_Enter) run_go(w);
	else if (field_key(run_cmd, sizeof run_cmd - 5, k)) run_err[0] = 0, wm_damage(w->r);
	else return false;
	return true;
}
static void run_closed(Win *w) { (void)w; run_w = NULL; }
static const App app_run = {.name = "Exécuter", .icon = I_APP, .tile = 0xff6a6a6a, .draw = run_draw, .action = run_action, .key = run_key, .close = run_closed};
void shell_run(void) {
	shell_open(POP_NONE);
	if (run_w) { wm_show(run_w); return; }
	run_err[0] = 0;
	run_w = wm_free_open(&app_run, "Exécuter", "terminal", RUN_W, RUN_H);
	if (run_w) { run_w->r.x = 12; run_w->r.y = H - BAR - RUN_H - 12; wm_damage_all(); }
}

static void draw_snap(Rect m) {
	for (int l = 0; l < 6; l++) {
		Rect b = rect(m.x + 12 + l % 3 * 116, m.y + 12 + l / 3 * 80, 104, 68);
		for (int c = 0; c < snaps[l].n; c++) {
			Rect r = snap_cell(b, l, c, 4);
			bool h = ui_zone(r, Z_SNAP, l * 4 + c);
			fill_round(r, 4, C_ALL, h ? T.accent : T.raised);
			stroke_round(r, 4, h ? T.accent : T.dim);
		}
	}
}
static void draw_clips(Rect m) {
	text(rect(m.x + 20, m.y + 10, 200, 32), LEFT, F_BOLD, 14, T.text, "Presse-papiers");
	if (nclips) ui_button(m.x + m.w - 16 - ui_button_w("Effacer tout"), m.y + 10, "Effacer tout", B_NORMAL, true, Z_CLIP, -1);
	else text(rect(m.x + 20, m.y + 52, m.w - 40, 48), LEFT, F_REG, 13, T.dim, "Copiez du texte : il apparaîtra ici.");
	sel = iclamp(sel, 0, imax(0, nclips - 1));
	for (int i = 0; i < clips_shown(); i++) {
		Rect r = rect(m.x + 12, m.y + 52 + i * 48, m.w - 24, 44);
		bool h = ui_zone(r, Z_CLIP, i);
		fill_round(r, 6, C_ALL, h || i == sel ? T.hover : T.raised);
		stroke_round(r, 6, T.edge);
		char b[160];
		size_t k = 0, o = 0;
		while (k < clips[i].n && strchr(" \t\r\n", clips[i].s[k])) k++;
		for (; k < clips[i].n && o < sizeof b - 5; k++) b[o++] = (unsigned char)clips[i].s[k] < 32 ? ' ' : clips[i].s[k];
		while (o && (b[o - 1] & 0xc0) == 0x80 && o > sizeof b - 9) o--; // pas de lettre coupee
		b[o] = 0;
		text(inset(r, 10), LEFT, F_REG, 13, T.text, o ? b : "(espaces)");
	}
}
static void clips_key(Key k) {
	if (k.sym == XKB_KEY_Return || k.sym == XKB_KEY_KP_Enter) { shell_action(Z_CLIP, sel < nclips ? sel : nclips); return; }
	if (k.sym == XKB_KEY_Down) sel++; else if (k.sym == XKB_KEY_Up) sel = imax(0, sel - 1);
	pop_damage();
}
void shell_draw(void) {
	bool full = wm_full();
	if (!pop && !full) surface_zones();
	if (pop == POP_TASKVIEW) view_draw();
	if (!full || pop) bar_draw();
	if (fade_px) {
		float k = fminf(1, (now() - fade_at) / FADE);
		blit_fade(fade_px, fade_r.w, fade_r.h, fade_r.x, fade_r.y + (int)(10 * k * k), 8, 256 * (1 - k));
	}
	if (pop == POP_POWER) draw_blocked();
	else if (pop && pop != POP_TASKVIEW) {
		Rect m = pop_rect();
		if (pop != POP_CAL) panel(m, 8, SHADOW);
		ui_zone(m, Z_NONE, 0);
		if (pop == POP_MENU) start_draw(m); else if (pop == POP_QUICK) quick_draw(m); else if (pop == POP_CAL) cal_draw(m); else if (pop == POP_SNAP) draw_snap(m); else draw_clips(m);
	} else if (!pop) toasts_draw();
	volume_draw();
	preview_draw();
	if (!ctx.on && (!full || pop)) bar_tip();
	tab_draw();
	surface_over();
	menu_draw(&ctx, rect(0, 0, W, H - (full && !pop ? 0 : BAR)), Z_ITEM);
}

// --- actions ---------------------------------------------------------------------------
bool shell_action(int id, int arg) {
	if (ctx.on) {
		if (id == Z_ITEM) { run_item(menu_pick(&ctx, arg)); return true; }
		shell_menu_close();
	}
	if (id == Z_ITEM) return true;
	bar_unfocus();
	if (pop == POP_MENU && start_action(id, arg)) return true;
	if (pop == POP_QUICK && quick_action(id, arg)) return true;
	if (panels_action(id, arg)) return true;
	switch (id) {
	case Z_START: if (pop == POP_MENU && !start_searching()) shell_open(POP_NONE); else shell_start(false); return true;
	case Z_SEARCHBOX: // le champ garde le clavier ; le bouton (petit ecran) ouvre et ferme
		if (!(pop == POP_MENU && start_searching() && start_to_bar())) shell_start(true);
		return true;
	case Z_TRAY: shell_open(pop == POP_QUICK ? POP_NONE : POP_QUICK); return true;
	case Z_CLOCK: shell_open(pop == POP_CAL ? POP_NONE : POP_CAL); return true;
	case Z_TASKVIEW: shell_taskview(); return true;
	case Z_DESKTOP: shell_open(POP_NONE); wm_show_desktop(); return true;
	case Z_SNAP: {
		Win *w = snap_w;
		shell_open(POP_NONE); snap_w = NULL;
		if (w && w->open && !w->full && !w->fixed) wm_place(w, snap_cell(rect(0, 0, W, H - BAR), arg / 4, arg % 4, 0));
		return true;
	}
	case Z_CLIP:
		if (arg < 0) { pop_damage(); while (nclips) free(clips[--nclips].s); pop_damage(); return true; }
		shell_open(POP_NONE);
		if (arg < nclips) { char *s = strdup(clips[arg].s); if (s) { clip_set(s, strlen(s)); free(s); paste_at = now() + 0.06; } }
		return true;
	case Z_TEMP: suivi_select(2); wm_launch(&app_suivi); return true;
	case Z_NONE: return true;
	case Z_PWCANCEL: blocked_cancel(); return true;
	case Z_PWFORCE: shell_open(POP_NONE); power_do(block_what); return true;
	case Z_REBOOT: power_ask(1); return true;
	case Z_POWEROFF: power_ask(2); return true;
	case Z_MODE: power_mode_set(arg); config_save(); pop_damage(); return true;
	case Z_THEME: theme_set(arg); config_save(); wm_damage_all(); return true;
	case Z_SHOT: shell_open(POP_NONE); fade_end(); capture_start(); return true;
	case Z_NAP: shell_open(POP_NONE); want_nap = true; return true;
	case Z_WIFI: wm_launch(&app_reseau); return true;
	case Z_SETTINGS: wm_launch(&app_systeme); return true;
	case Z_OUT: sound_next(); pop_damage(); return true;
	case Z_MUTE: sound_set(sound_volume, !sound_mute); pop_damage(); shell_bar_damage(); return true;
	case Z_VOL: sound_set(arg, false); pop_damage(); shell_bar_damage(); return true;
	}
	return bar_action(id, arg);
}
void shell_wheel(int d) {
	if (ctx.on) return;
	if (pop == POP_MENU) start_wheel(d);
}
bool shell_wants_keys(void) { return pop || ctx.on || bar_focused() || surface_focused(); }
void shell_key(Key k) {
	if (ctx.on) {
		int r = menu_key(&ctx, k);
		if (r > 0) run_item(r);
		else if (!ctx.on) wm_zones_drop(Z_ITEM);
		wm_damage_all();
		return;
	}
	if (bar_focused()) { bar_key(k); return; }
	if (pop == POP_POWER) { blocked_key(k); return; }
	if (k.sym == XKB_KEY_Escape) {
		if (pop == POP_MENU && start_escape()) return;
		shell_open(POP_NONE);
		return;
	}
	switch (pop) {
	case POP_NONE: if (surface_focused()) surface_key(k); break;
	case POP_MENU: start_key(k); break;
	case POP_QUICK: quick_key(k); break;
	case POP_CAL: cal_key(k); break;
	case POP_CLIP: clips_key(k); break;
	case POP_TASKVIEW: view_key(k); break;
	}
}

// Toutes les 2 s : ne redessine que ce qui a change, previent des evenements importants.
void shell_tick(void) {
	static char shown[300];
	static bool hot, ready, on;
	char s[300], m[8];
	time_t t = time(NULL);
	strftime(m, sizeof m, "%H:%M", localtime(&t));
	snprintf(s, sizeof s, "%s|%.0f|%d%s|%s", m, sys_last(S_TEMP), sys.online, sys.wifi, sys.health);
	if (strcmp(s, shown)) { strcpy(shown, s); shell_bar_damage(); }
	surface_load(false);
	if (pop == POP_QUICK) pop_damage();
	volume_tick();
	if (ready && on != sys.online) toast(sys.online ? I_NET : I_WIFI, sys.online ? "Internet connecté" : "Internet coupé", sys.online ? (sys.wifi[0] ? sys.wifi : "Par câble") : "Cliquez ici pour choisir un Wi-Fi.");
	ready = true;
	on = sys.online;
	bool h = !strncmp(sys.thermal, "BRIDE", 5);
	if (h && !hot) toast(I_TEMP, "Processeur trop chaud", "Vitesse réduite. Vérifiez le ventilateur.");
	hot = h;
	toasts_tick();
}
