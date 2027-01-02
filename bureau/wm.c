// Fenetres : empilement, deplacement, ancrage aux bords, clavier. La barre et les panneaux sont dans shell.c.
#include "app_commun.h"
#include "acces.h"
#include "app_fichiers.h"
#include <xkbcommon/xkbcommon-keysyms.h>

#define TITLE 36
#define RADIUS 8
#define GRIP 6

const App *const apps[NAPPS] = {&app_suivi, &app_conteneurs, &app_fichiers, &app_terminal, &app_editeur, &app_firefox, &app_calculatrice, &app_journal, &app_systeme,
	&app_vim, &app_emacs, &app_python, &app_reseau, &app_visionneuse, &app_magasin, &app_capture, &app_paint, &app_horloge, &app_pensebete, &app_lecteur};
// Tant que app_magasin.c n'est pas la : aucune application installee. Ses definitions remplacent celles-ci.
static void no_store(Win *w, Rect r) { (void)w; text(r, CENTER, F_REG, 14, T.dim, "Le Magasin n'est pas encore disponible."); }
__attribute__((weak)) const App app_magasin = {.img = "magasin", .name = "Magasin", .words = "magasin installer applications logiciels", .icon = I_APP, .tile = 0xff128a7e,
	.w = 720, .h = 480, .min_w = 480, .min_h = 320, .draw = no_store};
__attribute__((weak)) int magasin_apps(const App *const **l) { *l = NULL; return 0; }
int app_count(void) { const App *const *l; return NAPPS + imin(NSTORE, magasin_apps(&l)); }
const App *app_at(int i) {
	const App *const *l;
	if (i < NAPPS) return apps[i];
	return i - NAPPS < magasin_apps(&l) ? l[i - NAPPS] : NULL;
}
static Win wins[NAPPS], xwin[NEXT];
static App xapp[NEXT];
static char xtitle[NEXT][128], xid[NEXT][64];
static int xminw[NEXT], xminh[NEXT];
Win *order[NAPPS + NEXT];
int nopen;

int mouse_x, mouse_y;
static bool down_l;
static Rect damage[8];
static int ndamage;

static Zone shell_zones[220];
static int nshell;
static Win *zone_owner; // fenetre en cours de dessin, NULL pour la barre et le menu
static Zone over_zones[MENU_MAX + 8]; // le menu ouvert, par-dessus tout
static int nover;
static bool drawing_over;
Win *wm_drawing(void) { return zone_owner; }
static struct { Win *w; bool shell; Rect r; int id, arg; } hot, pressed;

static bool super_alone;
static Win *grab; // fenetre qui suit la souris bouton enfonce
static char *clip;
int clip_serial;

enum { D_NONE, D_MOVE, D_SIZE, D_SCROLL, D_TEXT };
static struct { int mode, edge, ox, oy; Rect start, snap; Win *w; } drag;

// --- zones a redessiner --------------------------------------------------------
void wm_damage(Rect r) {
	r = intersect(r, rect(0, 0, W, H));
	if (empty(r)) return;
	for (int i = 0; i < ndamage; i++)
		if (!empty(intersect(damage[i], r))) {
			r = unite(damage[i], r);
			damage[i] = damage[--ndamage];
			i = -1;
		}
	if (ndamage == 8) { r = unite(r, damage[7]); ndamage = 7; wm_damage(r); return; }
	damage[ndamage++] = r;
}
void wm_damage_all(void) { ndamage = 0; wm_damage(rect(0, 0, W, H)); }
static void damage_win(Win *w) { wm_damage(inset(w->r, -SHADOW - 8)); }
// --- animations : courtes, sortie exponentielle --------------------------------
static struct { Win *w; double at; int dy; } rise; // fenetre qui arrive
static struct { Rect from, to, now; double at, len; int alpha; bool on; } ghost; // silhouette qui file
static float ease(double at, double len) { float k = 1 - fmin(1, (now() - at) / len); return k * k * k * k; } // 1 au depart, 0 a la fin
static void damage_ghost(void) { wm_damage(inset(ghost.now, -2)); }
static void fly(Rect from, Rect to, double len) {
	if (ghost.on) damage_ghost();
	ghost.from = ghost.now = from; ghost.to = to; ghost.at = now(); ghost.len = len; ghost.alpha = 170; ghost.on = true;
	damage_ghost();
}
static void arrive(Win *w) { rise.w = w; rise.at = now(); rise.dy = 14; }
bool wm_animate(void) {
	bool busy = dialog_animate();
	if (rise.w) {
		damage_win(rise.w);
		rise.dy = 14 * ease(rise.at, 0.15);
		if (!rise.dy) rise.w = NULL;
		busy = true;
	}
	if (ghost.on) {
		damage_ghost();
		float k = ease(ghost.at, ghost.len);
		Rect a = ghost.from, b = ghost.to;
		ghost.now = rect(b.x + (a.x - b.x) * k, b.y + (a.y - b.y) * k, b.w + (a.w - b.w) * k, b.h + (a.h - b.h) * k);
		ghost.alpha = 170 * fminf(1, 3 * k);
		if (now() - ghost.at >= ghost.len) ghost.on = false; else damage_ghost();
		busy = true;
	}
	return busy;
}
Win *wm_win(const App *a) { for (int i = 0; i < NAPPS; i++) if (wins[i].app == a) return &wins[i]; return NULL; }
static bool matches_id(const App *a, int i) { return a->id && strstr(xid[i], a->id); }
Win *wm_of(const App *a) {
	if (!a->id) { Win *w = wm_win(a); return w && w->open ? w : NULL; }
	for (int i = nopen - 1; i >= 0; i--) if (order[i]->ext && matches_id(a, order[i] - xwin)) return order[i];
	return NULL;
}
// --- bureaux virtuels ------------------------------------------------------------
int wm_desk, wm_ndesk = 1;
Win *wm_slot(int i) { Win *w = i < NAPPS ? &wins[i] : &xwin[i - NAPPS]; return w->open ? w : NULL; }
const char *wm_id(const Win *w) { return w >= xwin && w < xwin + NEXT ? xid[w - xwin] : ""; }
bool wm_matches(const App *a, const Win *w) { return w->app == a || w->app->group == a || (a->id && *wm_id(w) && strstr(wm_id(w), a->id)); }
void wm_desk_go(int d) {
	if (d < 0 || d >= wm_ndesk || d == wm_desk) return;
	for (int i = 0; i < nopen; i++) {
		Win *w = order[i];
		if (w->desk == wm_desk) { w->kept_min = w->min; w->min = true; }
		else if (w->desk == d) w->min = w->kept_min;
	}
	wm_desk = d;
	rise.w = NULL; drag.mode = D_NONE;
	wm_damage_all();
}
void wm_desk_new(void) { if (wm_ndesk < NDESK) { wm_ndesk++; wm_desk_go(wm_ndesk - 1); wm_damage_all(); } }
void wm_desk_send(Win *w, int d) {
	if (d == w->desk || d < 0 || d >= wm_ndesk) return;
	if (w->desk == wm_desk) { w->kept_min = w->min; w->min = true; }
	else if (d == wm_desk) w->min = w->kept_min;
	w->desk = d;
	wm_damage_all();
}
void wm_desk_del(int d) { // ses fenetres passent au bureau voisin
	if (wm_ndesk < 2 || d < 0 || d >= wm_ndesk) return;
	int to = d ? d - 1 : 1;
	if (d == wm_desk) wm_desk_go(to);
	for (int i = 0; i < nopen; i++) if (order[i]->desk == d) wm_desk_send(order[i], to);
	for (int i = 0; i < nopen; i++) if (order[i]->desk > d) order[i]->desk--;
	if (wm_desk > d) wm_desk--;
	wm_ndesk--;
	wm_damage_all();
}
static bool tip_off; // infobulle cachee par un clic ou une touche, jusqu'au prochain mouvement
static void tip_hide(bool off) {
	if (off == tip_off) return;
	tip_off = off;
	if (hot.id && !hot.w && hot.r.y >= H - BAR) wm_damage(rect(0, H - BAR - 44, W, 44));
}
bool wm_hot(Rect *r, int *id, int *arg) {
	if (tip_off || !hot.id || hot.w || hot.r.y < H - BAR) return false;
	*r = hot.r; *id = hot.id; *arg = hot.arg;
	return true;
}
bool wm_full(void) { Win *w = wm_top(); return w && w->full; }
bool wm_visible(const App *a) { Win *w = wm_win(a); return w->open && !w->min; }
void wm_damage_app(const App *a) { if (wm_visible(a)) wm_damage(wm_win(a)->r); }
bool wm_dirty(void) { return ndamage > 0; }

