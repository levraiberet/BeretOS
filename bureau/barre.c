// Barre des taches, apercus des fenetres, listes de raccourcis, Alt+Tab et vue des taches (Win+Tab).
#include "shell_int.h"
#include "gel.h"
#include <sys/stat.h>
#include <time.h>

// --- les boutons : les epingles d'abord, puis les autres fenetres ouvertes, groupees par application -------------
static Task tasks[MAXPIN + NSLOT];
static int ntask;
static int tbf = -1; // bouton tenu par le clavier (Win+T)
static int start_x;
int bar_start_x(void) { return start_x; }

static bool here(const Win *w) { return w && w->desk == wm_desk; }
static void build(void) {
	const App *pin[MAXPIN];
	int np = pin_apps(PIN_BAR, pin);
	Rect keep[MAXPIN + NSLOT];
	const App *was[MAXPIN + NSLOT];
	int nw = ntask;
	for (int i = 0; i < ntask; i++) { keep[i] = tasks[i].r; was[i] = tasks[i].app; }
	ntask = 0;
	for (int i = 0; i < np; i++) tasks[ntask++] = (Task){.app = pin[i], .pin = true};
	for (int i = 0; i < NSLOT; i++) {
		Win *w = wm_slot(i);
		if (!here(w)) continue;
		Task *t = NULL;
		for (int k = 0; k < ntask && !t; k++) {
			if (tasks[k].pin && wm_matches(tasks[k].app, w)) t = &tasks[k];
			else if (!tasks[k].pin && w->app->group && tasks[k].app == w->app->group) t = &tasks[k];
			else if (!tasks[k].pin && *wm_id(w) && tasks[k].n && !strcmp(wm_id(tasks[k].win[0]), wm_id(w))) t = &tasks[k];
		}
		if (!t) {
			const App *a = w->app;
			for (int k = 0, n = app_count(); k < n; k++) if (wm_matches(app_at(k), w)) { a = app_at(k); break; }
			tasks[ntask] = (Task){.app = a};
			t = &tasks[ntask++];
		}
		if (t->n < TASKW) t->win[t->n++] = w;
	}
	for (int i = 0; i < ntask && i < nw; i++) if (was[i] == tasks[i].app) tasks[i].r = keep[i];
}
Rect shell_task_rect(const Win *w) {
	for (int i = 0; i < ntask; i++) for (int k = 0; k < tasks[i].n; k++) if (tasks[i].win[k] == w && tasks[i].r.w) return tasks[i].r;
	return rect(W / 2 - 22, H - BAR, 44, BAR);
}
static bool active_task(const Task *t) {
	for (int k = 0; k < t->n; k++) if (t->win[k] == wm_top()) return pop != POP_MENU;
	return false;
}
static const char *task_name(const Task *t) { return !t->pin && t->n == 1 ? t->win[0]->app->name : t->app->name; }

static bool back(Rect r, bool on, int id, int arg) { // fond d'un bouton de la barre
	bool h = ui_zone(r, id, arg);
	if (h || on) { fill_round(r, 4, C_ALL, ui_pressed(r, id, arg) ? T.soft : T.hover); stroke_round(r, 4, T.edge); }
	return h;
}
static void focus_ring(Rect r, int i) { if (tbf == i) { stroke_round(r, 5, T.accent); stroke_round(inset(r, 1), 4, T.accent); } }
static void task_view_glyph(int cx, int cy, Color c) { // deux fenetres l'une sur l'autre
	fill_round(rect(cx - 9, cy - 9, 13, 13), 3, C_ALL, (c & 0xffffff) | 0x60000000);
	fill_round(rect(cx - 3, cy - 3, 13, 13), 3, C_ALL, c);
}
static void bell_count(int x, int y, int n) {
	char b[8];
	snprintf(b, sizeof b, "%d", imin(n, 9));
	ring(x, y, 8, 0, T.accent);
	text(rect(x - 8, y - 8, 16, 16), CENTER, F_BOLD, 11, T.on_accent, b);
}

