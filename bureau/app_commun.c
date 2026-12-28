// Menu contextuel (facon Windows 11), info-bulle et dialogue de confirmation.
#include "app_commun.h"
#include <xkbcommon/xkbcommon-keysyms.h>

#define ITEM 32
#define SEP 9
#define TOPH 40

// Couleurs des surfaces flottantes (WinUI, en gris).
static Color c_menu(void) { return theme_light ? 0xfff9f9f9 : 0xff2c2c2c; }
static Color c_edge(void) { return theme_light ? 0x1c000000 : 0x40000000; }
static Color c_line(void) { return theme_light ? 0x14000000 : 0x16ffffff; }
static Color c_hover(void) { return theme_light ? 0x0c000000 : 0x11ffffff; }
static Color c_dim(void) { return theme_light ? 0xff5f5f5f : 0xffc5c5c5; }
static Color c_off(void) { return theme_light ? 0xff8a8a8a : 0xff777777; }
static void floating(Rect r, int rad) {
	shadow(r, rad, 16, T.shadow);
	fill_round(r, rad, C_ALL, c_menu());
	stroke_round(r, rad, c_edge());
	if (!theme_light) stroke_round(inset(r, 1), rad - 1, 0x10ffffff);
}

void menu_open(Menu *m, int x, int y) { *m = (Menu){.on = true, .x = x, .y = y, .hi = -1, .open = -1, .hover = -1}; }

// Libelles courants : leur icone et leur raccourci, sans que chaque application les redonne.
static const struct { const char *label, *keys; short icon; } known[] = {
	{"Ouvrir", NULL, I_OPEN + 1}, {"Couper", "Ctrl+X", I_CUT + 1}, {"Copier", "Ctrl+C", I_COPY + 1}, {"Coller", "Ctrl+V", I_PASTE + 1},
	{"Renommer", "F2", I_RENAME + 1}, {"Mettre à la corbeille", "Suppr", I_TRASH + 1}, {"Supprimer définitivement", "Maj+Suppr", I_CLOSE + 1},
	{"Supprimer", NULL, I_TRASH + 1}, {"Vider la corbeille", NULL, I_TRASH + 1}, {"Restaurer", NULL, I_RESTOREF + 1},
	{"Annuler", "Ctrl+Z", I_RESTOREF + 1}, {"Rétablir", "Ctrl+Y", I_REDO + 1}, {"Tout sélectionner", "Ctrl+A", I_SELALL + 1},
	{"Actualiser", "F5", I_RESTART + 1}, {"Nouveau dossier", "Ctrl+Maj+N", I_NEWDIR + 1}, {"Nouveau fichier", NULL, I_NEWFILE + 1},
	{"Propriétés", NULL, I_PROPS + 1}, {"Ouvrir avec le Bloc-notes", NULL, I_EDIT + 1}, {"Ouvrir avec Firefox", NULL, I_GLOBE + 1},
	{"Ouvrir avec VS Code", NULL, I_CODE + 1}, {"Ouvrir dans le Terminal", NULL, I_TERM + 1}, {"Ouvrir le Terminal ici", NULL, I_TERM + 1},
	{"Extraire tout", NULL, I_ARCHIVE + 1}, {"Compresser en ZIP", NULL, I_ARCHIVE + 1}, {"Afficher les fichiers cachés", NULL, I_EYE + 1},
	{"Masquer les fichiers cachés", NULL, I_EYE + 1}, {"Arrêter", NULL, I_POWER + 1}, {"Redémarrer", NULL, I_RESTART + 1},
	{"Voir le journal", NULL, I_LOG + 1}, {"Ouvrir une console", NULL, I_TERM + 1}, {"Créer un conteneur", NULL, I_ADD + 1},
	{"Supprimer l'image", NULL, I_TRASH + 1}, {"Copier le PID", NULL, I_COPY + 1},
};
static MenuItem *push(Menu *m, const char *label, int cmd, bool en) {
	if (m->n >= MENU_MAX) return NULL;
	MenuItem *i = &m->it[m->n++];
	*i = (MenuItem){.label = label, .cmd = cmd, .en = en, .parent = m->level};
	return i;
}
static MenuItem *last(Menu *m) { return m->n ? &m->it[m->n - 1] : NULL; }
static const char *before_tab(const char *s, size_t n) { // le debut d'un libelle, garde une fois pour toutes
	static char *kept[256];
	int i = 0;
	for (; i < 256 && kept[i]; i++) if (strlen(kept[i]) == n && !memcmp(kept[i], s, n)) return kept[i];
	return i < 256 ? kept[i] = strndup(s, n) : s;
}
void menu_add(Menu *m, const char *label, int cmd, bool en) {
	const char *tab = label ? strchr(label, '\t') : NULL; // « nom<tab>raccourci »
	if (tab) label = before_tab(label, tab - label);
	MenuItem *i = push(m, label, cmd, en);
	if (!i || !label) return;
	for (size_t k = 0; k < sizeof known / sizeof *known; k++)
		if (!strcmp(label, known[k].label)) { i->icon = known[k].icon; i->keys = known[k].keys; break; }
	if (tab) i->keys = tab + 1;
}
void menu_icon(Menu *m, enum Icon i) { if (last(m)) last(m)->icon = i + 1; }
void menu_keys(Menu *m, const char *keys) { if (last(m)) last(m)->keys = keys; }
void menu_check(Menu *m, bool on) { if (last(m) && on) { last(m)->flags |= MI_CHECK; last(m)->icon = 0; } }
void menu_select(Menu *m, bool on) { if (last(m) && on) { last(m)->flags |= MI_SEL; m->hi = m->n - 1; } }
void menu_sub(Menu *m, const char *label, bool en) {
	MenuItem *i = push(m, label, 0, en);
	if (!i) return;
	i->flags |= MI_SUB;
	m->level = m->n;
}
void menu_end(Menu *m) { if (m->level) m->level = m->it[m->level - 1].parent; }
void menu_top(Menu *m, enum Icon icon, const char *tip, int cmd, bool en) {
	MenuItem *i = push(m, tip, cmd, en);
	if (i) { i->flags |= MI_TOP; i->icon = icon + 1; i->parent = 0; }
}
// Couper, Copier et Renommer ou corbeille dans le meme menu : ils montent dans la rangee d'icones, comme dans l'Explorateur.
static void promote(Menu *m) {
	static const char *const up[] = {"Couper", "Copier", "Coller", "Renommer", "Mettre à la corbeille"};
	int at[5] = {-1, -1, -1, -1, -1};
	for (int i = 0; i < m->n; i++) {
		if (m->it[i].flags & MI_TOP) return;
		if (m->it[i].label && !m->it[i].parent) for (int k = 0; k < 5; k++) if (!strcmp(m->it[i].label, up[k])) at[k] = i;
	}
	if (at[0] < 0 || at[1] < 0 || (at[3] < 0 && at[4] < 0)) return;
	for (int k = 0; k < 5; k++) if (at[k] >= 0) m->it[at[k]].flags |= MI_TOP;
}