Win *wm_top(void) { for (int i = nopen - 1; i >= 0; i--) if (!order[i]->min) return order[i]; return NULL; }
static void raise_win(Win *w) {
	surface_blur();
	wm_desk_go(w->desk);
	Win *t = wm_top();
	int i = 0;
	while (i < nopen && order[i] != w) i++;
	if (i == nopen) nopen++;
	for (; i < nopen - 1; i++) order[i] = order[i + 1];
	order[nopen - 1] = w;
	if (t) damage_win(t);
	damage_win(w);
	shell_bar_damage();
}
static Rect content(Win *w);
static Rect work_area(void) { return rect(0, 0, W, H - BAR); }
Rect wm_content(Win *w) { return content(w); }
static Rect content(Win *w) { if (w->bare || w->full) return w->r; return rect(w->r.x + 1, w->r.y + TITLE, w->r.w - 2, w->r.h - TITLE - 1); }
bool clip_secret;
// Image copiee (Capture, Paint) : le PNG pour les logiciels, les points pour Paint. Un texte copie la remplace.
static unsigned char *cpng;
static uint32_t *cpx;
static size_t cpng_n;
static int cpx_w, cpx_h;
static void clip_no_image(void) { free(cpng); free(cpx); cpng = NULL; cpx = NULL; cpng_n = 0; }
void clip_set_png(unsigned char *png, size_t n, uint32_t *px, int w, int h) {
	clip_no_image();
	cpng = png; cpng_n = n; cpx = px; cpx_w = w; cpx_h = h;
	free(clip); clip = NULL; clip_serial++;
}
const unsigned char *clip_png(size_t *n) { *n = cpng_n; return cpng; }
const uint32_t *clip_pixels(int *w, int *h) { *w = cpx_w; *h = cpx_h; return cpx; }
void clip_set(const char *t, size_t n) { clip_no_image(); char *c = malloc(n + 1); if (!clip_secret) shell_clip_note(t, n); clip_secret = false; if (c) { memcpy(c, t, n); c[n] = 0; free(clip); clip = c; clip_serial++; } }
const char *clip_get(void) { return clip ? clip : ""; }
void wm_show(Win *w) {
	shell_open(POP_NONE);
	wm_desk_go(w->desk);
	if (w->min) { fly(shell_task_rect(w), w->r, 0.13); arrive(w); }
	w->min = false;
	raise_win(w);
}
static double expected_exit; // « Fin de tache » : l'arret qui suit est voulu
void wm_expect_exit(void) { expected_exit = now() + 10; }
static void run_done(char *out, int status, int arg) {
	(void)out; (void)arg;
	if (status == 3) toast(I_APP, "Logiciels absents du SSD", "Installez-les depuis le PC.");
	else if (status && now() > expected_exit) toast(I_APP, "L'application s'est arrêtée", "Relancez-la depuis le menu.");
}
void wm_launch(const App *a) {
	Win *w = wm_win(a);
	shell_open(POP_NONE);
	if (a == &app_reseau) { extern void params_wifi(void); params_wifi(); return; } // Wi-Fi : une page de Parametres
	if (a->term) { terminal_run(a->term); return; }
	if (a->run) {
		if ((w = wm_of(a))) { wm_show(w); return; }
		char t[64];
		snprintf(t, sizeof t, "%s s'ouvre", a->name);
		if (a == &app_firefox && !sys.online) toast(I_WIFI, "Pas d'Internet", "Cliquez ici pour choisir un Wi-Fi.");
		toast(a->icon, t, "Un instant.");
		job_run(a->run, run_done, 0);
		return;
	}
	if (!w->open) {
		int n = nopen;
		Rect wa = work_area();
		w->open = true; w->min = w->max = false; w->desk = wm_desk;
		w->scroll = w->scroll_max = 0; w->focus = -1; w->nzones = 0;
		w->r.w = imin(a->w, wa.w - 32); w->r.h = imin(a->h, wa.h - 32);
		w->r.x = iclamp((wa.w - w->r.w) / 2 + n * 32, 0, imax(0, wa.w - w->r.w));
		w->r.y = iclamp((wa.h - w->r.h) / 2 + n * 28, 0, imax(0, wa.h - w->r.h));
		if (a->open) a->open(w);
		arrive(w);
	}
	wm_desk_go(w->desk);
	w->min = false;
	raise_win(w);
}
static void forget_win(Win *w);
static Win *last_min; // la derniere reduite : c'est elle qu'Alt+Tab reprend
Win *wm_last_min(void) { return last_min && last_min->open && last_min->min && last_min->desk == wm_desk ? last_min : NULL; }
void wm_close(Win *w) {
	if (!w || !w->open) return;
	if (!w->min) fly(w->r, inset(w->r, imin(w->r.w, w->r.h) / 14), 0.11);
	if (w->app->close) w->app->close(w);
	forget_win(w);
}
static void close_win(Win *w) {
	if (w->app->closing && !w->app->closing(w)) { damage_win(w); return; }
	wm_close(w);
}
static void forget_win(Win *w) {
	int i = 0;
	if (grab == w) grab = NULL;
	if (rise.w == w) rise.w = NULL;
	if (last_min == w) last_min = NULL;
	shell_forget(w);
	ui_forget(w);
	damage_win(w);
	w->open = false;
	while (i < nopen && order[i] != w) i++;
	for (nopen--; i < nopen; i++) order[i] = order[i + 1];
	if (hot.w == w) memset(&hot, 0, sizeof hot);
	if (pressed.w == w) memset(&pressed, 0, sizeof pressed);
	if (drag.w == w) drag.mode = D_NONE;
	if (wm_top()) damage_win(wm_top());
	shell_bar_damage();
}
void wm_minimize(Win *w) {
	if (w->desk != wm_desk) { w->kept_min = true; return; }
	ui_forget(w);
	damage_win(w);
	if (!w->min) fly(w->r, shell_task_rect(w), 0.15);
	if (rise.w == w) rise.w = NULL;
	w->min = true;
	last_min = w;
	if (wm_top()) damage_win(wm_top());
	shell_bar_damage();
}
// --- fenetres d'applications tierces ----------------------------------------------
Win *wm_ext_open(const char *title, const char *id, int cw, int ch, bool bare, bool child, int minw, int minh, void *ext) {
	int i = 0;
	while (i < NEXT && xwin[i].open) i++;
	if (i == NEXT) return NULL;
	Win *w = &xwin[i], *t = wm_top();
	Rect wa = work_area();
	memset(w, 0, sizeof *w);
	snprintf(xtitle[i], sizeof xtitle[i], "%s", title); snprintf(xid[i], sizeof xid[i], "%s", id);
	xapp[i] = way_app;
	xapp[i].name = xtitle[i]; xapp[i].icon = I_APP; xapp[i].tile = 0xff586b72; xapp[i].img = "appli";
	for (int k = 0, n = app_count(); k < n; k++) {
		const App *a = app_at(k);
		if (a && matches_id(a, i)) { xapp[i].icon = a->icon; xapp[i].tile = a->tile; xapp[i].img = a->img; toast_end(a->icon); }
	}
	xapp[i].min_w = xminw[i] = minw; xapp[i].min_h = xminh[i] = minh;
	w->app = &xapp[i]; w->desk = child && t ? t->desk : wm_desk; w->ext = ext; w->bare = bare; w->focus = -1; w->open = true;
	w->r.w = cw + (bare ? 0 : 2); w->r.h = ch + (bare ? 0 : TITLE + 1);
	Rect o = child && t ? t->r : wa; // une boite de dialogue se place sur sa fenetre
	int n = child ? 0 : nopen;
	w->r.x = iclamp(o.x + (o.w - w->r.w) / 2 + n * 32, 0, imax(0, wa.w - w->r.w));
	w->r.y = iclamp(o.y + (o.h - w->r.h) / 2 + n * 28, 0, imax(0, wa.h - w->r.h));
	raise_win(w);
	if (!bare) arrive(w);
	return w;
}
void wm_ext_close(Win *w) { forget_win(w); }
void wm_ext_title(Win *w, const char *t) { snprintf(xtitle[w - xwin], sizeof *xtitle, "%s", t); if (!w->bare) damage_win(w); shell_bar_damage(); }
void wm_ext_size(Win *w, int cw, int ch) { damage_win(w); w->r.w = cw + (w->bare ? 0 : 2); w->r.h = ch + (w->bare ? 0 : TITLE + 1); damage_win(w); }
bool wm_resizing(Win *w) { return drag.w == w && drag.mode == D_SIZE; }
void wm_ext_drag(Win *w, int edge) {
	if (w->full) return;
	drag.mode = edge ? D_SIZE : D_MOVE; drag.w = w; drag.edge = edge; drag.snap = rect(0, 0, 0, 0);
	drag.ox = edge ? mouse_x : mouse_x - w->r.x; drag.oy = edge ? mouse_y : mouse_y - w->r.y;
	drag.start = edge ? w->r : rect(mouse_x, mouse_y, 0, 0);
	down_l = true;
}
static void place(Win *w, Rect r, bool max);
void wm_ext_state(Win *w, int what) {
	if (what == X_MIN) wm_minimize(w);
	else if (what == X_MAX) { if (!w->max) place(w, work_area(), true); }
	else if (what == X_UNMAX) { if (w->max && !w->full) place(w, w->restore, false); }
	else if (what == X_FULL && !w->full) { w->was_max = w->max; if (!w->max) w->restore = w->r; w->full = w->max = true; w->r = rect(0, 0, W, H); wm_damage_all(); }
	else if (what == X_UNFULL && w->full) { w->full = false; w->max = w->was_max; w->r = w->max ? work_area() : w->restore; wm_damage_all(); }
}
static void place(Win *w, Rect r, bool max) {
	damage_win(w);
	if (!w->max && max) w->restore = w->r;
	w->r = r; w->max = max;
	damage_win(w);
}
static void toggle_max(Win *w) {
	if (w->fixed) return;
	if (w->max) place(w, w->restore, false);
	else place(w, work_area(), true);
}

