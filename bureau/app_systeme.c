// Parametres, comme sous Windows 11 : volet a gauche (compte, recherche, categories), pages en cartes, fil d'Ariane.
// Chaque ligne agit vraiment ou montre une valeur lue sur la machine. Rien n'est lu fenetre fermee ou cachee.
#include "app_parametres.h"
#include "gel.h"
#include <xkbcommon/xkbcommon-keysyms.h>

#define NAV 264
#define NAV_MIN 64
#define HEAD 64

static const struct { const char *name; int parent; enum Icon icon; } pages[PG_COUNT] = {
	[PG_SYSTEME] = {"Système", -1, I_SYSTEM}, [PG_APPAREILS] = {"Appareils", -1, I_DEVICES}, [PG_RESEAU] = {"Réseau et Internet", -1, I_WIFI},
	[PG_PERSO] = {"Personnalisation", -1, I_PAINT}, [PG_APPLIS] = {"Applications", -1, I_APPS}, [PG_COMPTES] = {"Comptes", -1, I_PERSON},
	[PG_HEURE] = {"Heure et langue", -1, I_CLOCK}, [PG_SECU] = {"Confidentialité et sécurité", -1, I_SHIELD}, [PG_MAJ] = {"Mises à jour", -1, I_SYNC},
	[PG_ECRAN] = {"Écran", PG_SYSTEME, I_SYSTEM}, [PG_SON] = {"Son", PG_SYSTEME, I_SOUND}, [PG_ALIM] = {"Alimentation", PG_SYSTEME, I_POWER},
	[PG_STOCKAGE] = {"Stockage", PG_SYSTEME, I_DISK}, [PG_MULTI] = {"Multitâche", PG_SYSTEME, I_APP}, [PG_APROPOS] = {"Informations système", PG_SYSTEME, I_INFO},
	[PG_WIFI] = {"Wi-Fi", PG_RESEAU, I_WIFI}, [PG_ETHERNET] = {"Ethernet", PG_RESEAU, I_NET}, [PG_INSTALLEES] = {"Applications installées", PG_APPLIS, I_LIST}};

static const struct { const char *label, *words; int page; } found[] = { // ce que la recherche trouve
	{"Résolution et écran", "ecran resolution moniteur affichage", PG_ECRAN}, {"Veille de l'écran", "veille ecran delai", PG_ECRAN},
	{"Volume et sortie audio", "son volume audio muet casque haut-parleur", PG_SON}, {"Mode d'alimentation", "energie performance silencieux alimentation", PG_ALIM},
	{"Voyant de la machine", "voyant led lumiere anneau couleur", PG_ALIM}, {"Redémarrer ou éteindre", "arreter redemarrer eteindre", PG_ALIM}, {"Espace de stockage", "stockage disque espace libre", PG_STOCKAGE},
	{"Applications en pause", "multitache memoire veille applications", PG_MULTI}, {"Informations système", "a propos version processeur memoire materiel", PG_APROPOS},
	{"Clavier, souris, USB", "appareils usb clavier souris peripherique", PG_APPAREILS}, {"Wi-Fi", "wifi reseau sans-fil internet", PG_WIFI},
	{"Ethernet et adresse IP", "ethernet cable ip adresse dns passerelle mac", PG_ETHERNET}, {"Thème clair ou sombre", "theme couleur sombre clair personnalisation", PG_PERSO},
	{"Désinstaller", "applications desinstaller programmes supprimer installees", PG_INSTALLEES}, {"Comptes et accès SSH", "compte utilisateur nom ssh cle", PG_COMPTES},
	{"Disposition du clavier", "clavier azerty qwerty langue", PG_HEURE}, {"Date et heure", "heure date fuseau synchroniser", PG_HEURE},
	{"Confidentialité", "securite ssh recents historique", PG_SECU}, {"Mise à jour de BeretOS", "mise a jour version precedente", PG_MAJ}};
#define NFOUND ((int)(sizeof found / sizeof *found))

static int page;
static unsigned opened_rows;
static char query[40];
static bool searching; // le champ de recherche a le clavier
static int result_sel;

bool p_open(int row) { return opened_rows >> (row & 31) & 1; }
void params_redraw(void) { wm_damage_app(&app_systeme); }
static void enter(int p) {
	if (page == PG_WIFI && p != PG_WIFI) reseau_leave();
	page = p; opened_rows = 0; query[0] = 0; searching = false; result_sel = 0;
	if (p == PG_WIFI) reseau_enter();
	if (p == PG_INSTALLEES) applis_enter();
	pages_enter(p);
}
static void go(Win *w, int p) { w->scroll = 0; enter(p); params_redraw(); }
static Win *self; // la fenetre en cours d'action
void p_go(int p) { if (self) go(self, p); }
static bool asked_page; // params_page avant l'ouverture : la fenetre s'ouvre dessus
void params_page(int p) {
	bool was = wm_of(&app_systeme) != NULL; // deja ouverte, meme reduite
	asked_page = true;
	if (was) { enter(p); params_redraw(); } else page = p;
	wm_launch(&app_systeme);
	asked_page = false;
}