void bar_draw(void) {
	int y = H - BAR, iy = y + 4, ih = BAR - 8;
	Rect bar = rect(0, y, W, BAR);
	glass(bar, 0, 0);
	fill(rect(0, y, W, 1), T.edge);
	build();

	// a droite : reseau et son (reglages rapides), heure (calendrier et notifications), coin du bureau
	time_t t = time(NULL);
	struct tm tm;
	localtime_r(&t, &tm);
	char a[32], b[32];
	strftime(a, sizeof a, "%H:%M", &tm);
	strftime(b, sizeof b, "%d/%m/%Y", &tm);
	Rect corner = rect(W - 8, y, 8, BAR);
	if (ui_zone(corner, Z_DESKTOP, 0)) { fill(corner, T.hover); fill(rect(corner.x, y + 12, 1, BAR - 24), T.dim); }
	int un = notes_unseen(), dnd = notes_dnd();
	int extra = un || dnd ? 24 : 0;
	Rect k = rect(corner.x - 90 - extra, iy, 86 + extra, ih);
	back(k, pop == POP_CAL, Z_CLOCK, 0);
	text(rect(k.x, k.y + 3, 78, 17), RIGHT, F_REG, 12, T.text, a);
	text(rect(k.x, k.y + 20, 78, 17), RIGHT, F_REG, 12, T.text, b);
	if (un) bell_count(k.x + k.w - 14, y + BAR / 2, un);
	else if (dnd) icon(I_MOON, k.x + k.w - 14, y + BAR / 2, 14, T.dim);
	Rect q = rect(k.x - 64 - 2, iy, 64, ih);
	back(q, pop == POP_QUICK, Z_TRAY, 0);
	icon(sys.online && !sys.wifi[0] ? I_NET : I_WIFI, q.x + 20, y + BAR / 2, 16, sys.online ? T.text : T.warn);
	icon(sound_on() && !sound_mute && sound_volume ? I_SOUND : I_MUTE, q.x + 44, y + BAR / 2, 16, sound_on() ? T.text : T.dim);
	int right = q.x - 8;

	// a gauche, comme le bouton meteo : la temperature, et ce qui ne va pas
	int left = 8;
	float c = sys_last(S_TEMP);
	bool bad = sys.health[0] && strcmp(sys.health, "ok") && strncmp(sys.health, "sain", 4);
	if (c > 0) {
		Color tc = c >= 75 ? T.warn : T.text;
		int w = bad && W >= 1600 ? 260 : W >= 1280 ? 122 : 74;
		Rect tr = rect(8, iy, w, ih);
		back(tr, false, Z_TEMP, 0);
		icon(I_TEMP, tr.x + 16, y + BAR / 2, 20, tc);
		char deg[16];
		snprintf(deg, sizeof deg, "%.0f °C", c);
		if (w > 74) {
			text(rect(tr.x + 32, tr.y + 3, w - 36, 17), LEFT, F_REG, 12, tc, deg);
			text(rect(tr.x + 32, tr.y + 20, w - 36, 17), LEFT, F_REG, 12, bad ? T.warn : T.dim, bad ? sys.health : "Processeur");
		} else text(rect(tr.x + 30, tr.y, w - 32, ih), LEFT, F_REG, 12, tc, deg);
		left = tr.x + tr.w + 8;
	}

	// au centre : Demarrer, la recherche, la vue des taches, les applications
	int search = BAR_FIELD ? 188 : 44;
	int pitch = 44, fixed = 44 + search + 44, avail = right - left - fixed;
	if (ntask * pitch > avail) pitch = imax(22, avail / imax(1, ntask));
	int total = fixed + ntask * pitch;
	int x = imax(left, imin((W - total) / 2, right - total));

	Rect st = rect(x + 2, iy, 40, ih);
	start_x = st.x;
	back(st, pop == POP_MENU && !start_searching(), Z_START, 0);
	if (!picture("beret", st.x + 20, y + BAR / 2, 28)) icon(I_START, st.x + 20, y + BAR / 2, 24, T.accent);
	focus_ring(st, 0);
	x += 44;
	Rect se = rect(x + 2, iy + 4, search - 4, 32);
	if (search > 44) {
		bool h = ui_zone(se, Z_SEARCHBOX, 0);
		fill_round(se, 16, C_ALL, h || (pop == POP_MENU && start_searching()) ? T.hover : T.field);
		stroke_round(se, 16, T.edge);
		icon(I_SEARCH, se.x + 20, y + BAR / 2, 16, T.text);
		if (start_in_bar()) start_bar_field(se); // la saisie et le curseur sont ici
		else text(rect(se.x + 36, se.y, se.w - 44, se.h), LEFT, F_REG, 14, T.dim, "Rechercher");
	} else {
		se = rect(x + 2, iy, 40, ih);
		back(se, pop == POP_MENU && start_searching(), Z_SEARCHBOX, 0);
		icon(I_SEARCH, se.x + 20, y + BAR / 2, 22, T.text);
	}
	focus_ring(se, 1);
	x += search;
	Rect tv = rect(x + 2, iy, 40, ih);
	back(tv, pop == POP_TASKVIEW, Z_TASKVIEW, 0);
	task_view_glyph(tv.x + 20, y + BAR / 2, T.text);
	focus_ring(tv, 2);
	x += 44;

	for (int i = 0; i < ntask; i++, x += pitch) {
		Task *tk = &tasks[i];
		Rect bt = rect(x + 2, iy, pitch - 4, ih);
		tk->r = bt;
		bool down = ui_pressed(bt, Z_TASK, i), act = active_task(tk);
		if (back(bt, act, Z_TASK, i) && tk->n) gel_wake(tk->win[0]); // survolee : son application se reveille
		if (tk->n > 1) fill_round(rect(bt.x + bt.w - 3, bt.y + 3, 3, ih - 6), 1, C_ALL, T.line); // plusieurs fenetres empilees
		int size = bt.w >= 32 ? 24 : 16;
		app_pic(tk->n && !tk->pin ? tk->win[0]->app : tk->app, bt.x + bt.w / 2, bt.y + 19 + down, size);
		focus_ring(bt, 3 + i);
		if (!tk->n) continue;
		int lw = act ? 16 : 6; // trait : ouverte ; long et clair : au premier plan
		fill_round(rect(bt.x + (bt.w - lw) / 2, bt.y + bt.h - 3, lw, 3), 1, C_ALL, act ? T.accent : T.dim);
	}
	if (tbf > 2 + ntask) tbf = 2 + ntask;
}