void wm_toggle_max(Win *w) { toggle_max(w); }
void wm_place(Win *w, Rect r) { Rect keep = w->max ? w->restore : w->r; place(w, r, false); w->restore = keep; }
void wm_request_close(Win *w) { close_win(w); }
void wm_show_desktop(void) { // tout reduire ; une seconde fois, tout revient
	bool any = wm_top(), some = false;
	if (any) last_min = wm_top();
	for (int i = 0; i < nopen; i++) {
		Win *w = order[i];
		if (w->desk != wm_desk) continue;
		if (any) { w->by_show = !w->min; w->min = true; }
		else some |= w->by_show;
	}
	for (int i = 0; i < nopen && !any; i++) if (order[i]->desk == wm_desk && (!some || order[i]->by_show)) order[i]->min = order[i]->by_show = false;
	shell_bar_damage();
	wm_damage_all();
}
// Une fenetre fixe sans application (boite de dialogue), dans une place des fenetres tierces.
Win *wm_free_open(const App *model, const char *title, const char *img, int cw, int ch) {
	int i = 0;
	while (i < NEXT && xwin[i].open) i++;
	if (i == NEXT) return NULL;
	Win *w = &xwin[i];
	Rect wa = work_area();
	memset(w, 0, sizeof *w);
	snprintf(xtitle[i], sizeof xtitle[i], "%s", title); xid[i][0] = 0;
	xapp[i] = *model;
	xapp[i].name = xtitle[i]; xapp[i].img = img;
	w->app = &xapp[i]; w->desk = wm_desk; w->focus = -1; w->open = w->fixed = true;
	w->r = rect(imax(0, (wa.w - cw) / 2), imax(0, (wa.h - ch) / 2), cw, ch);
	shell_open(POP_NONE);
	raise_win(w);
	arrive(w);
	return w;
}
// --- elements d'interface --------------------------------------------------------
bool ui_zone(Rect r, int id, int arg) {
	Zone z = {r, id, arg};
	if (drawing_over) { if (nover < MENU_MAX + 8) over_zones[nover++] = z; }
	else if (zone_owner) { if (zone_owner->nzones < MAX_ZONES) zone_owner->zones[zone_owner->nzones++] = z; }
	else if (nshell < 220) shell_zones[nshell++] = z;
	return hot.id == id && hot.arg == arg && hot.w == zone_owner && same(hot.r, r);
}
void wm_zones_drop(int id) { // zones de la barre perimees : on les retire sans attendre le prochain dessin
	int n = 0;
	for (int i = 0; i < nshell; i++) if (shell_zones[i].id != id) shell_zones[n++] = shell_zones[i];
	nshell = n;
	if (!hot.w && hot.id == id) memset(&hot, 0, sizeof hot);
}
bool ui_pressed(Rect r, int id, int arg) {
	return down_l && pressed.id == id && pressed.arg == arg && pressed.w == zone_owner && same(pressed.r, r);
}
bool wm_scrolling(const Win *w) { return drag.mode == D_SCROLL && drag.w == w; }
// --- dessin ---------------------------------------------------------------------
static void window_mark(int kind, int x, int y, Color c) { // traits fins de 10 px
	if (kind == 0) fill(rect(x - 5, y, 10, 1), c);
	else if (kind == 1) stroke_round(rect(x - 5, y - 5, 10, 10), 2, c);
	else if (kind == 2) { line(x - 4.5f, y - 4.5f, x + 4.5f, y + 4.5f, 1.1f, c); line(x + 4.5f, y - 4.5f, x - 4.5f, y + 4.5f, 1.1f, c); }
	else {
		stroke_round(rect(x - 5, y - 3, 8, 8), 2, c);
		fill(rect(x - 3, y - 5, 7, 1), c); fill(rect(x + 4, y - 4, 1, 7), c);
	}
}
static void draw_win(Win *w, bool active) {
	Rect r = w->r;
	int rad = w->max ? 0 : RADIUS;
	if (!w->max) shadow(r, rad, active ? SHADOW : SHADOW - 12, active ? T.shadow : T.shadow * 2 / 3);
	if (w->bare || w->full) { w->nzones = 0; zone_owner = w; w->app->draw(w, w->r); ui_scroll_flush(w); zone_owner = NULL; return; }
	Rect head = rect(r.x, r.y, r.w, TITLE);
	fill_round(rect(r.x, r.y + TITLE, r.w, r.h - TITLE), rad, C_BL | C_BR, T.surface);
	if (active) glass(head, rad, C_TL | C_TR); // la fenetre au premier plan laisse deviner le fond
	else fill_round(head, rad, C_TL | C_TR, T.panel);
	fill(rect(r.x, r.y + TITLE - 1, r.w, 1), T.line);
	zone_owner = w;
	w->nzones = 0;
	if (w->app->title) w->app->title(w, rect(r.x, r.y, r.w - 3 * 46, TITLE));
	else {
		app_tile(w->app, r.x + 22, r.y + TITLE / 2, 20);
		text(rect(r.x + 42, r.y, r.w - 42 - 3 * 46, TITLE), LEFT, F_BOLD, 13, active ? T.text : T.dim, w->app->name);
	}
	Rect old = gfx_clip(content(w));
	w->app->draw(w, content(w));
	ui_scroll_flush(w);
	gfx_unclip(old);
	for (int i = w->fixed ? 2 : 0; i < 3; i++) { // reduire, agrandir, fermer : comme sous Windows
		Rect b = rect(r.x + r.w - (3 - i) * 46, r.y, 46, TITLE);
		bool h = ui_zone(b, Z_WMIN + i, 0);
		if (h) fill_round(b, i == 2 ? rad : 0, C_TR, i == 2 ? 0xffc42b1c : T.hover);
		window_mark(i == 1 && w->max ? 3 : i, b.x + 23, b.y + TITLE / 2, h && i == 2 ? 0xffffffff : active || h ? T.text : T.dim);
	}
	if (active && w->focus >= 0 && w->focus < w->nzones) {
		ui_focus_ring(w->zones[w->focus].r);
	}
	if (!w->max) stroke_round(r, rad, T.edge);
	zone_owner = NULL;
}