// --- mise en place -----------------------------------------------------------------------------
static struct { Menu *m; int zone; Win *owner; Rect shown; Rect panel[4]; int npanel; } over;
static struct { Rect anchor, r; char s[96]; double at; bool shown; } tip;
static Rect redo;
// Sous-menu demande par la souris : ouvert apres un court delai, sauf si elle file vers celui qui est ouvert.
#define SUB_DELAY 0.2
static struct { bool on; int open, x, y; double at; } later;
static bool heading(int x, int y) { // la souris, depuis (later.x, later.y), reste dans le triangle vers le sous-menu
	Menu *m = over.m;
	if (m->open < 0 || over.npanel < 2 || (x == later.x && y == later.y)) return false;
	Rect s = over.panel[over.npanel - 1];
	int ex = s.x > later.x ? s.x : s.x + s.w, y0 = s.y - 8, y1 = s.y + s.h + 8;
	long a = (long)(ex - later.x) * (y - later.y) - (long)(y0 - later.y) * (x - later.x);
	long b = (long)(ex - x) * (y1 - y) - (long)(y0 - y) * (ex - x);
	long c = (long)(later.x - ex) * (y - y1) - (long)(later.y - y1) * (x - ex);
	return (a >= 0 && b >= 0 && c >= 0) || (a <= 0 && b <= 0 && c <= 0);
}
void ui_redraw(Rect r) { redo = unite(redo, r); }