void bar_tip(void) { // nom de ce qui est sous la souris dans la barre
	Rect r;
	int id, arg;
	const char *s = NULL;
	char date[64];
	if (tbf >= 0 && !pop) {
		if (tbf >= 3 && tbf - 3 < ntask) { s = task_name(&tasks[tbf - 3]); r = tasks[tbf - 3].r; }
		else return;
	} else {
		if (pop || !wm_hot(&r, &id, &arg)) return;
		if (id == Z_START) s = "Démarrer";
		else if (id == Z_SEARCHBOX) s = "Rechercher";
		else if (id == Z_TASKVIEW) s = "Vue des tâches";
		else if (id == Z_TEMP) s = "Température du processeur";
		else if (id == Z_TRAY) s = sys.wifi[0] ? sys.wifi : sys.online ? "Connecté par câble" : "Pas d'Internet";
		else if (id == Z_DESKTOP) s = "Afficher le bureau";
		else if (id == Z_CLOCK) {
			static const char *const days[] = {"dimanche", "lundi", "mardi", "mercredi", "jeudi", "vendredi", "samedi"};
			static const char *const months[] = {"janvier", "février", "mars", "avril", "mai", "juin", "juillet", "août", "septembre", "octobre", "novembre", "décembre"};
			time_t t = time(NULL);
			struct tm tm;
			localtime_r(&t, &tm);
			snprintf(date, sizeof date, "%s %d %s %d", days[tm.tm_wday], tm.tm_mday, months[tm.tm_mon], tm.tm_year + 1900);
			s = date;
		} else if (id == Z_TASK && arg < ntask && !tasks[arg].n) s = tasks[arg].app->name;
	}
	if (!s) return;
	int w = imin(text_w(F_REG, 12, s) + 24, 420);
	Rect t = rect(iclamp(r.x + r.w / 2 - w / 2, 6, W - w - 6), H - BAR - 38, w, 30);
	panel(t, 4, 12);
	text(inset(t, 4), CENTER, F_REG, 12, T.text, s);
}

// --- apercus au survol : une vignette par fenetre de l'application ---------------------------------------------
typedef struct { uint32_t *px; int w, h; } Thumb;
#define PV 5
#define PVW 216
#define PVH 168
static struct { Win *w[PV]; Thumb t[PV]; int n; Rect from; double at; bool shown; } pv;