// Le fond ne se recopie pas sous les fenetres : le rectangle moins leur coeur opaque, en morceaux.
static void wall_around(Rect area) {
	Rect piece[48] = {area};
	int n = 1;
	for (int k = 0; k < nopen; k++) {
		Win *w = order[k];
		if (w->min || w == rise.w) continue;
		// sans cadre (Firefox...), seul ce que la surface declare opaque, et qui est donc recopie tel quel, cache le fond
		Rect core = w->bare ? way_opaque(w) : w->max ? w->r : inset(w->r, RADIUS);
		for (int i = n - 1; i >= 0; i--) {
			Rect p = piece[i], c = intersect(p, core);
			if (empty(c) || n + 3 > 48) continue;
			piece[i] = piece[--n];
			const Rect left[4] = {{p.x, p.y, p.w, c.y - p.y}, {p.x, c.y + c.h, p.w, p.y + p.h - c.y - c.h},
				{p.x, c.y, c.x - p.x, c.h}, {c.x + c.w, c.y, p.x + p.w - c.x - c.w, c.h}};
			for (int j = 0; j < 4; j++) if (!empty(left[j])) piece[n++] = left[j];
		}
	}
	for (int i = 0; i < n; i++) {
		Rect old = gfx_clip(piece[i]);
		shell_wall();
		gfx_unclip(old);
	}
}
static double t_wall, t_wins, t_shell, t_present; // cumul, pendant une mesure
static void compose(const Rect *list, int n) {
	gfx_target(screen_px, W, H);
	shell_prepare();
	for (int i = 0; i < n; i++) {
		Rect old = gfx_clip(list[i]);
		int first = -1; // une fenetre qui couvre toute la zone cache ce qu'il y a dessous
		for (int k = nopen - 1; k >= 0 && first < 0; k--) {
			Rect in = order[k]->max ? order[k]->r : inset(order[k]->r, RADIUS);
			if (!order[k]->min && order[k] != rise.w && same(intersect(in, list[i]), list[i])) first = k;
		}
		double t0 = gfx_mesure ? now() : 0;
		if (first < 0) wall_around(list[i]);
		double t1 = gfx_mesure ? now() : 0;
		for (int k = imax(first, 0); k < nopen; k++) {
			Win *w = order[k];
			int dy = w == rise.w ? rise.dy : 0;
			if (w->min || empty(intersect(inset(w->r, -SHADOW - 8 - dy), list[i]))) continue;
			w->r.y += dy;
			draw_win(w, w == wm_top());
			w->r.y -= dy;
		}
		way_draw_popups();
		if (ghost.on) {
			dim_round(ghost.now, RADIUS, T.surface, ghost.alpha);
			dim_round(inset(ghost.now, 1), RADIUS - 1, T.accent, ghost.alpha / 7);
			stroke_round(ghost.now, RADIUS, T.edge);
		}
		if (drag.mode == D_MOVE && !empty(drag.snap)) {
			fill_round(inset(drag.snap, 8), 14, C_ALL, T.soft);
			stroke_round(inset(drag.snap, 8), 14, T.accent);
		}
		double t2 = gfx_mesure ? now() : 0;
		nshell = 0;
		shell_draw();
		if (ui_menu_active() && ui_menu_owner() && (pop || ui_menu_owner() != wm_top())) ui_menu_dismiss();
		drawing_over = true; nover = 0; zone_owner = ui_menu_owner();
		ui_over_draw();
		drawing_over = false; zone_owner = NULL;
		gfx_unclip(old);
		if (gfx_mesure) { t_wall += t1 - t0; t_wins += t2 - t1; t_shell += now() - t2; }
	}
}
// La fenetre est dessinee hors ecran puis reduite par moyenne. L'application n'est pas reveillee : une
// surface Wayland garde sa derniere image. Ses zones cliquables sont remises comme avant.
uint32_t *wm_thumb(Win *w, int maxw, int maxh, int *tw, int *th) {
	uint32_t *big = malloc((size_t)W * H * 4), *out = NULL;
	if (!big) return NULL;
	Rect keep = w->r;
	bool min = w->min;
	Zone zones[MAX_ZONES];
	int nz = w->nzones, shell = nshell;
	memcpy(zones, w->zones, sizeof zones);
	w->min = false;
	w->r.x = iclamp(w->r.x, 0, imax(0, W - w->r.w)); w->r.y = iclamp(w->r.y, 0, imax(0, H - w->r.h));
	Rect r = intersect(w->r, rect(0, 0, W, H));
	gfx_target(big, W, H);
	Rect old = gfx_clip(r);
	fill(r, T.panel);
	draw_win(w, true);
	gfx_unclip(old);
	gfx_target(screen_px, W, H);
	w->r = keep; w->min = min; w->nzones = nz; nshell = shell;
	memcpy(w->zones, zones, sizeof zones);
	float k = fminf(1, fminf((float)maxw / imax(1, r.w), (float)maxh / imax(1, r.h)));
	int dw = imax(1, r.w * k), dh = imax(1, r.h * k);
	if (!empty(r) && (out = malloc((size_t)dw * dh * 4))) {
		for (int y = 0; y < dh; y++) {
			int y0 = r.y + y * r.h / dh, y1 = imax(y0 + 1, r.y + (y + 1) * r.h / dh);
			for (int x = 0; x < dw; x++) {
				int x0 = r.x + x * r.w / dw, x1 = imax(x0 + 1, r.x + (x + 1) * r.w / dw);
				unsigned cr = 0, cg = 0, cb = 0, n = (x1 - x0) * (y1 - y0);
				for (int j = y0; j < y1; j++)
					for (int i = x0; i < x1; i++) { uint32_t c = big[(size_t)j * W + i]; cr += c >> 16 & 255; cg += c >> 8 & 255; cb += c & 255; }
				out[y * dw + x] = (cr / n) << 16 | (cg / n) << 8 | cb / n;
			}
		}
		*tw = dw; *th = dh;
	}
	free(big);
	if (!min) damage_win(w); // ce qu'elle a note en se dessinant (positions) est refait a sa place
	return out;
}
const uint32_t *wm_recompose(void) {
	Rect all = rect(0, 0, W, H);
	compose(&all, 1);
	wm_damage_all();
	return screen_px;
}
void wm_frame(void) {
	if (!ndamage || !plat_ready()) return;
	Rect list[8];
	int n = ndamage;
	memcpy(list, damage, sizeof list);
	ndamage = 0;
	compose(list, n);
	double t = now();
	plat_present(list, n);
	t_present = now() - t;
	distant_damage(list, n);
}
// Mesure sur la machine : 60 images entieres telles quelles a l'ecran, puis le detail dans un fichier.
static int by_time(const void *a, const void *b) { double d = *(const double *)a - *(const double *)b; return (d > 0) - (d < 0); }
void wm_mesure(void) {
	enum { N = 60 };
	Rect all = rect(0, 0, W, H);
	double ms[N];
	compose(&all, 1); // caches chauds
	memset(gfx_temps, 0, sizeof gfx_temps);
	t_wall = t_wins = t_shell = 0;
	gfx_mesure = true;
	for (int i = 0; i < N; i++) { double t = now(); compose(&all, 1); ms[i] = (now() - t) * 1000; }
	gfx_mesure = false;
	qsort(ms, N, sizeof *ms, by_time);
	int shown = 0;
	for (int i = 0; i < nopen; i++) shown += !order[i]->min;
	double k = 1000.0 / N, *g = gfx_temps;
	char s[600];
	snprintf(s, sizeof s, "image entiere %dx%d, %d fenetres : mediane %.2f ms (min %.2f, 90 %% %.2f, max %.2f)\n"
		"par etape : fond %.2f, fenetres %.2f, barre et panneaux %.2f ms\n"
		"par operation : aplats %.2f, ombres %.2f, verre %.2f, texte %.2f, copies d'images %.2f ms\n"
		"derniere copie vers l'ecran : %.2f ms\n",
		W, H, shown, ms[N / 2], ms[0], ms[N * 9 / 10], ms[N - 1], t_wall * k, t_wins * k, t_shell * k,
		g[G_FILL] * k, g[G_SHADOW] * k, g[G_GLASS] * k, g[G_TEXT] * k, g[G_BLIT] * k, t_present * 1000);
	const char *path = getenv("BUREAU_MESURE") ?: "/tmp/beretos-mesure.txt";
	FILE *f = fopen(path, "a");
	if (f) { fputs(s, f); fclose(f); }
	fputs(s, stderr);
	char b[96];
	snprintf(b, sizeof b, "Image entière : %.1f ms. Détail dans %s", ms[N / 2], path);
	toast(I_APP, "Mesure terminée", b);
	wm_damage_all();
}