static bool in_level(const MenuItem *i, int parent) { return i->parent == parent && !(i->flags & MI_TOP); }
static bool is_row(const Menu *m, int parent, int i) { // separateurs en trop (debut, fin, doubles) : ignores
	if (!in_level(&m->it[i], parent)) return false;
	if (m->it[i].label) return true;
	int before = 0, after = 0;
	for (int k = i - 1; k >= 0 && !before; k--) if (in_level(&m->it[k], parent)) before = m->it[k].label ? 1 : -1;
	for (int k = i + 1; k < m->n && !after; k++) if (in_level(&m->it[k], parent) && m->it[k].label) after = 1;
	return before == 1 && after == 1;
}
static int tops(const Menu *m, int parent) { int n = 0; for (int i = 0; i < m->n && !parent; i++) n += !!(m->it[i].flags & MI_TOP); return n; }
static bool iconed(const Menu *m, int parent) {
	for (int i = 0; i < m->n; i++) if (in_level(&m->it[i], parent) && (m->it[i].icon || m->it[i].flags & MI_CHECK)) return true;
	return false;
}
// Taille d'un panneau ; la hauteur des lignes se resserre seulement si l'ecran ne suffit pas.
static void measure(const Menu *m, int parent, int room, int *w, int *h, int *item) {
	int lw = 0, kw = 0, rows = 0, rest = 8, t = tops(m, parent);
	for (int i = 0; i < m->n; i++) {
		if (!is_row(m, parent, i)) continue;
		const MenuItem *e = &m->it[i];
		if (!e->label) { rest += SEP; continue; }
		rows++;
		lw = imax(lw, text_w(F_REG, 14, e->label));
		if (e->keys) kw = imax(kw, text_w(F_REG, 12, e->keys));
		if (e->flags & MI_SUB) kw = imax(kw, 12);
	}
	*w = imax(parent ? 160 : imax(m->minw, m->minw ? 0 : 200), 8 + (iconed(m, parent) ? 40 : 11) + lw + (kw ? kw + 32 : 16) + 11);
	if (t) { *w = imax(*w, 8 + t * 44); rest += TOPH + (rows ? SEP : 0); }
	*item = imax(20, imin(ITEM, rows ? (room - rest) / rows : ITEM));
	*h = rest + rows * *item;
}
// Rectangles de chaque entree d'un panneau (vide si elle n'y est pas).
static void place(const Menu *m, int parent, Rect p, int item, Rect *out) {
	int t = tops(m, parent), y = p.y + 4, x = p.x + 4;
	for (int i = 0; i < m->n; i++) {
		if (parent || !(m->it[i].flags & MI_TOP)) continue;
		int cw = imin(48, (p.w - 8) / t);
		out[i] = rect(x, y, cw, TOPH);
		x += cw;
	}
	if (t) y += TOPH + SEP;
	for (int i = 0; i < m->n; i++) {
		if (!is_row(m, parent, i)) continue;
		int h = m->it[i].label ? item : SEP;
		out[i] = rect(p.x + 4, y, p.w - 8, h);
		y += h;
	}
}
// Les panneaux ouverts (racine puis sous-menus), tous dans l'ecran.
static int layout(const Menu *m, Rect *panel, int *parents, Rect *rows) {
	int chain[3], depth = 0, n = 0;
	for (int i = m->open; i >= 0 && depth < 3; i = m->it[i].parent - 1) chain[depth++] = i;
	memset(rows, 0, MENU_MAX * sizeof *rows);
	Rect screen = rect(0, 0, W, m->y > H - BAR ? H : H - BAR);
	for (int l = 0; l <= depth; l++) {
		int parent = l ? chain[depth - l] + 1 : 0, w, h, item, x, y;
		measure(m, parent, screen.h - 8, &w, &h, &item);
		if (!l) {
			x = m->x; y = m->y;
			if (x + w > screen.w - 4) x = m->x - w;
			if (y + h > screen.h - 4) y = m->y - m->lift - h; // vers le haut, comme Windows
		} else {
			Rect from = rows[parent - 1], p = panel[l - 1];
			x = p.x + p.w - 3; y = from.y - 4;
			if (x + w > screen.w - 4) x = p.x - w + 3;
		}
		x = iclamp(x, 4, imax(4, screen.w - 4 - w)); y = iclamp(y, 4, imax(4, screen.h - 4 - h));
		panel[n] = rect(x, y, w, h); parents[n] = parent;
		place(m, parent, panel[n], item, rows);
		n++;
	}
	return n;
}
static Rect bounds_of(const Rect *panel, int n) {
	Rect r = {0};
	for (int i = 0; i < n; i++) r = unite(r, inset(panel[i], -24));
	return r;
}