void params_wifi(void) { params_page(PG_WIFI); } // la barre et les notifications ouvrent app_reseau

// --- cartes ------------------------------------------------------------------------------------
bool p_shown(const Page *p, Rect r) { return r.y + r.h > p->view.y && r.y < p->view.y + p->view.h; }
bool p_zone(const Page *p, Rect r, int id, int arg) {
	Rect v = intersect(r, p->view);
	return !empty(v) && ui_zone(v, id, arg);
}
Rect p_card(Page *p, int ic, const char *title, const char *sub, int id, int arg, int chevron) {
	Rect r = rect(p->x, p->y, p->wd, sub && *sub ? 64 : 52);
	p->y += r.h + 4;
	if (!p_shown(p, r)) return r;
	bool hov = id && p_zone(p, r, id, arg);
	fill_round(r, 6, C_ALL, hov ? T.hover : T.raised);
	stroke_round(r, 6, T.edge);
	int x = r.x + 16;
	if (ic >= 0) icon(ic, r.x + 28, r.y + r.h / 2, 20, T.text);
	if (ic != -1) x = r.x + 56; // -2 : la place d'une icone posee par la page
	int w = r.x + r.w - x - (chevron ? 48 : 16);
	if (sub && *sub) {
		text(rect(x, r.y + 12, w, 20), LEFT, F_REG, 14, T.text, title);
		text(rect(x, r.y + 33, w, 18), LEFT, F_REG, 12, T.dim, sub);
	} else text(rect(x, r.y, w, r.h), LEFT, F_REG, 14, T.text, title);
	if (chevron) icon(chevron == 1 ? I_RIGHT : chevron == 2 ? I_DOWN : I_FOLD, r.x + r.w - 24, r.y + r.h / 2, 14, T.dim);
	return r;
}
Rect p_sub(Page *p, const char *label, const char *value) {
	Rect r = rect(p->x, p->y - 4, p->wd, 40);
	p->y += 40;
	if (!p_shown(p, r)) return r;
	fill_round(r, 0, C_ALL, T.raised);
	fill(rect(r.x, r.y, r.w, 1), T.line);
	int lw = imin(230, r.w / 2);
	text(rect(r.x + 56, r.y, lw - 56 + 40, r.h), LEFT, F_REG, 13, T.dim, label);
	if (value) text(rect(r.x + lw + 24, r.y, r.w - lw - 40, r.h), LEFT, F_REG, 13, T.text, value);
	return r;
}
void p_value(Rect c, const char *v) {
	int w = imin(text_w(F_REG, 14, v), c.w * 3 / 5);
	text(rect(c.x + c.w - 16 - w, c.y, w, c.h), RIGHT, F_REG, 14, T.dim, v);
}
void p_title(Page *p, const char *s) {
	text(rect(p->x + 2, p->y + 8, p->wd, 24), LEFT, F_BOLD, 14, T.text, s);
	p->y += 38;
}
void p_note(Page *p, const char *s) {
	text(rect(p->x + 2, p->y, p->wd - 4, 24), LEFT, F_REG, 13, T.dim, s);
	p->y += 30;
}
void p_toggle(Rect c, bool on, int id, int arg) {
	Rect k = rect(c.x + c.w - 16 - 40, c.y + (c.h - 20) / 2, 40, 20);
	ui_zone(rect(k.x - 90, k.y - 6, k.w + 90, k.h + 12), id, arg);
	fill_round(k, 10, C_ALL, on ? T.accent : T.track);
	if (!on) stroke_round(k, 10, T.dim);
	ellipse(k.x + (on ? 30 : 10), k.y + 10, on ? 7 : 6, on ? 7 : 6, on ? T.on_accent : T.dim);
	text(rect(k.x - 100, c.y, 90, c.h), RIGHT, F_REG, 14, T.text, on ? "Activé" : "Désactivé");
}
int p_button(Rect c, int right, const char *label, int style, bool on, int id, int arg) {
	int w = ui_button_w(label);
	ui_button(c.x + c.w - 16 - right - w, c.y + (c.h - BTN_H) / 2, label, style, on, id, arg);
	return right + w + 8;
}
void p_segment(Rect c, const char *const *l, int n, int cur, int id) {
	int total = 6;
	for (int i = 0; i < n; i++) total += text_w(F_BOLD, 14, l[i]) + 24;
	ui_segment(c.x + c.w - 16 - total, c.y + (c.h - 36) / 2, l, n, cur, id);
}