// --- actions ----------------------------------------------------------------------
static void activate(Win *w, int id, int arg) {
	if (!w && shell_action(id, arg)) return;
	if (id == UI_FIELDMENU) { // le menu d'un champ : son choix arrive comme une touche
		Key k;
		if (ui_field_menu_pick(arg, &k) && w && w->app->key) { w->app->key(w, k); wm_damage(w->r); }
		return;
	}
	switch (id) {
	case Z_WMIN: wm_minimize(w); return;
	case Z_WMAX: toggle_max(w); return;
	case Z_WCLOSE: close_win(w); return;
	}
	if (w && w->app->action) { w->app->action(w, id, arg); wm_damage(w->r); }
}

// Ce qui se trouve sous la souris : menu, barre, puis fenetres de haut en bas.
static Win *win_at(int x, int y) {
	if (ui_menu_hit(x, y)) return ui_menu_owner();
	if (shell_hit(x, y)) return NULL;
	Win *m = way_popup_win(x, y);
	if (m) return m;
	for (int i = nopen - 1; i >= 0; i--)
		if (!order[i]->min && inside(order[i]->max ? order[i]->r : inset(order[i]->r, -GRIP), x, y)) return order[i];
	return NULL;
}
static int edge_at(Win *w, int x, int y) { // bits : 1 gauche, 2 droite, 4 haut, 8 bas
	if (!w || w->max || w->fixed || way_popup_win(x, y) || ui_menu_hit(x, y)) return 0;
	Rect r = w->r;
	int e = 0, c = 14;
	if (inside(inset(r, 3), x, y)) return 0;
	if (x < r.x + 3) e |= 1; else if (x >= r.x + r.w - 3) e |= 2;
	if (y < r.y + 3) e |= 4; else if (y >= r.y + r.h - 3) e |= 8;
	if (e & 12) { if (x < r.x + c) e |= 1; else if (x >= r.x + r.w - c) e |= 2; }
	if (e & 3) { if (y < r.y + c) e |= 4; else if (y >= r.y + r.h - c) e |= 8; }
	return e;
}
static void update_hot(void) {
	Win *w = win_at(mouse_x, mouse_y);
	bool menu = ui_menu_hit(mouse_x, mouse_y);
	const Zone *z = menu ? over_zones : w ? w->zones : shell_zones, *f = NULL;
	int n = menu ? nover : w ? w->nzones : nshell;
	if (menu || !w || !edge_at(w, mouse_x, mouse_y))
		for (int i = 0; i < n; i++) if (inside(z[i].r, mouse_x, mouse_y)) f = &z[i];
	bool was = hot.id != 0;
	if (f && was && hot.w == w && hot.id == f->id && hot.arg == f->arg && same(hot.r, f->r)) return;
	if (was) wm_damage(hot.r);
	if ((was && !hot.w && hot.r.y >= H - BAR) || (f && !w && f->r.y >= H - BAR)) wm_damage(rect(0, H - BAR - 44, W, 44)); // infobulle
	memset(&hot, 0, sizeof hot);
	if (f) { hot.w = w; hot.r = f->r; hot.id = f->id; hot.arg = f->arg; wm_damage(hot.r); }
	shell_hover(hot.w ? 0 : hot.id, hot.arg);
	bool m = hot.w && hot.id == Z_WMAX && !hot.w->fixed;
	shell_snap_hover(m ? hot.w : NULL, hot.r);
}
static Rect snap_rect(void) {
	Rect a = work_area();
	if (drag.w && drag.w->fixed) return rect(0, 0, 0, 0);
	if ((mouse_x <= 1 || mouse_x >= W - 2) && (mouse_y < 64 || mouse_y > a.h - 64)) // un coin : un quart
		return rect(mouse_x <= 1 ? 0 : W / 2, mouse_y < 64 ? 0 : a.h / 2, mouse_x <= 1 ? W / 2 : W - W / 2, mouse_y < 64 ? a.h / 2 : a.h - a.h / 2);
	if (mouse_y <= 1) return a;
	if (mouse_x <= 1) return rect(0, 0, W / 2, a.h);
	if (mouse_x >= W - 2) return rect(W / 2, 0, W - W / 2, a.h);
	return rect(0, 0, 0, 0);
}
void wm_motion(int x, int y) {
	tip_hide(false);
	mouse_x = iclamp(x, 0, W - 1); mouse_y = iclamp(y, 0, H - 1);
	shell_motion();
	if (way_held()) { way_motion(NULL); goto moved; }
	if (grab) { grab->app->mouse(grab, mouse_x, mouse_y, MS_MOVE); goto moved; }
	if (surface_dragging()) { surface_motion(); goto moved; }
	if (drag.mode == D_TEXT) { ui_field_drag(mouse_x); damage_win(drag.w); goto moved; }
	if (drag.mode == D_SCROLL) {
		drag.w->scroll = iclamp(drag.start.y + (int64_t)(mouse_y - drag.oy) * drag.edge / 256, 0, drag.w->scroll_max);
		damage_win(drag.w);
		goto moved;
	}
	if (drag.mode == D_MOVE) {
		Win *w = drag.w;
		if (w->max) { // tirer une fenetre agrandie la detache sous la souris
			if (abs(mouse_x - drag.start.x) + abs(mouse_y - drag.start.y) < 6) goto moved;
			Rect r = w->restore;
			drag.ox = r.w * drag.ox / imax(1, w->r.w);
			place(w, rect(mouse_x - drag.ox, mouse_y - drag.oy, r.w, r.h), false);
		}
		damage_win(w);
		w->r.x = iclamp(mouse_x - drag.ox, 80 - w->r.w, W - 80);
		w->r.y = iclamp(mouse_y - drag.oy, 0, H - BAR - TITLE);
		damage_win(w);
		Rect s = snap_rect();
		if (!same(s, drag.snap)) { wm_damage(drag.snap); wm_damage(s); drag.snap = s; }
	} else if (drag.mode == D_SIZE) {
		Win *w = drag.w;
		Rect r = drag.start;
		int dx = mouse_x - drag.ox, dy = mouse_y - drag.oy, mw = w->app->min_w, mh = w->app->min_h;
		if (drag.edge & 1) { dx = imin(dx, r.w - mw); r.x += dx; r.w -= dx; }
		if (drag.edge & 2) r.w = imax(mw, r.w + dx);
		if (drag.edge & 4) { dy = imax(imin(dy, r.h - mh), -r.y); r.y += dy; r.h -= dy; }
		if (drag.edge & 8) r.h = imax(mh, r.h + dy);
		place(w, r, false);
	} else {
		update_hot();
		static const int kinds[16] = {0, CUR_H, CUR_H, 0, CUR_V, CUR_D1, CUR_D2, 0, CUR_V, CUR_D2, CUR_D1};
		Win *w = win_at(mouse_x, mouse_y);
		int e = edge_at(w, mouse_x, mouse_y);
		if (!way_motion(e || hot.id ? NULL : w)) plat_cursor(hot.id && hot.w && ui_field_at(hot.w, hot.r, hot.id, hot.arg) ? CUR_TEXT : kinds[e]);
	}
moved:
	plat_cursor_move(mouse_x, mouse_y);
}
Win *wm_under(void) { return win_at(mouse_x, mouse_y); }
static bool in_body(Win *w) { return w && (!hot.id || hot.id & UI_DRAG) && !ui_menu_hit(mouse_x, mouse_y) && inside(content(w), mouse_x, mouse_y) && !edge_at(w, mouse_x, mouse_y); }
void wm_button(int b, bool down) {
	power_boost();
	static double last;
	static Win *last_w;
	if (down) { tip_hide(true); ui_tip_dismiss(); }
	if (down && ui_menu_active() && !ui_menu_hit(mouse_x, mouse_y)) { // clic a cote : le menu se ferme, rien d'autre
		Win *o = ui_menu_owner();
		bool here = o && win_at(mouse_x, mouse_y) == o;
		ui_menu_dismiss();
		if (!o) wm_zones_drop(Z_ITEM); // menu de la barre ou du bureau : son voile part avec lui
		// dans un panneau (Demarrer...), comme dans sa fenetre : le clic ne fait que fermer
		if (!b && (here || (!o && pop && mouse_y < H - BAR && shell_hit(mouse_x, mouse_y)))) return;
	}
	if (down && !shell_hit(mouse_x, mouse_y)) shell_preview_drop();
	if (way_held()) { way_button(b, down); return; }
	if (down) { // application tierce : le clic est pour elle
		Win *w = win_at(mouse_x, mouse_y);
		if (w && w->ext && !edge_at(w, mouse_x, mouse_y)) {
			if (w != wm_top()) raise_win(w);
			if (pop) shell_open(POP_NONE);
		}
		if (way_button(b, down)) return;
	}
	if (b) { // clic droit : la fenetre si c'est dedans, sinon le menu du bureau, de la barre ou du titre
		if (!down || ui_menu_hit(mouse_x, mouse_y)) return;
		update_hot();
		if (shell_hit(mouse_x, mouse_y)) {
			if (!hot.w && (hot.id || mouse_y >= H - BAR)) shell_context(hot.id ? hot.id : -1, hot.arg, mouse_x, mouse_y);
			return;
		}
		if (pop) shell_open(POP_NONE);
		Win *w = win_at(mouse_x, mouse_y);
		if (!w) { bool d = hot.id == Z_DESK && !hot.w; shell_context(d ? Z_DESK : 0, d ? hot.arg : 0, mouse_x, mouse_y); return; }
		if (edge_at(w, mouse_x, mouse_y)) return;
		if (w != wm_top()) raise_win(w);
		if (hot.id && hot.w == w && ui_field_at(w, hot.r, hot.id, hot.arg)) { // le champ prend le clavier, puis son menu
			Zone z = {hot.r, hot.id, hot.arg};
			activate(w, z.id, z.arg);
			ui_field_menu(w, z.r, z.id, z.arg, mouse_x, mouse_y);
			damage_win(w);
			return;
		}
		if (inside(content(w), mouse_x, mouse_y)) { if (w->app->mouse) { w->app->mouse(w, mouse_x, mouse_y, MS_RIGHT); damage_win(w); } }
		else if (!w->bare && !w->full) shell_context_win(w, mouse_x, mouse_y);
		return;
	}
	if (down) {
		update_hot();
		down_l = true;
		Win *w = win_at(mouse_x, mouse_y);
		if (pop && !shell_hit(mouse_x, mouse_y)) shell_open(POP_NONE);
		memcpy(&pressed, &hot, sizeof hot);
		if (hot.id) wm_damage(hot.r);
		if (!w) {
			if (!hot.w && (!hot.id || hot.id == Z_DESK) && mouse_y < H - BAR && !wm_full()) { surface_press(hot.id ? hot.arg : -1); pressed.id = 0; }
			else surface_blur();
			return;
		}
		surface_blur();
		if (w != wm_top()) raise_win(w);
		if (hot.id == UI_PAGE) { w->scroll = iclamp(w->scroll + hot.arg, 0, w->scroll_max); pressed.id = 0; damage_win(w); return; }
		if (hot.id == UI_SCROLL) { drag.mode = D_SCROLL; drag.w = w; drag.oy = mouse_y; drag.edge = hot.arg; drag.start.y = w->scroll; pressed.id = 0; return; }
		if (w->focus >= 0) { w->focus = -1; damage_win(w); }
		int e = edge_at(w, mouse_x, mouse_y);
		if (e) { drag.mode = D_SIZE; drag.w = w; drag.edge = e; drag.ox = mouse_x; drag.oy = mouse_y; drag.start = w->r; pressed.id = 0; return; }
		if (hot.id && hot.w == w && ui_field_at(w, hot.r, hot.id, hot.arg)) { // champ : le clic agit tout de suite
			ui_field_down(w, hot.r, hot.id, hot.arg, mouse_x, held_mods() & M_SHIFT);
			drag.mode = D_TEXT; drag.w = w; pressed.id = 0;
			activate(w, hot.id, hot.arg);
			damage_win(w);
			return;
		}
		if (in_body(w) && w->app->mouse) { grab = w; w->app->mouse(w, mouse_x, mouse_y, MS_DOWN); return; }
		if (hot.id || mouse_y >= w->r.y + TITLE) return;
		if (last_w == w && now() - last < 0.4) { last = 0; toggle_max(w); return; }
		last = now(); last_w = w;
		drag.mode = D_MOVE; drag.w = w; drag.snap = rect(0, 0, 0, 0);
		drag.ox = mouse_x - w->r.x; drag.oy = mouse_y - w->r.y;
		drag.start = rect(mouse_x, mouse_y, 0, 0);
		return;
	}
	down_l = false;
	if (surface_release()) return;
	if (grab) { Win *w = grab; grab = NULL; w->app->mouse(w, mouse_x, mouse_y, MS_UP); return; }
	if (drag.mode) {
		if (drag.mode == D_MOVE && !empty(drag.snap)) {
			bool full = same(drag.snap, work_area());
			wm_damage(drag.snap);
			Rect keep = drag.w->r;
			place(drag.w, drag.snap, full);
			if (full) drag.w->restore = rect(keep.x, 60, keep.w, keep.h);
		}
		if (drag.mode == D_SCROLL) damage_win(drag.w);
		drag.mode = D_NONE;
		update_hot();
		return;
	}
	if (pressed.id) wm_damage(pressed.r);
	update_hot();
	if (pressed.id && hot.id == pressed.id && hot.arg == pressed.arg && hot.w == pressed.w) activate(pressed.w, pressed.id, pressed.arg);
	memset(&pressed, 0, sizeof pressed);
}
void wm_wheel(int d) {
	power_boost();
	Win *w = win_at(mouse_x, mouse_y);
	if (ui_menu_active()) return;
	if (!w) { if (shell_hit(mouse_x, mouse_y)) shell_wheel(d); return; }
	if (w->ext && way_axis(d, false)) return;
	if (w->app->wheel) w->app->wheel(w, d);
	else w->scroll = iclamp(w->scroll - d * 60, 0, w->scroll_max);
	wm_damage(w->r);
}