static Rect preview_rect(void) {
	int w = pv.n * PVW + 12, h = PVH + 12;
	return rect(iclamp(pv.from.x + pv.from.w / 2 - w / 2, 8, imax(8, W - w - 8)), H - BAR - 12 - h, w, h);
}
static void preview_damage(void) { if (pv.n) wm_damage(inset(preview_rect(), -SHADOW - 8)); }
void shell_preview_drop(void) {
	if (!pv.n) return;
	if (pv.shown) preview_damage();
	for (int i = 0; i < PV; i++) free(pv.t[i].px);
	memset(&pv, 0, sizeof pv);
}
static void preview_show(void) {
	for (int i = 0; i < pv.n; i++) if (!pv.t[i].px) pv.t[i].px = wm_thumb(pv.w[i], PVW - 16, PVH - 48, &pv.t[i].w, &pv.t[i].h);
	pv.shown = true;
	preview_damage();
}
static void preview_set(const Task *t, double at) {
	shell_preview_drop();
	pv.n = imin(t->n, imin(PV, (W - 28) / PVW));
	for (int i = 0; i < pv.n; i++) pv.w[i] = t->win[i];
	pv.from = t->r; pv.at = at;
}
static void draw_thumb(const Thumb *t, Rect box) {
	if (!t->px) return;
	int x = box.x + (box.w - t->w) / 2, y = box.y + (box.h - t->h) / 2;
	blit(t->px, t->w, t->h, x, y, false);
	stroke_round(rect(x - 1, y - 1, t->w + 2, t->h + 2), 2, T.edge);
}
// Une vignette : icone, titre, croix au survol, image de la fenetre. Sert a l'apercu, a Alt+Tab et a la vue des taches.
static void card(Rect c, const Win *w, const Thumb *t, bool selected, int id, int idx, int xid) {
	bool h = ui_zone(c, id, idx);
	Rect x = rect(c.x + c.w - 34, c.y + 4, 30, 28);
	bool hx = ui_zone(x, xid, idx);
	if (h || hx) fill_round(c, 6, C_ALL, T.hover);
	if (selected) { stroke_round(c, 8, T.text); stroke_round(inset(c, 1), 7, T.text); }
	app_pic(w->app, c.x + 18, c.y + 18, 16);
	text(rect(c.x + 32, c.y + 4, c.w - (h || hx ? 70 : 40), 28), LEFT, F_REG, 12, T.text, w->app->name);
	if (h || hx) close_mark(x, hx);
	draw_thumb(t, rect(c.x + 8, c.y + 36, c.w - 16, c.h - 44));
}
void preview_draw(void) {
	if (!pv.shown) return;
	Rect r = preview_rect();
	panel(r, 8, SHADOW);
	ui_zone(r, Z_PREVIEW, -1);
	for (int i = 0; i < pv.n; i++) card(rect(r.x + 6 + i * PVW + 2, r.y + 6, PVW - 4, PVH), pv.w[i], &pv.t[i], false, Z_PREVIEW, i, Z_PVCLOSE);
}
bool bar_hit(int x, int y) {
	if (!pv.shown) return false;
	Rect r = preview_rect();
	r.h = H - BAR - r.y; // le passage entre la case et l'apercu en fait partie
	return inside(r, x, y);
}
void bar_hover(int id, int arg) {
	Task *t = id == Z_TASK && !pop && !shell_tabbing() && !shell_menu_open() && arg < ntask && tasks[arg].n ? &tasks[arg] : NULL;
	if (t) {
		if (pv.n && pv.w[0] == t->win[0]) return;
		preview_set(t, now() - (pv.shown ? 1 : 0)); // d'une application a l'autre, l'apercu suit sans attendre
		return;
	}
	if (!pv.n || id == Z_PREVIEW || id == Z_PVCLOSE) return;
	if (!pv.shown || !bar_hit(mouse_x, mouse_y)) shell_preview_drop();
}

// --- Alt+Tab : toutes les fenetres du bureau courant, en vignettes, sur plusieurs rangees ------------------------
static Win *tabw[NSLOT];
static Thumb tabt[NSLOT];
static int ntab, tab_sel = -1, tab_cols, tab_cw, tab_ch;
bool shell_tabbing(void) { return tab_sel >= 0; }
static Rect tab_rect(void) {
	int rows = (ntab + tab_cols - 1) / tab_cols, w = tab_cols * tab_cw + 24, h = rows * tab_ch + 24;
	return rect((W - w) / 2, (H - BAR - h) / 2, w, h);
}
static Rect tab_cell(int i) {
	Rect r = tab_rect();
	int row = i / tab_cols, in = imin(tab_cols, ntab - row * tab_cols); // la derniere rangee est centree
	return rect(r.x + 12 + (tab_cols - in) * tab_cw / 2 + i % tab_cols * tab_cw + 4, r.y + 12 + row * tab_ch + 4, tab_cw - 8, tab_ch - 8);
}
static void tab_damage(void) { wm_damage(inset(tab_rect(), -SHADOW - 8)); }
static void thumbs_free(Thumb *t) { for (int i = 0; i < NSLOT; i++) { free(t[i].px); t[i] = (Thumb){0}; } }
static void tab_fit(void) { // la plus grande taille qui montre tout
	static const int sizes[][2] = {{248, 196}, {208, 164}, {168, 136}, {128, 112}};
	for (int s = 0; s < 4; s++) {
		tab_cw = sizes[s][0]; tab_ch = sizes[s][1];
		tab_cols = iclamp((W - 64) / tab_cw, 1, imax(1, ntab));
		if ((ntab + tab_cols - 1) / tab_cols * tab_ch <= H - BAR - 64) break;
	}
}
void shell_tab(int step) {
	if (tab_sel >= 0) { tab_damage(); tab_sel = (tab_sel + step + ntab) % ntab; tab_damage(); return; }
	Win *top = wm_top(), *m = wm_last_min();
	ntab = 0;
	for (int i = nopen - 1; i >= 0; i--) if (here(order[i])) tabw[ntab++] = order[i];
	if (!ntab) return;
	shell_menu_close();
	shell_open(POP_NONE);
	shell_preview_drop();
	// le dessus de la pile est reduit : on reprend la derniere reduite, sinon la fenetre d'avant
	tab_sel = ntab > 1 && tabw[0] == top ? step > 0 ? 1 : ntab - 1 : 0;
	if (m && tabw[0] != top) for (int i = 0; i < ntab; i++) if (tabw[i] == m) tab_sel = i;
	tab_fit();
	for (int i = 0; i < ntab; i++) tabt[i].px = wm_thumb(tabw[i], tab_cw - 24, tab_ch - 52, &tabt[i].w, &tabt[i].h);
	tab_damage();
}
static void tab_cancel(void) {
	if (tab_sel < 0) return;
	tab_damage();
	tab_sel = -1;
	thumbs_free(tabt);
}
bool shell_tab_done(void) {
	if (tab_sel < 0) return false;
	Win *w = tab_sel < ntab ? tabw[tab_sel] : NULL;
	tab_cancel();
	if (w && w->open) { gel_wake(w); wm_show(w); } // seule la fenetre choisie se reveille
	return true;
}
static void tab_drop(int i) { // fenetre partie pendant Alt+Tab
	tab_damage();
	free(tabt[i].px);
	for (int k = i; k < ntab - 1; k++) { tabw[k] = tabw[k + 1]; tabt[k] = tabt[k + 1]; }
	tabt[--ntab] = (Thumb){0};
	if (!ntab) { tab_sel = -1; return; }
	tab_sel = imin(tab_sel, ntab - 1);
	tab_fit();
	tab_damage();
}
void shell_tab_key(Key k) {
	if (k.sym == XKB_KEY_Escape) { tab_cancel(); return; }
	if (k.sym == XKB_KEY_Return || k.sym == XKB_KEY_KP_Enter) { shell_tab_done(); return; }
	int step = k.sym == XKB_KEY_Right ? 1 : k.sym == XKB_KEY_Left ? -1 : k.sym == XKB_KEY_Down ? tab_cols : k.sym == XKB_KEY_Up ? -tab_cols : 0;
	if (k.sym == XKB_KEY_Delete && tabw[tab_sel]->open) { wm_request_close(tabw[tab_sel]); return; }
	if (step) shell_tab(iclamp(tab_sel + step, 0, ntab - 1) - tab_sel);
}
void tab_draw(void) {
	if (tab_sel < 0) return;
	panel(tab_rect(), 8, SHADOW);
	for (int i = 0; i < ntab; i++) card(tab_cell(i), tabw[i], &tabt[i], i == tab_sel, Z_ALTTAB, i, Z_ALTTABX);
}