// --- volet de gauche ----------------------------------------------------------------------------
static int matches(int *out) {
	int n = 0;
	for (int i = 0; i < NFOUND && query[0]; i++)
		if (strcasestr(found[i].label, query) || strcasestr(found[i].words, query) || strcasestr(pages[found[i].page].name, query)) out[n++] = i;
	return n;
}
static void draw_nav(Win *w, Rect r, int nw) {
	bool narrow = nw == NAV_MIN;
	int y = r.y + 8;
	fill_round(rect(r.x, r.y, nw, r.h), w->max ? 0 : 8, C_BL, T.panel);
	Rect me = rect(r.x + 8, y - 2, nw - 16, 60);
	if (ui_zone(me, ZP_NAV, PG_COMPTES)) fill_round(me, 5, C_ALL, T.hover);
	ellipse(r.x + (narrow ? 32 : 40), y + 28, narrow ? 18 : 24, narrow ? 18 : 24, T.pick);
	icon(I_PERSON, r.x + (narrow ? 32 : 40), y + 28, narrow ? 20 : 26, T.text);
	if (!narrow) {
		text(rect(r.x + 76, y + 8, nw - 84, 20), LEFT, F_BOLD, 14, T.text, compte);
		text(rect(r.x + 76, y + 29, nw - 84, 18), LEFT, F_REG, 12, T.dim, "Compte local BeretOS");
	}
	y += 66;
	if (!narrow) {
		ui_field(rect(r.x + 16, y, nw - 32, BTN_H), "Rechercher un paramètre", query, searching, ZP_SEARCH, 0);
		icon(I_SEARCH, r.x + nw - 32, y + BTN_H / 2, 14, T.dim);
		y += BTN_H + 8;
	}
	if (query[0] && !narrow) {
		int list[NFOUND], n = matches(list);
		if (!n) text(rect(r.x + 16, y, nw - 32, 32), LEFT, F_REG, 13, T.dim, "Aucun résultat");
		for (int k = 0; k < n && y + 36 <= r.y + r.h; k++, y += 38) {
			Rect b = rect(r.x + 8, y, nw - 16, 36);
			bool h = ui_zone(b, ZP_RESULT, list[k]);
			if (h || k == result_sel) fill_round(b, 5, C_ALL, k == result_sel ? T.soft : T.hover);
			icon(pages[found[list[k]].page].icon, b.x + 18, b.y + 18, 16, T.dim);
			text(rect(b.x + 36, b.y, b.w - 42, 36), LEFT, F_REG, 13, T.text, found[list[k]].label);
		}
		return;
	}
	int top = page;
	while (pages[top].parent >= 0) top = pages[top].parent;
	int step = iclamp((r.y + r.h - 8 - y) / PG_TOP, 30, 40);
	for (int i = 0; i < PG_TOP && y + step <= r.y + r.h; i++, y += step) {
		Rect b = rect(r.x + 8, y, nw - 16, step - 4);
		bool h = ui_zone(b, ZP_NAV, i);
		if (i == top) {
			fill_round(b, 5, C_ALL, T.soft);
			fill_round(rect(b.x, b.y + b.h / 2 - 8, 3, 16), 1, C_ALL, T.accent);
		} else if (h) fill_round(b, 5, C_ALL, T.hover);
		icon(pages[i].icon, b.x + (narrow ? b.w / 2 : 22), b.y + b.h / 2, 18, T.text);
		if (!narrow) text(rect(b.x + 44, b.y, b.w - 48, b.h), LEFT, F_REG, 14, T.text, pages[i].name);
	}
}