void wm_wheel_fine(int d) { // pave tactile : au pixel pres
	power_boost();
	static int rest;
	Win *w = win_at(mouse_x, mouse_y);
	if (ui_menu_active()) return;
	if (!w && shell_hit(mouse_x, mouse_y)) { rest += d; int n = rest / 120; rest %= 120; if (n) shell_wheel(n); return; }
	if (!w || (w->ext && way_axis(d, true))) return;
	rest += d;
	if (w->app->wheel) { int n = rest / 120; rest %= 120; if (!n) return; w->app->wheel(w, n); }
	else { int n = rest / 2; rest %= 2; w->scroll = iclamp(w->scroll - n, 0, w->scroll_max); }
	wm_damage(w->r);
}

void wm_key(Key k, bool down) {
	power_boost();
	bool super = k.sym == XKB_KEY_Super_L || k.sym == XKB_KEY_Super_R;
	if (!down) {
		way_key(k.code, false);
		if (super && super_alone) shell_start(false);
		if (k.code == 56) shell_tab_done();
		return;
	}
	tip_hide(true);
	shell_preview_drop();
	if (super) { super_alone = true; return; }
	super_alone = false;
	if (k.code >= 113 && k.code <= 115) { shell_volume(k.code == 113 ? 0 : k.code == 114 ? -5 : 5); return; }
	if (k.sym == XKB_KEY_Print) { capture_start(); return; } // Impr ecran : Outil Capture, comme Windows 11
	Win *w = wm_top();
	if (ui_field_menu_key(&k)) {
		if (k.sym && w && w->app->key) w->app->key(w, k);
		if (w) damage_win(w);
		return;
	}
	bool tab = k.sym == XKB_KEY_Tab || k.sym == XKB_KEY_ISO_Left_Tab;
	if ((k.mods & M_ALT) && tab) {
		if (nopen) shell_tab(k.mods & M_SHIFT ? -1 : 1);
		return;
	}
	if (shell_tabbing()) { shell_tab_key(k); return; }
	if ((k.mods & M_ALT) && k.sym == XKB_KEY_F4) { if (w) close_win(w); return; }
	if ((k.mods & M_SUPER) && (k.mods & M_CTRL)) { // bureaux virtuels, comme sous Windows
		if (k.cp == 'd' || k.cp == 'D' || k.cp == 4) wm_desk_new();
		else if (k.sym == XKB_KEY_F4) wm_desk_del(wm_desk);
		else if (k.sym == XKB_KEY_Left) wm_desk_go(wm_desk - 1);
		else if (k.sym == XKB_KEY_Right) wm_desk_go(wm_desk + 1);
		return;
	}
	if (k.mods & M_SUPER) {
		Rect a = work_area();
		if (tab) shell_taskview();
		else if (k.code >= 2 && k.code <= 10) shell_taskbar_open(k.code - 2); // Win+1 a 9, quel que soit le clavier
		else if ((k.mods & M_SHIFT) && (k.cp == 'm' || k.cp == 'M')) wm_mesure();
		else if (k.cp == 'd' || k.cp == 'D') wm_show_desktop();
		else if (k.cp == 'e') wm_launch(&app_fichiers);
		else if (k.cp == 'i') wm_launch(&app_systeme);
		else if (k.cp == 'r') shell_run();
		else if (k.cp == 't') shell_taskbar_key();
		else if (k.cp == 'v') shell_open(pop == POP_CLIP ? POP_NONE : POP_CLIP);
		else if ((k.mods & M_SHIFT) && (k.cp == 's' || k.cp == 'S')) capture_start();
		else if (k.cp == 's' || k.cp == 'q') shell_start(true);
		else if (k.cp == 'a') shell_open(pop == POP_QUICK ? POP_NONE : POP_QUICK);
		else if (k.cp == 'n') shell_open(pop == POP_CAL ? POP_NONE : POP_CAL);
		else if (k.cp == 'm') { while (wm_top()) wm_minimize(wm_top()); }
		else if (k.cp == 'z') { if (w && !w->full && !w->fixed) shell_snap_open(w); }
		else if (k.cp == 'x') shell_winx();
		else if (!w || w->full || w->fixed) return;
		else if (k.sym == XKB_KEY_Left) wm_place(w, rect(0, 0, W / 2, a.h));
		else if (k.sym == XKB_KEY_Right) wm_place(w, rect(W / 2, 0, W - W / 2, a.h));
		else { // comme Windows : depuis une moitie, haut et bas donnent un quart
			bool half = !w->max && w->r.y == 0 && w->r.h == a.h && (w->r.x == 0 || w->r.x == W / 2) && (w->r.w == W / 2 || w->r.w == W - W / 2);
			if (k.sym == XKB_KEY_Up) { if (half) wm_place(w, rect(w->r.x, 0, w->r.w, a.h / 2)); else if (!w->max) toggle_max(w); }
			else if (k.sym == XKB_KEY_Down) { if (half) wm_place(w, rect(w->r.x, a.h / 2, w->r.w, a.h - a.h / 2)); else if (w->max) toggle_max(w); else wm_minimize(w); }
		}
		return;
	}
	if ((k.mods & M_CTRL) && (k.mods & M_SHIFT) && k.sym == XKB_KEY_Escape) { wm_launch(&app_suivi); return; }
	if ((k.mods & M_CTRL) && k.sym == XKB_KEY_Escape) { shell_start(false); return; }
	if (shell_wants_keys()) { shell_key(k); return; }
	if (!w) return;
	if (w->app->key && w->app->key(w, k)) return;
	if (tab && w->nzones) {
		w->focus = (imax(w->focus, k.mods & M_SHIFT ? 0 : -1) + (k.mods & M_SHIFT ? w->nzones - 1 : 1)) % w->nzones;
	} else if ((k.sym == XKB_KEY_Return || k.sym == XKB_KEY_space) && w->focus >= 0 && w->focus < w->nzones) {
		Zone z = w->zones[w->focus];
		activate(w, z.id, z.arg);
	} else if (k.sym == XKB_KEY_Page_Down) w->scroll = imin(w->scroll + 300, w->scroll_max);
	else if (k.sym == XKB_KEY_Page_Up) w->scroll = imax(w->scroll - 300, 0);
	else return;
	if (w->open) damage_win(w);
}