void menu_draw(Menu *m, Rect b, int zone) {
	if (!m->on) return;
	ui_zone(b, zone, -1);
	promote(m);
	Rect rows[MENU_MAX];
	int parents[4];
	over.m = m; over.zone = zone; over.owner = wm_drawing();
	over.npanel = layout(m, over.panel, parents, rows);
	Rect r = bounds_of(over.panel, over.npanel);
	if (!same(r, over.shown)) { ui_redraw(unite(r, over.shown)); over.shown = r; }
}
static void draw_item(const Menu *m, int i, Rect r, bool hot, bool icons) {
	const MenuItem *e = &m->it[i];
	Color fg = e->en ? T.text : c_off(), sub = e->en ? c_dim() : c_off();
	if (hot && e->en) fill_round(r, 4, C_ALL, c_hover());
	if (e->flags & MI_SEL) {
		fill_round(r, 4, C_ALL, c_hover());
		fill_round(rect(r.x, r.y + r.h / 2 - 8, 3, 16), 1, C_ALL, T.accent);
	}
	if (e->flags & MI_CHECK) icon(I_CHECK, r.x + 20, r.y + r.h / 2, 16, fg);
	else if (e->icon) icon(e->icon - 1, r.x + 20, r.y + r.h / 2, 16, fg);
	int left = icons ? 40 : 11, right = r.w - 11;
	if (e->flags & MI_SUB) { icon(I_RIGHT, r.x + r.w - 15, r.y + r.h / 2, 12, sub); right -= 20; }
	else if (e->keys) {
		int kw = text_w(F_REG, 12, e->keys);
		text(rect(r.x + right - kw, r.y, kw, r.h), LEFT, F_REG, 12, sub, e->keys);
		right -= kw + 16;
	}
	text(rect(r.x + left, r.y, right - left, r.h), LEFT, F_REG, 14, fg, e->label);
}
static void draw_menu_over(void) {
	Menu *m = over.m;
	Rect rows[MENU_MAX], panel[4];
	int parents[4], n = layout(m, panel, parents, rows), hot = -1;
	for (int l = 0; l < n; l++) { // les zones d'abord : le survol decide de ce qui se dessine
		ui_zone(panel[l], over.zone, -2);
		for (int i = 0; i < m->n; i++) {
			if (empty(rows[i]) || m->it[i].parent != parents[l] || (l && m->it[i].flags & MI_TOP) || !m->it[i].label) continue;
			if (ui_zone(rows[i], over.zone, i)) hot = i;
		}
	}
	if (hot != m->hover) { // la souris a change d'entree
		m->hover = hot;
		if (hot >= 0) {
			m->hi = hot;
			int open = m->it[hot].flags & MI_SUB && m->it[hot].en ? hot : m->it[hot].parent - 1;
			if (open == m->open) later.on = false;
			else if (!later.on || later.open != open) later = (typeof(later)){true, open, mouse_x, mouse_y, now() + SUB_DELAY};
		} else m->hi = -1, later.on = false;
		ui_redraw(over.shown);
	}
	for (int l = 0; l < n; l++) {
		Rect p = panel[l];
		floating(p, 8);
		bool icons = iconed(m, parents[l]), any_top = false;
		for (int i = 0; i < m->n; i++) {
			const MenuItem *e = &m->it[i];
			if (empty(rows[i]) || e->parent != parents[l] || (l && e->flags & MI_TOP)) continue;
			Rect r = rows[i];
			bool on = i == m->hi;
			for (int k = m->open; k >= 0; k = m->it[k].parent - 1) on |= k == i;
			if (e->flags & MI_TOP) {
				any_top = true;
				if (on && e->en) fill_round(inset(r, 2), 4, C_ALL, c_hover());
				icon(e->icon - 1, r.x + r.w / 2, r.y + r.h / 2, 18, e->en ? T.text : c_off());
				if (i == hot) ui_tip(r, e->label);
			} else if (!e->label) fill(rect(p.x + 1, r.y + 4, p.w - 2, 1), c_line());
			else draw_item(m, i, r, on, icons);
		}
		if (any_top) {
			bool below = false;
			for (int i = 0; i < m->n; i++) below |= !empty(rows[i]) && in_level(&m->it[i], 0) && !parents[l];
			if (below) fill(rect(p.x + 1, p.y + 4 + TOPH + 4, p.w - 2, 1), c_line());
		}
	}
}

