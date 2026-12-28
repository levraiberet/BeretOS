// Wi-Fi, page de Parametres : reseaux visibles, connexion, oubli. Tout le travail est fait par la commande wifi.
#include "app_parametres.h"
#include <xkbcommon/xkbcommon-keysyms.h>

enum { ZP_NET = ZP_WIFI, ZP_JOIN, ZP_FORGET, ZP_FIELD, ZP_REFRESH, ZP_SHOW };
enum { J_LIST, J_JOIN, J_FORGET, J_OFF };
#define MAXN 40
#define ROW 52
static struct { int sig; char mark[8], name[132]; } net[MAXN];
static int n, sel = -1;
static char pass[70], note[160], doing[80], target[132];
static bool busy, off, show;
static bool has(int i, char c) { return strchr(net[i].mark, c) != NULL; }
const char *reseau_nom(void) { return sys.wifi[0] ? sys.wifi : NULL; }

static void refresh(void);
static void done(char *out, int status, int what) {
	busy = false; doing[0] = 0;
	size_t l = strlen(out);
	while (l && out[l - 1] == '\n') out[--l] = 0;
	if (status && what != J_OFF) {
		char *last = strrchr(out, '\n');
		snprintf(note, sizeof note, "%s", last ? last + 1 : *out ? out : "Le Wi-Fi ne répond pas.");
		if (what == J_LIST) n = 0;
	} else if (what == J_LIST) {
		n = 0; sel = -1;
		for (char *s = out; *s && n < MAXN;) {
			char *e = s + strcspn(s, "\n"), *m = memchr(s, '\t', e - s), *t = m ? memchr(m + 1, '\t', e - m - 1) : NULL;
			if (t) {
				net[n].sig = atoi(s);
				snprintf(net[n].mark, sizeof net[n].mark, "%.*s", (int)(t - m - 1), m + 1);
				snprintf(net[n].name, sizeof net[n].name, "%.*s", (int)(e - t - 1), t + 1);
				if (!strcmp(net[n].name, target)) sel = n;
				n++;
			}
			s = *e ? e + 1 : e;
		}
	} else if (what == J_OFF) { off = true; n = 0; sel = -1; }
	else { target[0] = 0; pass[0] = 0; refresh(); }
	params_redraw();
}
static void refresh(void) {
	static const char *const c[] = {"wifi", "liste", NULL};
	if (busy) return;
	busy = true; off = false;
	snprintf(doing, sizeof doing, "Recherche des réseaux");
	job_run(c, done, J_LIST);
}
static void join(void) {
	const char *c[] = {"wifi", "joindre", target, NULL};
	if (busy || sel < 0) return;
	if (has(sel, 's') && !has(sel, 'k') && strlen(pass) < 8) { snprintf(note, sizeof note, "La clé a au moins 8 caractères."); return; }
	busy = true; note[0] = 0;
	snprintf(target, sizeof target, "%s", net[sel].name);
	snprintf(doing, sizeof doing, "Connexion à %.60s", target);
	if (*pass) setenv("WIFI_CLE", pass, 1); // par l'environnement : invisible des autres utilisateurs
	job_run(c, done, J_JOIN);
	unsetenv("WIFI_CLE");
}
void reseau_draw(Page *p) {
	Rect h = p_card(p, I_WIFI, "Wi-Fi", busy ? doing : off ? "Coupé" : n ? "Réseaux visibles ci-dessous" : "Aucun réseau visible", 0, 0, 0);
	p_toggle(h, !off, ZP_WIFI_TOGGLE, 0);
	if (note[0]) { text(rect(p->x + 2, p->y, p->wd, 24), LEFT, F_REG, 14, T.warn, note); p->y += 30; }
	if (off) { p_note(p, "Allumez le Wi-Fi pour voir les réseaux."); return; }
	p->y += 6;
	for (int i = 0; i < n; i++) {
		bool on = i == sel;
		int extra = on ? 48 : 0;
		Rect k = rect(p->x, p->y, p->wd, ROW + extra);
		p->y += k.h + 4;
		if (!p_shown(p, k)) continue;
		bool hov = !busy && p_zone(p, rect(k.x, k.y, k.w, ROW), ZP_NET, i);
		fill_round(k, 6, C_ALL, hov && !on ? T.hover : T.raised);
		stroke_round(k, 6, on ? T.dim : T.edge);
		int bars = net[i].sig > -55 ? 4 : net[i].sig > -65 ? 3 : net[i].sig > -75 ? 2 : 1;
		for (int g = 0; g < 4; g++) fill_round(rect(k.x + 18 + g * 6, k.y + 33 - g * 4, 4, 5 + g * 4), 1, C_ALL, g < bars ? T.text : T.line);
		const char *st = has(i, 'c') ? "Connecté" : has(i, 'k') ? "Enregistré" : has(i, 'e') ? "Entreprise" : has(i, 's') ? "Protégé" : "Ouvert";
		text(rect(k.x + 56, k.y, k.w - 180, ROW), LEFT, has(i, 'c') ? F_BOLD : F_REG, 14, T.text, net[i].name);
		text(rect(k.x + k.w - 120, k.y, 104, ROW), RIGHT, F_REG, 13, has(i, 'c') ? T.accent : T.dim, st);
		if (!on) continue;
		int fy = k.y + ROW + 2, fx = k.x + 18;
		if (has(i, 'e')) { text(rect(fx, fy, k.w - 36, BTN_H), LEFT, F_REG, 13, T.dim, "Les réseaux avec identifiant ne sont pas pris en charge."); continue; }
		int bw = ui_button_w("Se connecter"), right = k.x + k.w - 16;
		if (!has(i, 'c')) { ui_button(right - bw, fy, "Se connecter", B_PRIMARY, !busy, ZP_JOIN, i); right -= bw + 8; }
		if (has(i, 'k')) ui_button(fx, fy, "Oublier", B_NORMAL, !busy, ZP_FORGET, i);
		else if (has(i, 's')) {
			int sw = ui_button_w(show ? "Masquer" : "Montrer");
			ui_button(right - sw, fy, show ? "Masquer" : "Montrer", B_GHOST, true, ZP_SHOW, 0);
			(show ? ui_field : ui_field_secret)(rect(fx, fy, right - sw - 8 - fx, BTN_H), "Clé du réseau", pass, true, ZP_FIELD, 0);
		}
	}
	p->y += 4;
	Rect a = p_card(p, -1, "Actualiser la liste", "F5", 0, 0, 0);
	p_button(a, 0, "Actualiser", B_NORMAL, !busy, ZP_REFRESH, 0);
}
void reseau_action(int id, int arg) {
	if (id == ZP_NET) { sel = sel == arg ? -1 : arg; pass[0] = note[0] = 0; if (sel >= 0) snprintf(target, sizeof target, "%s", net[sel].name); }
	if (id == ZP_JOIN) join();
	if (id == ZP_REFRESH) { note[0] = 0; refresh(); }
	if (id == ZP_SHOW) show = !show;
	if (id == ZP_FORGET && !busy) { const char *c[] = {"wifi", "oublier", net[arg].name, NULL}; busy = true; snprintf(doing, sizeof doing, "Oubli du réseau"); job_run(c, done, J_FORGET); }
	if (id == ZP_WIFI_TOGGLE && !busy) {
		note[0] = 0;
		if (off) refresh();
		else { static const char *const c[] = {"wifi", "coupe", NULL}; busy = true; snprintf(doing, sizeof doing, "Arrêt du Wi-Fi"); job_run(c, done, J_OFF); }
	}
}
bool reseau_key(Key k) {
	if (k.sym == XKB_KEY_F5 && !busy) { note[0] = 0; refresh(); params_redraw(); return true; }
	if (busy) return false;
	if (k.sym == XKB_KEY_Down || k.sym == XKB_KEY_Up) { // le reseau choisi suit les fleches
		if (!n) return false;
		int to = iclamp(sel + (k.sym == XKB_KEY_Down ? 1 : -1), 0, n - 1);
		if (to != sel) reseau_action(ZP_NET, to);
		params_redraw();
		return true;
	}
	if (sel < 0) return false;
	if (k.sym == XKB_KEY_Escape) { sel = -1; pass[0] = note[0] = 0; params_redraw(); return true; }
	bool field = has(sel, 's') && !has(sel, 'k');
	if (k.sym == XKB_KEY_Return || k.sym == XKB_KEY_KP_Enter) { if (!has(sel, 'c') && !has(sel, 'e')) join(); }
	else if (!field || !field_key(pass, 64, k)) return false;
	params_redraw();
	return true;
}
void reseau_enter(void) { pass[0] = note[0] = target[0] = 0; sel = -1; show = false; refresh(); }
void reseau_leave(void) { memset(pass, 0, sizeof pass); }
// La barre, le menu et les notifications ouvrent encore « Wi-Fi » : wm_launch mene a la page de Parametres.
const App app_reseau = {.img = "wifi", .name = "Wi-Fi", .words = "wifi reseau internet connexion sans-fil", .icon = I_WIFI, .tile = 0xff2d6ea8, .w = 520, .h = 520, .min_w = 460, .min_h = 320};