// --- vue des taches : les fenetres du bureau courant, et les bureaux virtuels en bas -----------------------------
#define STRIP 168
static Win *vieww[NSLOT];
static Thumb viewt[NSLOT];
static int nview, vsel, vcols, vcw, vch; // vsel : fenetre ; a partir de nview, les bureaux puis "Nouveau bureau"
void view_refresh(void) {
	thumbs_free(viewt);
	nview = 0;
	for (int i = nopen - 1; i >= 0; i--) if (here(order[i])) vieww[nview++] = order[i];
	int n = imax(1, nview), aw = W - 96, ah = H - BAR - STRIP - 64;
	vcols = 1;
	int best = 0;
	for (int c = 1; c <= n; c++) { // le nombre de colonnes qui donne les plus grandes vignettes
		int w = aw / c, h = ah / ((n + c - 1) / c), s = imin(imin(w, 360), imin(h, 250) * 3 / 2);
		if (s >= best) { best = s; vcols = c; vcw = imin(w, 360); vch = imin(h, 250); }
	}
	for (int i = 0; i < nview; i++) viewt[i].px = wm_thumb(vieww[i], vcw - 28, vch - 56, &viewt[i].w, &viewt[i].h);
	vsel = iclamp(vsel, 0, imax(0, nview - 1));
	if (!nview) vsel = wm_desk;
	wm_damage_all();
}
void view_open(void) { vsel = 0; view_refresh(); }
void view_close(void) { thumbs_free(viewt); nview = 0; wm_damage_all(); }
static Rect view_cell(int i) {
	int rows = (nview + vcols - 1) / vcols, row = i / vcols, in = imin(vcols, nview - row * vcols);
	int y = (H - BAR - STRIP - rows * vch) / 2;
	return rect((W - in * vcw) / 2 + i % vcols * vcw + 6, y + row * vch + 6, vcw - 12, vch - 12);
}
void view_draw(void) {
	Rect all = rect(0, 0, W, H - BAR);
	glass(all, 0, 0);
	fill(all, theme_light ? 0x40000000 : 0x70000000);
	ui_zone(all, Z_NONE, 0);
	if (!nview) text(rect(0, 0, W, H - BAR - STRIP), CENTER, F_REG, 16, T.text, "Aucune fenêtre sur ce bureau");
	for (int i = 0; i < nview; i++) {
		Rect c = view_cell(i);
		panel(c, 8, 16);
		card(c, vieww[i], &viewt[i], i == vsel, Z_TV, i, Z_TVX);
	}
	int n = wm_ndesk + (wm_ndesk < NDESK), cw = imin(176, (W - 32) / n), x = (W - n * cw) / 2, y = H - BAR - STRIP;
	Rect strip = rect(0, y, W, STRIP);
	glass(strip, 0, 0);
	fill(rect(0, y, W, 1), T.edge);
	for (int i = 0; i < n; i++) {
		Rect c = rect(x + i * cw + 6, y + 16, cw - 12, STRIP - 32);
		bool add = i == wm_ndesk, h = ui_zone(c, add ? Z_DESKNEW : Z_DESKSEL, i);
		Rect x_ = rect(c.x + c.w - 30, c.y + 26, 28, 26);
		bool hx = !add && wm_ndesk > 1 && ui_zone(x_, Z_DESKDEL, i);
		if (h || hx) fill_round(c, 6, C_ALL, T.hover);
		if (vsel == nview + i) { stroke_round(c, 6, T.text); stroke_round(inset(c, 1), 5, T.text); }
		char name[32];
		if (add) snprintf(name, sizeof name, "Nouveau bureau");
		else snprintf(name, sizeof name, "Bureau %d", i + 1);
		text(rect(c.x + 6, c.y + 2, c.w - 12, 24), CENTER, i == wm_desk ? F_BOLD : F_REG, 12, T.text, name);
		Rect p = rect(c.x + 8, c.y + 28, c.w - 16, c.h - 36);
		if (add) {
			fill_round(p, 6, C_ALL, T.soft);
			fill(rect(p.x + p.w / 2 - 9, p.y + p.h / 2, 19, 1), T.text);
			fill(rect(p.x + p.w / 2, p.y + p.h / 2 - 9, 1, 19), T.text);
		} else {
			wall_mini(p);
			int k = 0; // les icones de ses fenetres
			for (int s = 0; s < nopen && k < 4; s++) if (order[s]->desk == i) app_pic(order[s]->app, p.x + 16 + k++ * 28, p.y + p.h - 18, 24);
			if (i == wm_desk) fill_round(rect(c.x + c.w / 2 - 12, c.y + c.h - 4, 24, 3), 1, C_ALL, T.accent);
		}
		if (h || hx) { if (!add && wm_ndesk > 1) close_mark(x_, hx); }
	}
}
void view_key(Key k) {
	int nd = wm_ndesk + (wm_ndesk < NDESK), total = nview + nd;
	bool tab = k.sym == XKB_KEY_Tab || k.sym == XKB_KEY_ISO_Left_Tab;
	if (tab) vsel = (vsel + ((k.mods & M_SHIFT) ? total - 1 : 1)) % total;
	else if (k.sym == XKB_KEY_Right) vsel = (vsel + 1) % total;
	else if (k.sym == XKB_KEY_Left) vsel = (vsel + total - 1) % total;
	else if (k.sym == XKB_KEY_Down) vsel = vsel >= nview ? vsel : vsel + vcols < nview ? vsel + vcols : nview + wm_desk;
	else if (k.sym == XKB_KEY_Up) vsel = vsel >= nview ? imax(0, nview - 1) : imax(0, vsel - vcols);
	else if (k.sym == XKB_KEY_Return || k.sym == XKB_KEY_KP_Enter || k.sym == XKB_KEY_space) {
		if (vsel < nview) bar_action(Z_TV, vsel);
		else bar_action(vsel - nview == wm_ndesk ? Z_DESKNEW : Z_DESKSEL, vsel - nview);
		return;
	} else if (k.sym == XKB_KEY_Delete) {
		if (vsel < nview) bar_action(Z_TVX, vsel);
		else if (vsel - nview < wm_ndesk) bar_action(Z_DESKDEL, vsel - nview);
		return;
	} else if (k.sym == XKB_KEY_Menu || (k.sym == XKB_KEY_F10 && (k.mods & M_SHIFT))) {
		if (vsel < nview) { Rect c = view_cell(vsel); view_context(vsel, c.x + c.w / 2, c.y + 40); }
		return;
	}
	wm_damage_all();
}
void view_context(int i, int x, int y) {
	if (i < 0 || i >= nview) return;
	static char names[NDESK][40];
	ctx_begin(x, y);
	ctx_win = vieww[i]; ctx_app = ctx_win->app;
	if (!ctx_win->fixed) { menu_add(&ctx, "Ancrer à gauche", M_SNAP_L, true); menu_add(&ctx, "Ancrer à droite", M_SNAP_R, true); menu_add(&ctx, NULL, 0, false); }
	menu_sub(&ctx, "Déplacer vers", true);
	for (int d = 0; d < wm_ndesk; d++) {
		snprintf(names[d], sizeof names[d], "Bureau %d", d + 1);
		menu_add(&ctx, names[d], M_DESK0 + d, d != wm_desk);
	}
	menu_add(&ctx, "Nouveau bureau", M_NEWDESK, wm_ndesk < NDESK);
	menu_end(&ctx);
	menu_add(&ctx, NULL, 0, false);
	menu_add(&ctx, "Fermer", M_CLOSE, true);
	menu_icon(&ctx, I_CLOSE);
	ctx_show();
}