int menu_pick(Menu *m, int arg) {
	if (arg == -2) return 0; // marge ou separateur : le menu reste
	if (arg >= 0 && arg < m->n) {
		MenuItem *e = &m->it[arg];
		if (!e->en) return 0;
		if (e->flags & MI_SUB) { m->open = arg; later.on = false; ui_redraw(over.shown); return 0; }
		m->on = false;
		ui_redraw(over.shown);
		return e->cmd;
	}
	m->on = false;
	ui_redraw(over.shown);
	return 0;
}
// Entrees actives d'un niveau, dans l'ordre de l'ecran (rangee d'icones d'abord).
static int order_of(const Menu *m, int parent, int *out) {
	int n = 0;
	for (int i = 0; i < m->n && !parent; i++) if (m->it[i].flags & MI_TOP && m->it[i].en) out[n++] = i;
	for (int i = 0; i < m->n; i++) if (in_level(&m->it[i], parent) && m->it[i].label && m->it[i].en) out[n++] = i;
	return n;
}
static void enter_sub(Menu *m, int i) {
	int o[MENU_MAX];
	m->open = i;
	m->hi = order_of(m, i + 1, o) ? o[0] : i;
}
int menu_key(Menu *m, Key k) {
	if (!m->on) return 0;
	promote(m);
	int o[MENU_MAX], parent = m->hi >= 0 ? m->it[m->hi].parent : m->open + 1, n = order_of(m, parent, o), at = -1;
	for (int i = 0; i < n; i++) if (o[i] == m->hi) at = i;
	bool top = m->hi >= 0 && m->it[m->hi].flags & MI_TOP;
	ui_redraw(over.shown);
	ui_tip_dismiss();
	later.on = false;
	if (k.sym == XKB_KEY_Escape || (k.sym == XKB_KEY_Left && !top)) {
		if (parent) { m->hi = parent - 1; m->open = m->it[parent - 1].parent - 1; }
		else if (k.sym == XKB_KEY_Escape) m->on = false;
	} else if (k.sym == XKB_KEY_Menu || k.sym == XKB_KEY_F10) m->on = false;
	else if (top && (k.sym == XKB_KEY_Left || k.sym == XKB_KEY_Right)) {
		int t = tops(m, 0);
		for (int s = 1; s <= n; s++) {
			int i = o[(at + (k.sym == XKB_KEY_Left ? n - s : s)) % n];
			if (m->it[i].flags & MI_TOP && t) { m->hi = i; break; }
		}
	} else if (n && (k.sym == XKB_KEY_Down || k.sym == XKB_KEY_Up)) {
		int v[MENU_MAX], nv = 0, here = -1; // la rangee d'icones ne compte que pour un cran
		bool row = false;
		for (int i = 0; i < n; i++) {
			bool t = m->it[o[i]].flags & MI_TOP;
			if (t && (row || (top && o[i] != m->hi))) continue;
			row |= t;
			if (o[i] == m->hi) here = nv;
			v[nv++] = o[i];
		}
		int d = k.sym == XKB_KEY_Down ? 1 : nv - 1;
		m->hi = v[here < 0 ? k.sym == XKB_KEY_Down ? 0 : nv - 1 : (here + d) % nv];
		m->open = m->it[m->hi].parent - 1;
	} else if (n && (k.sym == XKB_KEY_Home || k.sym == XKB_KEY_End)) m->hi = o[k.sym == XKB_KEY_Home ? 0 : n - 1];
	else if (k.sym == XKB_KEY_Right) { if (at >= 0 && m->it[m->hi].flags & MI_SUB) enter_sub(m, m->hi); }
	else if ((k.sym == XKB_KEY_Return || k.sym == XKB_KEY_KP_Enter || k.sym == XKB_KEY_space) && at >= 0) {
		if (m->it[m->hi].flags & MI_SUB) enter_sub(m, m->hi);
		else return menu_pick(m, m->hi) ?: -1;
	} else if (k.cp > 32) { // la premiere lettre mene a l'entree
		uint32_t c = lower_sym(k.cp);
		for (int s = 1; s <= n; s++) {
			int i = o[(imax(at, -1) + s) % n];
			const char *l = m->it[i].label;
			if (lower_sym(utf8_next(&l)) == c) { m->hi = i; break; }
		}
	}
	return -1;
}