// --- vie du bureau -------------------------------------------------------------------
void wm_init(void) {
	for (int i = 0; i < NAPPS; i++) wins[i].app = apps[i];
	mouse_x = W / 2; mouse_y = H / 2;
	plat_cursor_move(mouse_x, mouse_y);
	surface_load(false); // les icones des la premiere image
	wm_damage_all();
}
void wm_resized(void) {
	way_resized();
	nshell = 0; memset(&hot, 0, sizeof hot);
	for (int i = 0; i < nopen; i++) {
		Win *w = order[i];
		if (w->max) { w->r = w->full ? rect(0, 0, W, H) : work_area(); continue; }
		w->r.w = imin(w->r.w, W); w->r.h = imin(w->r.h, H - BAR);
		w->r.x = iclamp(w->r.x, 0, W - w->r.w); w->r.y = iclamp(w->r.y, 0, H - BAR - w->r.h);
	}
	wm_motion(mouse_x, mouse_y);
	wm_damage_all();
}
void wm_tick(void) {
	shell_tick();
	for (int i = 0; i < nopen; i++) if (!order[i]->min && order[i]->app->tick) order[i]->app->tick(order[i]);
}
void wm_readable(const struct pollfd *p, int n) {
	for (int k = 0; k < n; k++) {
		if (!p[k].revents) continue;
		for (int i = 0; i < nopen; i++) {
			const App *a = order[i]->app;
			if (a->fd && a->readable && a->fd() == p[k].fd) { a->readable(); break; }
		}
		if (p[k].fd == ops_fd()) ops_readable(); // operation du Bureau, Explorateur ferme
	}
}
int wm_poll_fds(struct pollfd *p, int max) {
	int n = 0;
	for (int i = 0; i < nopen && n < max; i++) {
		int fd = order[i]->app->fd ? order[i]->app->fd() : -1;
		if (fd >= 0) p[n++] = (struct pollfd){fd, POLLIN, 0};
	}
	int ops = ops_fd(), j = 0; // sans fenetre de l'Explorateur, sa progression et ses questions aussi
	while (j < n && p[j].fd != ops) j++;
	if (ops >= 0 && j == n && n < max) p[n++] = (struct pollfd){ops, POLLIN, 0};
	return n;
}