bool bar_animate(void) {
	if (!pv.n || pv.shown) return false;
	if (now() - pv.at >= 0.4) preview_show(); // l'apercu attend un instant, comme sous Windows
	return true;
}
void bar_forget(const Win *w) {
	for (int i = 0; i < ntask; i++) for (int k = 0; k < tasks[i].n; k++) if (tasks[i].win[k] == w) {
		memmove(tasks[i].win + k, tasks[i].win + k + 1, (tasks[i].n - 1 - k) * sizeof *tasks[i].win);
		tasks[i].n--; k--;
	}
	for (int i = 0; i < pv.n; i++) if (pv.w[i] == w) { shell_preview_drop(); break; }
	for (int i = 0; tab_sel >= 0 && i < ntab; i++) if (tabw[i] == w) { tab_drop(i); break; }
	for (int i = 0; i < nview; i++) if (vieww[i] == w) {
		free(viewt[i].px);
		for (int k = i; k < nview - 1; k++) { vieww[k] = vieww[k + 1]; viewt[k] = viewt[k + 1]; }
		viewt[--nview] = (Thumb){0};
		vsel = iclamp(vsel, 0, imax(0, nview - 1));
		wm_damage_all();
		break;
	}
}

static void task_activate(int i) {
	if (i < 0 || i >= ntask) return;
	Task t = tasks[i];
	if (!t.n) { shell_preview_drop(); wm_launch(t.app); return; }
	if (t.n > 1) { // plusieurs fenetres : leurs vignettes, a choisir
		preview_set(&t, 0);
		shell_open(POP_NONE);
		preview_show();
		return;
	}
	shell_preview_drop();
	bool front = t.win[0] == wm_top() && pop != POP_MENU;
	if (front) { shell_open(POP_NONE); wm_minimize(t.win[0]); } else wm_show(t.win[0]);
}
void shell_taskbar_open(int i) {
	build();
	if (i >= ntask) return;
	Task *t = &tasks[i];
	if (t->n > 1) { // le meme raccourci passe a la fenetre suivante du groupe
		int at = 0;
		for (int k = 0; k < t->n; k++) if (t->win[k] == wm_top()) at = k + 1;
		wm_show(t->win[at % t->n]);
	} else task_activate(i);
}
bool bar_focused(void) { return tbf >= 0; }
void bar_unfocus(void) { if (tbf >= 0) { tbf = -1; wm_damage(rect(0, H - BAR - 48, W, BAR + 48)); } }
void shell_taskbar_key(void) {
	shell_open(POP_NONE);
	build();
	tbf = tbf < 0 ? (ntask ? 3 : 0) : (tbf + 1) % (3 + ntask);
	wm_damage(rect(0, H - BAR - 48, W, BAR + 48));
}
void bar_key(Key k) {
	int n = 3 + ntask;
	wm_damage(rect(0, H - BAR - 48, W, BAR + 48));
	if (k.sym == XKB_KEY_Escape) tbf = -1;
	else if (k.sym == XKB_KEY_Left) tbf = (tbf + n - 1) % n;
	else if (k.sym == XKB_KEY_Right || k.sym == XKB_KEY_Tab) tbf = (tbf + 1) % n;
	else if (k.sym == XKB_KEY_Home) tbf = 0;
	else if (k.sym == XKB_KEY_End) tbf = n - 1;
	else if (k.sym == XKB_KEY_Up || k.sym == XKB_KEY_Menu || (k.sym == XKB_KEY_F10 && (k.mods & M_SHIFT))) {
		int i = tbf;
		if (i >= 3 && i - 3 < ntask) { tbf = -1; bar_context(Z_TASK, i - 3, tasks[i - 3].r.x + tasks[i - 3].r.w / 2); }
		else if (i == 0) { tbf = -1; shell_winx(); }
	} else if (k.sym == XKB_KEY_Return || k.sym == XKB_KEY_KP_Enter || k.sym == XKB_KEY_space) {
		int i = tbf;
		tbf = -1;
		if (i == 0) shell_start(false);
		else if (i == 1) shell_start(true);
		else if (i == 2) shell_taskview();
		else task_activate(i - 3);
	}
}