// --- par-dessus tout : le menu et l'info-bulle -------------------------------------------------
bool ui_menu_active(void) { return over.m && over.m->on; }
Win *ui_menu_owner(void) { return over.owner; }
bool ui_menu_hit(int x, int y) {
	if (!ui_menu_active()) return false;
	for (int i = 0; i < over.npanel; i++) if (inside(over.panel[i], x, y)) return true;
	return false;
}
void ui_menu_dismiss(void) {
	if (!over.m) return;
	over.m->on = false;
	ui_redraw(over.owner ? unite(over.shown, over.owner->r) : over.shown);
}
void ui_tip_dismiss(void) {
	if (tip.shown) ui_redraw(inset(tip.r, -12));
	tip.s[0] = 0; tip.shown = false;
}
void ui_forget(const Win *w) { if (over.m && over.owner == w) ui_menu_dismiss(); ui_tip_dismiss(); ui_field_forget(); }
void ui_over_show(Menu *m, int zone, Win *owner) {
	Rect rows[MENU_MAX];
	int parents[4];
	promote(m);
	over.m = m; over.zone = zone; over.owner = owner;
	over.npanel = layout(m, over.panel, parents, rows);
	over.shown = bounds_of(over.panel, over.npanel);
	later.on = false;
	ui_redraw(over.shown);
}
static int ms_to(double at) { return imax(0, (int)((at - now()) * 1000) + 1); }
int ui_over_timeout(void) { // rien a attendre : -1, le bureau dort
	int t = -1;
	if (later.on && ui_menu_active()) t = ms_to(later.at);
	if (tip.s[0] && !tip.shown) { int u = ms_to(tip.at + 0.5); if (t < 0 || u < t) t = u; }
	return t;
}
void ui_tip(Rect anchor, const char *s) {
	if (!s || !*s || !inside(anchor, mouse_x, mouse_y) || (same(anchor, tip.anchor) && !strcmp(s, tip.s))) return;
	ui_tip_dismiss();
	tip.anchor = anchor; tip.at = now();
	snprintf(tip.s, sizeof tip.s, "%s", s);
	int w = text_w(F_REG, 12, s) + 18, h = 28, y = anchor.y - h - 6;
	if (y < 4) y = anchor.y + anchor.h + 6;
	tip.r = rect(iclamp(anchor.x + (anchor.w - w) / 2, 4, imax(4, W - w - 4)), y, w, h);
}
bool ui_over_tick(void) {
	bool busy = false;
	if (over.m && !over.m->on) { ui_redraw(over.shown); over.m = NULL; over.npanel = 0; over.shown = rect(0, 0, 0, 0); later.on = false; ui_tip_dismiss(); }
	if (later.on && over.m && now() >= later.at) {
		if (heading(mouse_x, mouse_y)) later.x = mouse_x, later.y = mouse_y, later.at = now() + SUB_DELAY; // elle y va encore
		else { later.on = false; over.m->open = later.open; ui_redraw(over.shown); }
	}
	if (tip.s[0]) {
		if (!inside(tip.anchor, mouse_x, mouse_y)) ui_tip_dismiss();
		else if (!tip.shown && now() - tip.at >= 0.5) ui_redraw(inset(tip.r, -12));
	}
	if (!empty(redo)) { wm_damage(redo); redo = rect(0, 0, 0, 0); busy = true; }
	return busy;
}
void ui_over_draw(void) {
	if (ui_menu_active()) draw_menu_over();
	if (tip.s[0] && now() - tip.at >= 0.5 && inside(tip.anchor, mouse_x, mouse_y)) {
		shadow(tip.r, 4, 8, T.shadow);
		fill_round(tip.r, 4, C_ALL, c_menu());
		stroke_round(tip.r, 4, c_edge());
		text(tip.r, CENTER, F_REG, 12, T.text, tip.s);
		tip.shown = true;
	}
}