// --- page ---------------------------------------------------------------------------------------
static void draw(Win *w, Rect r) {
	int nw = r.w >= 760 ? NAV : NAV_MIN;
	draw_nav(w, r, nw);
	int area = r.w - nw, pad = area > 640 ? 36 : 16, wd = imin(area - 2 * pad, 920);
	int x = r.x + nw + pad;
	// fil d'Ariane : les parents en gris, cliquables
	int chain[3], n = 0;
	for (int p = page; p >= 0 && n < 3; p = pages[p].parent) chain[n++] = p;
	int cx = x;
	for (int i = n - 1; i >= 0; i--) {
		const char *s = pages[chain[i]].name;
		int tw = imin(text_w(F_BOLD, 26, s), r.x + r.w - pad - cx);
		if (tw <= 0) break;
		Rect b = rect(cx, r.y + 14, tw, 40);
		bool h = i && ui_zone(b, ZP_GO, chain[i]);
		text(b, LEFT, F_BOLD, 26, i && !h ? T.dim : T.text, s);
		cx += tw + 8;
		if (i) { icon(I_RIGHT, cx + 8, r.y + 35, 18, T.dim); cx += 24; }
	}
	Rect view = rect(r.x + nw, r.y + HEAD, area, r.h - HEAD);
	Rect old = gfx_clip(view);
	Page p = {w, view, x, wd, view.y + 4 - w->scroll};
	if (page == PG_WIFI) reseau_draw(&p);
	else if (page == PG_INSTALLEES) applis_draw(&p);
	else pages_draw(&p, page);
	ui_scroll(w, view, p.y + w->scroll - view.y + 16);
	gfx_unclip(old);
}
static void action(Win *w, int id, int arg) {
	self = w;
	if (id != ZP_SEARCH) searching = false;
	if (id >= ZP_WIFI) reseau_action(id, arg);
	else if (id == ZP_NAV || id == ZP_GO) go(w, arg);
	else if (id == ZP_RESULT) go(w, found[arg].page);
	else if (id == ZP_SEARCH) searching = true;
	else if (id == ZP_OPEN) opened_rows ^= 1u << (arg & 31);
	else if (id == ZP_UNINSTALL || id == ZP_DROITS || id == ZP_DROIT) applis_action(id, arg);
	else pages_action(w, id, arg);
	params_redraw();
}
static bool key(Win *w, Key k) {
	self = w;
	if (searching || (query[0] && k.sym == XKB_KEY_Escape)) {
		int list[NFOUND], n = matches(list);
		if (k.sym == XKB_KEY_Escape) { query[0] = 0; searching = false; }
		else if (k.sym == XKB_KEY_Return || k.sym == XKB_KEY_KP_Enter) { if (n) go(w, found[list[iclamp(result_sel, 0, n - 1)]].page); }
		else if (k.sym == XKB_KEY_Down || k.sym == XKB_KEY_Up) result_sel = iclamp(result_sel + (k.sym == XKB_KEY_Down ? 1 : -1), 0, imax(0, n - 1));
		else if (field_key(query, sizeof query, k)) result_sel = 0;
		else return false;
		params_redraw();
		return true;
	}
	if (page == PG_WIFI && reseau_key(k)) return true;
	if (pages_key(page, k)) { params_redraw(); return true; }
	if ((k.mods & M_CTRL) && (k.sym == XKB_KEY_f || k.sym == XKB_KEY_F)) searching = true;
	else if (((k.mods & M_ALT) && k.sym == XKB_KEY_Left) || k.sym == XKB_KEY_BackSpace || k.sym == XKB_KEY_Escape) {
		if (pages[page].parent < 0) return false;
		go(w, pages[page].parent);
	} else if (k.sym == XKB_KEY_Up || k.sym == XKB_KEY_Down) w->scroll = iclamp(w->scroll + (k.sym == XKB_KEY_Up ? -60 : 60), 0, w->scroll_max);
	else if (k.cp > 32 && !(k.mods & (M_CTRL | M_ALT | M_SUPER))) { searching = true; field_key(query, sizeof query, k); result_sel = 0; } // on tape : on cherche
	else return false;
	params_redraw();
	return true;
}
static void mouse(Win *w, int x, int y, int what) { // le curseur de volume : glisser
	self = w;
	if (what == MS_DOWN) searching = false;
	if (page == PG_SON) son_mouse(x, y, what);
	wm_damage(w->r);
}
static void opened(Win *w) {
	(void)w;
	int p = asked_page ? page : PG_SYSTEME;
	page = PG_SYSTEME;
	sound_scan();
	enter(p);
}
static void tick(Win *w) {
	if (gel_hidden(w)) return; // recouverte : rien a lire
	pages_tick(page);
	params_redraw();
}
static void closed(Win *w) { (void)w; reseau_leave(); applis_close(); page = PG_SYSTEME; }
const App app_systeme = {.img = "systeme", .name = "Paramètres", .words = "systeme parametres reglages theme clavier son volume energie wifi version a propos mise a jour desinstaller", .icon = I_SYSTEM, .tile = 0xff586b72,
	.w = 1040, .h = 700, .min_w = 520, .min_h = 380, .open = opened, .draw = draw, .action = action, .key = key, .tick = tick, .mouse = mouse, .close = closed};