// --- clic droit sur une application de la barre : liste de raccourcis --------------------------------------------
static bool ends(const char *s, const char *list) { // l'extension est dans la liste " png jpg "
	const char *d = strrchr(s, '.');
	char e[16];
	if (!d || strlen(d) > 8) return false;
	snprintf(e, sizeof e, " %s ", d + 1);
	for (char *p = e; *p; p++) if (*p >= 'A' && *p <= 'Z') *p += 32;
	return strstr(list, e) != NULL;
}
static int jump_files(const App *a) { // derniers fichiers que cette application sait ouvrir
	static char rec[RECENTS][1024];
	static char label[RECENTS][96];
	int n = fichiers_recents(rec), k = 0;
	const char *want = a == &app_editeur ? " txt md c h py sh json ini conf log csv " : a == &app_visionneuse ? " png jpg jpeg bmp gif " : NULL;
	if (a == &app_fichiers) {
		static const char *const dirs[][2] = {{"Documents", "/data/Documents"}, {"Téléchargements", "/data/Téléchargements"}, {"Images", "/data/Images"}};
		struct stat st;
		for (int i = 0; i < 3; i++) if (!stat(dirs[i][1], &st)) {
			if (!k) menu_add(&ctx, "Fréquents", 0, false);
			snprintf(ctx_paths[k], sizeof ctx_paths[0], "%s", dirs[i][1]);
			menu_add(&ctx, dirs[i][0], M_PATH0 + k++, true);
		}
		return k;
	}
	if (!want) return 0;
	for (int i = 0; i < n && k < 4; i++) {
		if (!ends(rec[i], want)) continue;
		if (!k) menu_add(&ctx, "Récents", 0, false);
		snprintf(ctx_paths[k], sizeof ctx_paths[0], "%s", rec[i]);
		snprintf(label[k], sizeof label[0], "%.90s", strrchr(rec[i], '/') + 1);
		menu_add(&ctx, label[k], M_PATH0 + k, true);
		k++;
	}
	return k;
}
void bar_context(int id, int arg, int x) {
	int y = H - BAR - 6;
	shell_preview_drop();
	if (id == Z_TASK && arg < ntask) {
		Task t = tasks[arg];
		ctx_begin(x, y);
		ctx_app = t.app; ctx_win = t.n ? t.win[0] : NULL;
		if (jump_files(t.app)) menu_add(&ctx, NULL, 0, false);
		bool listed = false;
		for (int i = 0, n = app_count(); i < n && !listed; i++) listed = app_at(i) == t.app;
		if (listed) {
			menu_add(&ctx, t.app->name, M_OPEN, true);
			menu_icon(&ctx, t.app->icon);
			menu_add(&ctx, pinned(PIN_BAR, t.app) ? "Détacher de la barre des tâches" : "Épingler à la barre des tâches", M_PIN_BAR, true);
			menu_icon(&ctx, I_PIN);
		}
		if (t.n) {
			menu_add(&ctx, t.n > 1 ? "Fermer toutes les fenêtres" : "Fermer la fenêtre", t.n > 1 ? M_CLOSEALL : M_CLOSE, true);
			menu_icon(&ctx, I_CLOSE);
		}
		int w = 200; // la liste est centree sur l'icone ; meme largeur que la boite a outils
		for (int i = 0; i < ctx.n; i++) if (ctx.it[i].label) w = imax(w, 75 + text_w(F_REG, 14, ctx.it[i].label));
		ctx.x = imax(4, x - w / 2);
		ctx_show();
		return;
	}
	ctx_begin(x, y);
	menu_add(&ctx, "Gestionnaire des tâches", M_MONITOR, true);
	menu_icon(&ctx, I_MONITOR);
	menu_add(&ctx, "Afficher le bureau", M_DESKTOP, true);
	menu_icon(&ctx, I_SYSTEM);
	menu_add(&ctx, "Paramètres de la barre des tâches", M_PERSO, true);
	menu_icon(&ctx, I_TUNE);
	ctx_show();
}