// --- dialogue de confirmation (ContentDialog) ---------------------------------------------------
void ask_open(Ask *a, int kind, const char *title, const char *body, const char *ok, bool danger) {
	*a = (Ask){.on = true, .kind = kind, .ok = ok, .danger = danger, .hi = A_OK};
	snprintf(a->title, sizeof a->title, "%s", title);
	snprintf(a->body, sizeof a->body, "%s", body);
}
void ask_draw(Ask *a, Rect b, int zone) {
	if (!a->on) return;
	ui_zone(b, zone, A_NONE);
	fill(b, theme_light ? 0x4d000000 : 0x73000000);
	int w = imin(448, b.w - 24), tw = w - 48;
	int th = ui_wrap(rect(0, 0, tw, 0), F_BOLD, 20, 28, 0, a->title), bh = ui_wrap(rect(0, 0, tw, 0), F_REG, 14, 20, 0, a->body);
	int h = 24 + th + 12 + bh + 24 + 80;
	Rect r = rect(b.x + (b.w - w) / 2, b.y + imax(4, (b.h - h) / 2), w, imin(h, b.h - 8));
	shadow(r, 8, 32, T.shadow);
	fill_round(r, 8, C_ALL, theme_light ? 0xffffffff : 0xff2b2b2b);
	Rect old = gfx_clip(rect(r.x, r.y, r.w, r.h - 80));
	ui_wrap(rect(r.x + 24, r.y + 22, tw, th), F_BOLD, 20, 28, T.text, a->title);
	ui_wrap(rect(r.x + 24, r.y + 22 + th + 12, tw, bh), F_REG, 14, 20, T.text, a->body);
	gfx_unclip(old);
	int by = r.y + r.h - 80;
	fill_round(rect(r.x, by, r.w, 80), 8, C_BL | C_BR, theme_light ? 0xfff3f3f3 : 0xff202020);
	fill(rect(r.x, by, r.w, 1), c_line());
	stroke_round(r, 8, theme_light ? 0x30000000 : 0x30ffffff);
	// comme sous Windows : action, autre, puis Annuler, a parts egales
	const char *labels[] = {a->ok, a->alt, a->kind < 0 ? NULL : "Annuler"};
	static const int code[] = {A_OK, A_ALT, A_CANCEL};
	int n = !!labels[0] + !!labels[1] + !!labels[2], cols = imax(2, n), bw = (tw - (cols - 1) * 8) / cols, x = r.x + 24 + (cols - n) * (bw + 8);
	for (int i = 0; i < 3; i++) {
		if (!labels[i]) continue;
		Rect k = rect(x, by + 24, bw, BTN_H);
		ui_button_r(k, labels[i], code[i] == A_OK ? a->danger ? B_DANGER : B_PRIMARY : B_NORMAL, true, zone, code[i]);
		if (a->kbd && a->hi == code[i]) ui_focus_ring(k);
		x += bw + 8;
	}
}
int ask_pick(Ask *a, int arg) {
	if (arg != A_NONE) a->on = false;
	return arg;
}
int ask_key(Ask *a, Key k) {
	if (k.sym == XKB_KEY_Escape) return ask_pick(a, A_CANCEL);
	if (k.sym == XKB_KEY_Return || k.sym == XKB_KEY_KP_Enter) return ask_pick(a, a->hi);
	bool back = k.sym == XKB_KEY_Left || k.sym == XKB_KEY_ISO_Left_Tab || (k.sym == XKB_KEY_Tab && k.mods & M_SHIFT);
	if (back || k.sym == XKB_KEY_Tab || k.sym == XKB_KEY_Right) { // ordre a l'ecran : action, autre, Annuler
		int o[3], n = 0, at = 0;
		o[n++] = A_OK;
		if (a->alt) o[n++] = A_ALT;
		if (a->kind >= 0) o[n++] = A_CANCEL;
		for (int i = 0; i < n; i++) if (o[i] == a->hi) at = i;
		if (a->kbd) a->hi = o[(at + (back ? n - 1 : 1)) % n];
		a->kbd = true;
	}
	return A_NONE;
}