bool bar_action(int id, int arg) {
	switch (id) {
	case Z_TASK: task_activate(arg); return true;
	case Z_PREVIEW: case Z_PVCLOSE: {
		if (arg < 0 || arg >= pv.n) return true;
		Win *t = pv.w[arg];
		shell_preview_drop();
		if (!t->open) return true;
		gel_wake(t);
		if (id == Z_PVCLOSE) wm_request_close(t); else wm_show(t);
		return true;
	}
	case Z_ALTTAB: if (arg < ntab) { tab_sel = arg; shell_tab_done(); } return true;
	case Z_ALTTABX: if (arg < ntab && tabw[arg]->open) wm_request_close(tabw[arg]); return true;
	case Z_TV: {
		Win *w = arg < nview ? vieww[arg] : NULL;
		shell_open(POP_NONE);
		if (w && w->open) { gel_wake(w); wm_show(w); }
		return true;
	}
	case Z_TVX: if (arg < nview && vieww[arg]->open) wm_request_close(vieww[arg]); return true;
	case Z_DESKSEL:
		if (arg == wm_desk) shell_open(POP_NONE);
		else { wm_desk_go(arg); view_refresh(); vsel = nview ? 0 : wm_desk; }
		return true;
	case Z_DESKNEW: wm_desk_new(); view_refresh(); vsel = wm_desk; return true;
	case Z_DESKDEL: wm_desk_del(arg); view_refresh(); return true;
	}
	return false;
}
