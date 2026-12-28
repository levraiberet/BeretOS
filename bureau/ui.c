// Elements d'interface communs a la barre et aux applications.
#include "app_commun.h"
#include <xkbcommon/xkbcommon-keysyms.h>

// Couleurs des controles (WinUI, en gris) : des voiles sur la surface, valables dans les deux themes.
#define PICK(l, d) (theme_light ? (l) : (d))
static Color c_fill(bool h, bool down) { return PICK(down ? 0xffededed : h ? 0xfff6f6f6 : 0xffffffff, down ? 0x08ffffff : h ? 0x16ffffff : 0x0fffffff); }
static Color c_border(void) { return PICK(0x17000000, 0x14ffffff); }
static Color c_strong(void) { return PICK(0x72000000, 0x8bffffff); }
static Color c_off(void) { return PICK(0xff8a8a8a, 0xff777777); }
static Color c_hover(void) { return PICK(0x0c000000, 0x11ffffff); }

void ui_focus_ring(Rect r) { // anneau double de Windows : blanc ou noir, visible au clavier
	Rect f = inset(r, -3);
	stroke_round(f, 7, T.text);
	stroke_round(inset(f, 1), 6, T.text);
	stroke_round(inset(f, 2), 5, PICK(0xffffffff, 0xff000000));
}
int ui_button_w(const char *l) { return imax(32, text_w(F_REG, 14, l) + 26); }
void ui_button_r(Rect r, const char *label, int style, bool on, int id, int arg) {
	bool h = on && ui_zone(r, id, arg), down = on && ui_pressed(r, id, arg);
	Color fg = T.text;
	if (style == B_PRIMARY || style == B_DANGER) {
		Color bg = style == B_DANGER ? T.danger : T.accent;
		fg = style == B_DANGER ? T.on_danger : T.on_accent;
		if (!on) { bg = PICK(0x72000000, 0x28ffffff); fg = PICK(0xffffffff, 0x87ffffff); }
		fill_round(r, 4, C_ALL, bg);
		if (h) fill_round(r, 4, C_ALL, (T.surface & 0xffffff) | (down ? 0x33000000 : 0x1a000000));
		if (on && !down) fill(rect(r.x + 4, r.y + r.h - 1, r.w - 8, 1), 0x40000000);
		if (down) fg = (fg & 0xffffff) | PICK(0xd0000000, 0xb4000000);
	} else if (style == B_GHOST) {
		if (h) fill_round(r, 4, C_ALL, down ? PICK(0x06000000, 0x0affffff) : c_hover());
		fg = !on ? c_off() : down ? T.dim : T.text;
	} else {
		fill_round(r, 4, C_ALL, on ? c_fill(h, down) : PICK(0x4df9f9f9, 0x0bffffff));
		stroke_round(r, 4, c_border());
		if (on && !down) fill(rect(r.x + 4, PICK(r.y + r.h - 1, r.y), r.w - 8, 1), PICK(0x29000000, 0x0cffffff)); // bord releve
		fg = !on ? c_off() : down ? T.dim : T.text;
	}
	text(inset(r, 2), CENTER, F_REG, 14, fg, label);
}
int ui_button(int x, int y, const char *label, int style, bool on, int id, int arg) {
	int w = ui_button_w(label);
	ui_button_r(rect(x, y, w, BTN_H), label, style, on, id, arg);
	return w;
}
bool ui_icon_button(Rect r, enum Icon i, bool on, int id, int arg) {
	bool h = on && ui_zone(r, id, arg), down = h && ui_pressed(r, id, arg);
	if (h) fill_round(r, 4, C_ALL, down ? PICK(0x06000000, 0x0affffff) : c_hover());
	icon(i, r.x + r.w / 2, r.y + r.h / 2, 16, !on ? c_off() : down ? T.dim : T.text);
	return h;
}

// Case, bouton radio : 20 px, libelle cliquable, ligne de 32 px.
static int toggle_label(int x, int y, int w, const char *label, bool en, int id, int arg, bool *h) {
	int all = label ? w + 8 + text_w(F_REG, 14, label) : w;
	*h = en && ui_zone(rect(x, y, all, 32), id, arg);
	if (label) text(rect(x + w + 8, y, all - w - 8, 32), LEFT, F_REG, 14, en ? T.text : c_off(), label);
	return all;
}
int ui_check(int x, int y, const char *label, bool on, bool en, int id, int arg) {
	bool h;
	int w = toggle_label(x, y, 20, label, en, id, arg, &h);
	Rect b = rect(x, y + 6, 20, 20);
	if (on) {
		fill_round(b, 4, C_ALL, en ? T.accent : PICK(0x72000000, 0x28ffffff));
		if (h) fill_round(b, 4, C_ALL, (T.surface & 0xffffff) | 0x1a000000);
		icon(I_CHECK, x + 10, y + 16, 14, en ? T.on_accent : PICK(0xffffffff, 0x87ffffff));
	} else {
		fill_round(b, 4, C_ALL, h ? c_hover() : PICK(0x06000000, 0x19000000));
		stroke_round(b, 4, en ? c_strong() : c_off());
	}
	return w;
}
int ui_radio(int x, int y, const char *label, bool on, bool en, int id, int arg) {
	bool h;
	int w = toggle_label(x, y, 20, label, en, id, arg, &h);
	float cx = x + 10, cy = y + 16;
	if (on) {
		ring(cx, cy, 10, 0, en ? T.accent : PICK(0x72000000, 0x28ffffff));
		ring(cx, cy, h ? 5 : 4, 0, en ? T.on_accent : PICK(0xffffffff, 0xff9d9d9d));
	} else {
		ring(cx, cy, 10, 0, h ? c_hover() : PICK(0x06000000, 0x19000000));
		ring(cx, cy, 9.5f, 1, en ? c_strong() : c_off());
	}
	return w;
}
int ui_switch(int x, int y, const char *label, bool on, bool en, int id, int arg) {
	bool h;
	int w = toggle_label(x, y, 40, label, en, id, arg, &h);
	Rect b = rect(x, y + 6, 40, 20);
	int knob = h ? 7 : 6, cx = x + (on ? 30 : 10), cy = y + 16;
	if (on) {
		fill_round(b, 10, C_ALL, en ? T.accent : PICK(0x72000000, 0x28ffffff));
		ring(cx, cy, knob, 0, en ? T.on_accent : PICK(0xffffffff, 0x87ffffff));
	} else {
		fill_round(b, 10, C_ALL, h ? c_hover() : PICK(0x06000000, 0x19000000));
		stroke_round(b, 10, en ? c_strong() : c_off());
		ring(cx, cy, knob, 0, en ? PICK(0xff5f5f5f, 0xffc5c5c5) : c_off());
	}
	return w;
}
int ui_slider_at(Rect r, int x) { return iclamp(((x - r.x - 10) * 100 + imax(1, r.w - 20) / 2) / imax(1, r.w - 20), 0, 100); }
void ui_slider(Rect r, int pct, bool en, int id, int arg) {
	bool h = en && ui_zone(r, id | UI_DRAG, arg), down = en && ui_pressed(r, id | UI_DRAG, arg);
	int y = r.y + r.h / 2, x = r.x + 10 + (r.w - 20) * iclamp(pct, 0, 100) / 100;
	Color on = en ? T.accent : PICK(0x72000000, 0x28ffffff);
	fill_round(rect(r.x + 10, y - 2, r.w - 20, 4), 2, C_ALL, c_strong());
	fill_round(rect(r.x + 10, y - 2, x - r.x - 10, 4), 2, C_ALL, on);
	ring(x, y, 10, 0, PICK(0xffffffff, 0xff454545));
	ring(x, y, 9.5f, 1, c_border());
	ring(x, y, down ? 5 : h ? 7 : 6, 0, on);
}
void ui_combo(Rect r, const char *value, bool en, int id, int arg) {
	bool h = en && ui_zone(r, id, arg), down = en && ui_pressed(r, id, arg);
	fill_round(r, 4, C_ALL, c_fill(h, down));
	stroke_round(r, 4, c_border());
	fill(rect(r.x + 4, PICK(r.y + r.h - 1, r.y), r.w - 8, 1), PICK(0x29000000, 0x0cffffff));
	text(rect(r.x + 11, r.y, r.w - 41, r.h), LEFT, F_REG, 14, en ? T.text : c_off(), value);
	icon(I_DOWN, r.x + r.w - 17, r.y + r.h / 2, 12, en ? T.dim : c_off());
}
void ui_combo_open(Menu *m, Rect r) {
	menu_open(m, r.x, r.y + r.h + 2);
	m->minw = r.w; m->lift = r.h + 4;
}
int ui_tabs(int x, int y, const char *const *l, int n, int cur, int id) { // le choix est souligne (SelectorBar)
	int px = x;
	for (int i = 0; i < n; i++) {
		int w = text_w(F_BOLD, 14, l[i]) + 24;
		Rect r = rect(px, y, w, 36);
		bool h = ui_zone(r, id, i);
		if (h) fill_round(inset(r, 2), 4, C_ALL, c_hover());
		text(rect(r.x, r.y - 2, r.w, r.h), CENTER, i == cur ? F_BOLD : F_REG, 14, i == cur || h ? T.text : T.dim, l[i]);
		if (i == cur) fill_round(rect(r.x + w / 2 - 8, r.y + 31, 16, 3), 1, C_ALL, T.accent);
		px += w + 4;
	}
	return px - x - 4;
}
int ui_segment(int x, int y, const char *const *l, int n, int cur, int id) {
	int w[6], total = 6;
	for (int i = 0; i < n; i++) total += w[i] = text_w(F_BOLD, 14, l[i]) + 24;
	fill_round(rect(x, y, total, 36), 6, C_ALL, PICK(0x0a000000, 0x19000000));
	stroke_round(rect(x, y, total, 36), 6, c_border());
	for (int i = 0, px = x + 3; i < n; px += w[i++]) {
		Rect r = rect(px, y + 3, w[i], 30);
		bool h = ui_zone(r, id, i);
		if (i == cur) { // l'option choisie est posee sur le rail
			fill_round(r, 4, C_ALL, PICK(0xffffffff, 0x1cffffff));
			stroke_round(r, 4, c_border());
			fill_round(rect(r.x + r.w / 2 - 8, r.y + r.h - 3, 16, 3), 1, C_ALL, T.accent);
		} else if (h) fill_round(r, 4, C_ALL, c_hover());
		text(r, CENTER, i == cur ? F_BOLD : F_REG, 14, i == cur || h ? T.text : T.dim, l[i]);
	}
	return total;
}
void ui_progress(Rect r, int pct) {
	int y = r.y + r.h / 2;
	fill(rect(r.x, y, r.w, 1), c_strong());
	if (pct == DIALOG_BUSY) fill_round(rect(r.x + r.w / 3, y - 1, r.w / 3, 3), 1, C_ALL, T.accent);
	else if (pct > 0) fill_round(rect(r.x, y - 1, imax(3, r.w * imin(pct, 100) / 100), 3), 1, C_ALL, T.accent);
}
// Barre de defilement : un trait fin, elargi avec sa piste au survol ; dessinee apres le contenu.
static struct { Win *w; Rect v; int content; } bar;
void ui_scroll(Win *w, Rect v, int content_h) {
	w->scroll_max = imax(0, content_h - v.h);
	w->scroll = iclamp(w->scroll, 0, w->scroll_max);
	if (!w->scroll_max || v.h < 32) return;
	bar.w = w; bar.v = v; bar.content = content_h;
}
void ui_scroll_flush(Win *w) {
	static Win *wide_w;
	static Rect wide_r;
	if (bar.w != w) return;
	bar.w = NULL;
	Rect v = bar.v, strip = rect(v.x + v.w - 12, v.y, 12, v.h);
	int track = v.h - 4, th = imax(24, (int64_t)track * v.h / bar.content), y = v.y + 2 + (int64_t)(track - th) * w->scroll / w->scroll_max;
	int ratio = (int64_t)w->scroll_max * 256 / imax(1, track - th);
	Rect up = rect(strip.x, v.y, 12, y - v.y), thumb = rect(strip.x, y, 12, th), down = rect(strip.x, y + th, 12, v.y + v.h - y - th);
	bool h = ui_zone(up, UI_PAGE, -(v.h - 32)) | ui_zone(down, UI_PAGE, v.h - 32) | ui_zone(thumb, UI_SCROLL, ratio);
	h |= wm_scrolling(w);
	if (h != (wide_w == w && same(wide_r, strip))) { wide_w = h ? w : NULL; wide_r = strip; ui_redraw(strip); }
	if (h) {
		fill_round(strip, 6, C_ALL, PICK(0xfff0f0f0, 0xff2c2c2c));
		fill_round(rect(strip.x + 3, y, 6, th), 3, C_ALL, c_strong());
	} else fill_round(rect(v.x + v.w - 5, y, 2, th), 1, C_ALL, c_strong());
}

int utf8_put(char *o, uint32_t c) {
	if (c < 0x80) { o[0] = c; return 1; }
	if (c < 0x800) { o[0] = 0xc0 | c >> 6; o[1] = 0x80 | (c & 63); return 2; }
	if (c < 0x10000) { o[0] = 0xe0 | c >> 12; o[1] = 0x80 | (c >> 6 & 63); o[2] = 0x80 | (c & 63); return 3; }
	o[0] = 0xf0 | c >> 18; o[1] = 0x80 | (c >> 12 & 63); o[2] = 0x80 | (c >> 6 & 63); o[3] = 0x80 | (c & 63);
	return 4;
}
// --- champs de saisie : curseur, selection, presse-papiers, annulation ----------------------------
// L'application garde sa chaine ; le curseur vit ici, pour la chaine qui a le clavier. Une chaine jamais
// montree par ui_field (menu Demarrer, calculatrice) se comporte comme avant : saisie a la fin seulement.
#define UNDO_N 32
static struct { const char *s; char *copy; size_t cur, anchor; int scroll, nundo; bool typing; char *undo[UNDO_N]; size_t at[UNDO_N]; } ed;
static const char *shown[12];
static int nshown;
static struct { Win *w; Rect r; int id, arg, x; const char *s; bool secret; } boxes[12];
static int nbox, box_now = -1;
static bool rich(const char *s) { for (int i = 0; i < 12; i++) if (shown[i] == s) return true; return false; }
static void mark_shown(const char *s) { if (!rich(s)) shown[nshown++ % 12] = s; }
static void wipe(char **p) { if (*p) explicit_bzero(*p, strlen(*p)); free(*p); *p = NULL; } // peut etre un mot de passe
void ui_field_forget(void) {
	while (ed.nundo) wipe(&ed.undo[--ed.nundo]);
	wipe(&ed.copy);
	ed.s = NULL; ed.cur = ed.anchor = ed.scroll = ed.typing = 0;
}
static void ed_bind(const char *s) { // autre chaine, ou changee par l'application : curseur a la fin
	if (ed.s == s && ed.copy && !strcmp(ed.copy, s)) return;
	ui_field_forget();
	ed.s = s; ed.copy = strdup(s); ed.cur = ed.anchor = strlen(s);
}
static void ed_saved(const char *s) { wipe(&ed.copy); ed.copy = strdup(s); }
static size_t before(const char *s, size_t i) { return cluster_prev(s, i); } // un caractere affiche entier
static size_t after(const char *s, size_t i) { return cluster_next(s + i) - s; }
static size_t word_left(const char *s, size_t i) {
	while (i && strchr(" /", s[i - 1])) i--;
	while (i && !strchr(" /", s[i - 1])) i--;
	return i;
}
static size_t word_right(const char *s, size_t i) {
	while (s[i] && !strchr(" /", s[i])) i++;
	while (s[i] && strchr(" /", s[i])) i++;
	return i;
}
void ui_field_select(const char *s, int end) { // choisit le debut de la chaine (end < 0 : tout)
	mark_shown(s); ed_bind(s);
	ed.anchor = 0; ed.cur = end < 0 ? strlen(s) : (size_t)imin(end, strlen(s));
}
bool ui_field_selection(const char *s) { return ed.s == s && ed.cur != ed.anchor; }
static void snapshot(const char *s, size_t cur) {
	if (ed.nundo == UNDO_N) { wipe(&ed.undo[0]); memmove(ed.undo, ed.undo + 1, (UNDO_N - 1) * sizeof *ed.undo); memmove(ed.at, ed.at + 1, (UNDO_N - 1) * sizeof *ed.at); ed.nundo--; }
	ed.at[ed.nundo] = cur; ed.undo[ed.nundo++] = strdup(s);
}
bool field_key(char *s, size_t n, Key k) {
	bool ctrl = k.mods & M_CTRL, shift = k.mods & M_SHIFT, full = rich(s), secret = false;
	size_t len = strlen(s), c = len, a = len;
	if (full) {
		ed_bind(s); c = ed.cur; a = ed.anchor;
		for (int i = 0; i < 12; i++) secret |= boxes[i].s == s && boxes[i].secret;
	}
	size_t lo = c < a ? c : a, hi = c < a ? a : c;
	bool sel = lo != hi, move = true;
	uint32_t letter = ctrl && !(k.mods & M_ALT) ? (k.sym >= 'A' && k.sym <= 'Z' ? k.sym + 32 : k.sym) : 0;
	if (full && len && (k.sym == XKB_KEY_Left || k.sym == XKB_KEY_KP_Left)) c = sel && !shift && !ctrl ? lo : ctrl ? word_left(s, c) : before(s, c);
	else if (full && len && (k.sym == XKB_KEY_Right || k.sym == XKB_KEY_KP_Right)) c = sel && !shift && !ctrl ? hi : ctrl ? word_right(s, c) : after(s, c);
	else if (full && len && k.sym == XKB_KEY_Home) c = 0;
	else if (full && len && k.sym == XKB_KEY_End) c = len;
	else move = false;
	if (move) { ed.cur = c; if (!shift) ed.anchor = c; ed.typing = false; return true; }
	if (full && letter == 'a') { if (!len) return false; ed.anchor = 0; ed.cur = len; ed.typing = false; return true; }
	if (full && (letter == 'c' || letter == 'x')) {
		if (!sel) return false;
		if (secret) return true;
		clip_set(s + lo, hi - lo);
		if (letter == 'c') return true;
	}
	if (full && letter == 'z') {
		if (!ed.nundo) return false;
		char *u = ed.undo[--ed.nundo];
		snprintf(s, n, "%s", u);
		ed.cur = ed.anchor = ed.at[ed.nundo]; ed.typing = false;
		wipe(&ed.undo[ed.nundo]); ed_saved(s);
		return true;
	}
	char add[8] = "";
	const char *in = add;
	size_t add_n = 0;
	bool typing = false;
	if (k.sym == XKB_KEY_BackSpace) {
		if (!sel) lo = ctrl ? word_left(s, c) : before(s, c), hi = c; // un mot, ou un dossier du chemin
		if (lo == hi) return true;
	} else if (full && (k.sym == XKB_KEY_Delete || k.sym == XKB_KEY_KP_Delete || letter == 'x')) {
		if (!sel) lo = c, hi = ctrl ? word_right(s, c) : after(s, c);
		if (lo == hi) return false; // rien a effacer : la touche reste a l'application
	} else if (letter == 'v') {
		in = clip_get(); add_n = strcspn(in, "\r\n");
		if (len - (hi - lo) + add_n >= n) return true;
	} else {
		if (k.cp < 32 || k.cp == 127 || (k.mods & (M_CTRL | M_ALT))) return false;
		add_n = utf8_put(add, k.cp);
		if (len - (hi - lo) + add_n >= n) return false;
		typing = k.cp != ' ';
	}
	if (full && !(typing && ed.typing && !sel)) snapshot(s, c);
	memmove(s + lo + add_n, s + hi, len - hi + 1);
	memcpy(s + lo, in, add_n);
	if (full) { ed.cur = ed.anchor = lo + add_n; ed.typing = typing; ed_saved(s); }
	return true;
}

// Ce qui s'affiche : la chaine, ou un point par caractere pour un mot de passe.
static const char *face_of(const char *s, bool secret) {
	static char dots[600];
	if (!secret) return s;
	size_t o = 0;
	for (size_t i = 0; s[i] && o + 4 < sizeof dots; i = after(s, i)) memcpy(dots + o, "•", 3), o += 3;
	dots[o] = 0;
	return dots;
}
static size_t to_face(const char *s, size_t i, bool secret) {
	if (!secret) return i;
	size_t chars = 0;
	for (size_t p = 0; p < i; p = after(s, p)) chars++;
	return (size_t)imin(chars, 199) * 3;
}
static int prefix_w(const char *s, size_t n) {
	static char b[4100];
	n = n < sizeof b ? n : sizeof b - 1;
	memcpy(b, s, n); b[n] = 0;
	return text_w(F_REG, 14, b);
}
static size_t index_at(const char *s, bool secret, int px) { // la position la plus proche de ce pixel
	size_t i = 0;
	while (s[i]) {
		size_t j = after(s, i);
		const char *f = face_of(s, secret);
		int l = prefix_w(f, to_face(s, i, secret)), r = prefix_w(f, to_face(s, j, secret));
		if (px < (l + r) / 2) break;
		i = j;
	}
	return i;
}
static void field_draw(Rect r, const char *hint, const char *s, bool focus, int id, int arg, bool secret) {
	Win *w = wm_drawing();
	bool h = ui_zone(r, id, arg), active = focus && w && w == wm_top(); // le curseur : fenetre active seulement
	mark_shown(s);
	fill_round(r, 4, C_ALL, active ? PICK(0xffffffff, 0xff1f1f1f) : c_fill(h, false));
	stroke_round(r, 4, c_border());
	// la ligne basse de Windows : fine au repos, epaisse quand on ecrit
	if (active) {
		Rect old = gfx_clip(rect(r.x, r.y + r.h - 2, r.w, 2));
		fill_round(r, 4, C_ALL, T.accent);
		gfx_unclip(old);
	} else fill(rect(r.x + 3, r.y + r.h - 1, r.w - 6, 1), c_strong());
	Rect in = rect(r.x + 11, r.y, r.w - 22, r.h);
	size_t cur = 0, anchor = 0;
	if (active) { ed_bind(s); cur = to_face(s, ed.cur, secret); anchor = to_face(s, ed.anchor, secret); }
	const char *d = face_of(s, secret);
	int tw = prefix_w(d, strlen(d)), cx = prefix_w(d, cur), ax = prefix_w(d, anchor), scroll = 0;
	if (active) {
		if (cx - ed.scroll > in.w - 2) ed.scroll = cx - in.w + 2;
		if (cx < ed.scroll) ed.scroll = cx;
		scroll = ed.scroll = iclamp(ed.scroll, 0, imax(0, tw + 2 - in.w));
	}
	if (w) { // ou cliquer
		int i = 0;
		while (i < nbox && !(boxes[i].w == w && same(boxes[i].r, r))) i++;
		if (i == nbox) i = nbox < 12 ? nbox++ : 0;
		boxes[i].w = w; boxes[i].r = r; boxes[i].id = id; boxes[i].arg = arg; boxes[i].x = in.x - scroll; boxes[i].s = s; boxes[i].secret = secret;
	}
	Rect old = gfx_clip(in);
	int x = in.x - scroll, base = r.y + (r.h + 10) / 2;
	if (*d) text_at(F_REG, 14, x, base, T.text, d);
	else text(in, LEFT, F_REG, 14, T.dim, hint);
	if (cx != ax) {
		Rect m = rect(x + imin(cx, ax), r.y + 6, abs(cx - ax), r.h - 12);
		fill(m, T.accent);
		Rect o2 = gfx_clip(m);
		text_at(F_REG, 14, x, base, T.on_accent, d);
		gfx_unclip(o2);
	}
	if (active) fill(rect(x + cx, r.y + (r.h - 18) / 2, 1, 18), T.text);
	gfx_unclip(old);
}
void ui_field(Rect r, const char *hint, const char *s, bool focus, int id, int arg) { field_draw(r, hint, s, focus, id, arg, false); }
void ui_field_secret(Rect r, const char *hint, const char *s, bool focus, int id, int arg) { field_draw(r, hint, s, focus, id, arg, true); }

static int box_of(const Win *w, Rect r, int id, int arg) {
	for (int i = 0; i < nbox; i++) if (boxes[i].w == w && same(boxes[i].r, r) && boxes[i].id == id && boxes[i].arg == arg) return i;
	return -1;
}
bool ui_field_at(const Win *w, Rect r, int id, int arg) { return box_of(w, r, id, arg) >= 0; }
// Clic : place le curseur ; deux fois choisit le mot, trois fois tout.
void ui_field_down(const Win *w, Rect r, int id, int arg, int mx, bool shift) {
	static double last;
	static int clicks, lx;
	static const char *ls;
	int i = box_of(w, r, id, arg);
	if (i < 0) return;
	box_now = i;
	const char *s = boxes[i].s;
	ed_bind(s);
	size_t p = index_at(s, boxes[i].secret, mx - boxes[i].x);
	clicks = now() - last < 0.4 && s == ls && abs(mx - lx) < 4 ? clicks % 3 + 1 : 1;
	last = now(); ls = s; lx = mx;
	ed.typing = false;
	if (clicks == 1) { ed.cur = p; if (!shift) ed.anchor = p; }
	else if (clicks == 2 && !boxes[i].secret) {
		size_t a = p, z = p;
		while (a && !strchr(" /.", s[a - 1])) a--;
		while (s[z] && !strchr(" /.", s[z])) z++;
		ed.anchor = a; ed.cur = z;
	} else ed.anchor = 0, ed.cur = strlen(s);
	box_now = clicks > 1 ? -1 : i; // un mot choisi ne se defait pas en bougeant
}
void ui_field_drag(int mx) {
	if (box_now < 0 || ed.s != boxes[box_now].s) return;
	ed.cur = index_at(ed.s, boxes[box_now].secret, mx - boxes[box_now].x);
}

// Clic droit : le menu du champ. Chaque choix devient la touche correspondante, envoyee a l'application.
static Menu fmenu;
void ui_field_menu(const Win *w, Rect r, int id, int arg, int x, int y) {
	int i = box_of(w, r, id, arg);
	if (i < 0) return;
	const char *s = boxes[i].s;
	ed_bind(s);
	size_t p = index_at(s, boxes[i].secret, x - boxes[i].x), lo = ed.cur < ed.anchor ? ed.cur : ed.anchor, hi = ed.cur + ed.anchor - lo;
	if (p < lo || p >= hi) ed.cur = ed.anchor = p;
	bool sel = ed.cur != ed.anchor, secret = boxes[i].secret;
	Menu *m = &fmenu;
	menu_open(m, x, y);
	menu_add(m, "Annuler", XKB_KEY_z, ed.nundo);
	menu_add(m, NULL, 0, false);
	menu_add(m, "Couper", XKB_KEY_x, sel && !secret);
	menu_add(m, "Copier", XKB_KEY_c, sel && !secret);
	menu_add(m, "Coller", XKB_KEY_v, *clip_get());
	menu_add(m, "Supprimer", XKB_KEY_Delete, sel); menu_keys(m, "Suppr");
	menu_add(m, NULL, 0, false);
	menu_add(m, "Tout sélectionner", XKB_KEY_a, *s);
	ui_over_show(m, UI_FIELDMENU, (Win *)w);
}
static Key key_of(int cmd) { return cmd == XKB_KEY_Delete ? (Key){.sym = cmd} : (Key){.sym = cmd, .cp = cmd, .mods = M_CTRL}; }
bool ui_field_menu_pick(int arg, Key *k) {
	int c = menu_pick(&fmenu, arg);
	if (c) *k = key_of(c);
	return c;
}
bool ui_field_menu_key(Key *k) { // vrai : la touche etait pour ce menu ; k devient la commande, ou rien
	if (!fmenu.on) return false;
	int c = menu_key(&fmenu, *k);
	*k = c > 0 ? key_of(c) : (Key){0};
	return true;
}

void app_tile(const App *a, int cx, int cy, int size) {
	if (picture(a->img, cx, cy, size)) return;
	Rect r = rect(cx - size / 2, cy - size / 2, size, size);
	fill_round(r, size * 0.27f, C_ALL, a->tile);
	icon(a->icon, cx, cy, size * 0.64f, 0xffffffff);
}

// --- boite de dialogue commune -----------------------------------------------------------
// Une vraie fenetre, sans application : titre, icone, texte, barre de progression, boutons en bas a droite.
#define DLG_W 440
#define DLG_LINE 22
enum { Z_DLG_OK = 1, Z_DLG_CANCEL };
typedef struct { Win *w; int id, progress; char title[96], img[256], text[512], ok[32], cancel[32]; enum Icon icon; DialogDone done; void *arg; } Dlg;
static Dlg dlgs[4];
static Dlg *dlg_of(const Win *w) { for (int i = 0; i < 4; i++) if (dlgs[i].w == w) return &dlgs[i]; return NULL; }
static Dlg *dlg_id(int id) { for (int i = 0; i < 4; i++) if (id && dlgs[i].w && dlgs[i].id == id) return &dlgs[i]; return NULL; }
int ui_wrap(Rect r, int font, int size, int line, Color c, const char *p) { // retour a la ligne automatique ; c = 0 : mesure
	int y = r.y;
	while (*p) {
		int end = 0, cut = 0;
		char l[200];
		while (p[end] && p[end] != '\n' && end < 190) {
			end = cluster_next(p + end) - p;
			snprintf(l, sizeof l, "%.*s", end, p);
			if (text_w(font, size, l) > r.w) break;
			if (!p[end] || p[end] == ' ' || p[end] == '\n') cut = end;
		}
		if (p[end] && p[end] != '\n' && cut) end = cut;
		snprintf(l, sizeof l, "%.*s", end, p);
		if (c) text(rect(r.x, y, r.w, line), LEFT, font, size, c, l);
		y += line; p += end; p += *p == ' ' || *p == '\n';
	}
	return y - r.y;
}
static int text_h(const char *s) { return imax(48, ui_wrap(rect(0, 0, DLG_W - 108, 0), F_REG, 14, DLG_LINE, 0, s)); }
static Rect dlg_bar(const Dlg *d) {
	Rect r = wm_content(d->w);
	return rect(r.x + 84, r.y + 30 + text_h(d->text), r.w - 104 - 48, 4);
}
bool dialog_animate(void) { // 30 images par seconde suffisent, et seulement la barre
	static double last;
	bool over = ui_over_tick(), busy = false, due = now() - last >= 0.033;
	for (int i = 0; i < 4; i++) {
		Dlg *d = &dlgs[i];
		if (!d->w || d->progress != DIALOG_BUSY || d->w->min) continue;
		busy = true;
		if (due) wm_damage(dlg_bar(d));
	}
	if (busy && due) last = now();
	return busy || over;
}
static void dlg_draw(Win *w, Rect r) {
	Dlg *d = dlg_of(w);
	if (!d) return;
	if (!d->img[0] || !picture(d->img, r.x + 44, r.y + 44, 48)) {
		fill_round(rect(r.x + 20, r.y + 20, 48, 48), 8, C_ALL, T.raised);
		icon(d->icon, r.x + 44, r.y + 44, 28, T.text);
	}
	ui_wrap(rect(r.x + 84, r.y + 22, DLG_W - 108, 0), F_REG, 14, DLG_LINE, T.text, d->text);
	if (d->progress == DIALOG_BUSY) { // un segment qui glisse
		Rect bar = dlg_bar(d);
		fill_round(bar, 2, C_ALL, T.line);
		int seg = bar.w / 4;
		double t = now() * 0.8;
		Rect old = gfx_clip(bar);
		fill_round(rect(bar.x - seg + (int)((t - (long)t) * (bar.w + seg)), bar.y, seg, 4), 2, C_ALL, T.accent);
		gfx_unclip(old);
	} else if (d->progress >= 0) {
		int y = r.y + 30 + text_h(d->text), pw = r.w - 104 - 48;
		fill_round(rect(r.x + 84, y, pw, 4), 2, C_ALL, T.line);
		int on = pw * imin(100, d->progress) / 100;
		if (on >= 4) fill_round(rect(r.x + 84, y, on, 4), 2, C_ALL, T.accent);
		char p[8];
		snprintf(p, sizeof p, "%d %%", imin(100, d->progress));
		text(rect(r.x + r.w - 62, y - 9, 42, 22), RIGHT, F_REG, 13, T.text, p);
	}
	int by = r.y + r.h - 80, bw = (r.w - 48 - 8) / 2;
	fill_round(rect(r.x, by, r.w, 80), 7, C_BL | C_BR, PICK(0xfff3f3f3, 0xff1c1c1c));
	fill(rect(r.x, by, r.w, 1), T.line);
	// action a gauche, Annuler a droite, a parts egales (ContentDialog)
	if (d->ok[0]) ui_button_r(rect(r.x + 24 + (d->cancel[0] ? 0 : bw + 8), by + 24, bw, BTN_H), d->ok, B_PRIMARY, true, Z_DLG_OK, 0);
	if (d->cancel[0]) ui_button_r(rect(r.x + 32 + bw, by + 24, bw, BTN_H), d->cancel, B_NORMAL, true, Z_DLG_CANCEL, 0);
}
static void dlg_answer(Win *w, bool ok) {
	Dlg *d = dlg_of(w);
	if (!d) return;
	int id = d->id;
	if (!d->done || d->done(d->arg, ok)) dialog_close(id);
}
static void dlg_action(Win *w, int id, int arg) { (void)arg; dlg_answer(w, id == Z_DLG_OK); }
static bool dlg_key(Win *w, Key k) {
	if (k.sym == XKB_KEY_Escape) { dlg_answer(w, false); return true; } // Echap
	if ((k.sym == XKB_KEY_Return || k.sym == XKB_KEY_KP_Enter) && w->focus < 0) { // Entree : le bouton principal
		Dlg *d = dlg_of(w);
		if (d && d->ok[0]) dlg_answer(w, true);
		return true;
	}
	return false;
}
static bool dlg_closing(Win *w) { // le bouton fermer vaut Annuler, et ferme toujours
	Dlg *d = dlg_of(w);
	if (d && d->done) d->done(d->arg, false);
	return true;
}
static void dlg_closed(Win *w) { Dlg *d = dlg_of(w); if (d) d->w = NULL; }
static const App app_dialogue = {.name = "Dialogue", .icon = I_APP, .tile = 0xff6a6a6a, .draw = dlg_draw, .action = dlg_action, .key = dlg_key, .close = dlg_closed, .closing = dlg_closing};
static void copy(char *to, size_t n, const char *s) { snprintf(to, n, "%s", s ? s : ""); }
static int dlg_height(const Dlg *d) { return 36 + 1 + 20 + text_h(d->text) + (d->progress != -1 ? 28 : 0) + 20 + 80; }
int dialog_open(const Dialog *s) {
	static int last;
	Dlg *d = NULL;
	for (int i = 0; i < 4 && !d; i++) if (!dlgs[i].w) d = &dlgs[i];
	if (!d) return 0;
	copy(d->title, sizeof d->title, s->title); copy(d->img, sizeof d->img, s->img); copy(d->text, sizeof d->text, s->text);
	copy(d->ok, sizeof d->ok, s->ok); copy(d->cancel, sizeof d->cancel, s->cancel);
	d->icon = s->icon; d->done = s->done; d->arg = s->arg; d->progress = s->progress;
	d->w = wm_free_open(&app_dialogue, d->title, d->img[0] ? d->img : "appli", DLG_W, dlg_height(d));
	return d->w ? d->id = ++last : 0;
}
bool dialog_alive(int id) { return dlg_id(id) != NULL; }
void dialog_set(int id, const char *text, int progress, const char *ok, const char *cancel) {
	Dlg *d = dlg_id(id);
	if (!d) return;
	if (text) copy(d->text, sizeof d->text, text);
	if (ok) copy(d->ok, sizeof d->ok, ok);
	if (cancel) copy(d->cancel, sizeof d->cancel, cancel);
	d->progress = progress;
	wm_damage(inset(d->w->r, -SHADOW - 8));
	d->w->r.h = dlg_height(d);
	wm_damage(inset(d->w->r, -SHADOW - 8));
}
void dialog_close(int id) { Dlg *d = dlg_id(id); if (d) wm_close(d->w); }

// --- tous les controles, pour l'essai : commande « controles » ; F2 change de theme, F1 ouvre le menu --------
enum { Z_D = 1, Z_D_MENU, Z_D_ASK, Z_D_COMBO, Z_D_SLIDE, Z_D_DLG, Z_D_TAB, Z_D_SEG, Z_D_CHECK, Z_D_RADIO, Z_D_SWITCH, Z_D_MENUBTN, Z_D_ASKBTN, Z_D_DLGBTN, Z_D_COMBOBTN, Z_D_FIELD };
static struct { Menu menu, combo; Ask ask; int tab, seg, radio, pick, vol; bool check, sw; Rect slider, combor; char field[64], name[300]; int focus; } demo = {.vol = 60, .check = true, .sw = true, .focus = 1, .name = "Nouveau dossier"};
static const char *const demo_picks[] = {"Équilibré", "Silencieux", "Performances"};
static void demo_menu(int x, int y) {
	Menu *m = &demo.menu;
	menu_open(m, x, y);
	menu_add(m, "Ouvrir", 1, true); menu_keys(m, "Entrée");
	menu_sub(m, "Afficher", true); menu_icon(m, I_EYE);
	menu_add(m, "Grandes icônes", 2, true); menu_add(m, "Détails", 3, true); menu_check(m, true);
	menu_add(m, NULL, 0, false);
	menu_add(m, "Fichiers cachés", 4, true); menu_check(m, demo.check);
	menu_end(m);
	menu_sub(m, "Trier par", true); menu_icon(m, I_SORT);
	menu_add(m, "Nom", 5, true); menu_add(m, "Date de modification", 6, true);
	menu_end(m);
	menu_add(m, "Actualiser", 7, true);
	menu_add(m, NULL, 0, false);
	menu_add(m, "Couper", 8, true); menu_add(m, "Copier", 9, true); menu_add(m, "Coller", 10, false);
	menu_add(m, "Renommer", 11, true); menu_add(m, "Mettre à la corbeille", 12, true);
	menu_add(m, NULL, 0, false);
	menu_add(m, "Partager", 13, false); menu_icon(m, I_SHARE);
	menu_add(m, "Propriétés", 14, true); menu_keys(m, "Alt+Entrée");
}
static void demo_combo(void) {
	ui_combo_open(&demo.combo, demo.combor);
	for (int i = 0; i < 3; i++) { menu_add(&demo.combo, demo_picks[i], i + 1, true); menu_select(&demo.combo, i == demo.pick); }
}
static void demo_draw(Win *w, Rect r) {
	int x = r.x + 24, y = r.y + 16;
	static const char *const tabs[] = {"Général", "Sécurité", "Détails"}, *const seg[] = {"Clair", "Sombre"};
	int bx = x;
	bx += ui_button(bx, y, "Standard", B_NORMAL, true, Z_D, 1) + 8;
	bx += ui_button(bx, y, "Accent", B_PRIMARY, true, Z_D, 2) + 8;
	bx += ui_button(bx, y, "Discret", B_GHOST, true, Z_D, 3) + 8;
	bx += ui_button(bx, y, "Supprimer", B_DANGER, true, Z_D, 4) + 8;
	bx += ui_button(bx, y, "Désactivé", B_NORMAL, false, Z_D, 5) + 8;
	ui_button(bx, y, "Désactivé", B_PRIMARY, false, Z_D, 6);
	y += 44;
	static const enum Icon ic[] = {I_CUT, I_COPY, I_PASTE, I_RENAME, I_TRASH};
	static const char *const names[] = {"Couper", "Copier", "Coller", "Renommer", "Supprimer"};
	for (int i = 0; i < 5; i++) { Rect b = rect(x + i * 40, y, 36, 32); if (ui_icon_button(b, ic[i], i != 2, Z_D, 10 + i)) ui_tip(b, names[i]); }
	y += 44;
	ui_field(rect(x, y, 220, BTN_H), "Rechercher", demo.field, demo.focus == 0, Z_D_FIELD, 0);
	ui_field(rect(x + 232, y, 220, BTN_H), "Nom", demo.name, demo.focus == 1, Z_D_FIELD, 1);
	demo.combor = rect(x + 464, y, 160, BTN_H);
	ui_combo(demo.combor, demo_picks[demo.pick], true, Z_D_COMBOBTN, 0);
	y += 44;
	int cx = x + ui_check(x, y, "Case cochée", demo.check, true, Z_D_CHECK, 0) + 20;
	cx += ui_check(cx, y, "Vide", false, true, Z_D, 30) + 20;
	cx += ui_check(cx, y, "Grisée", true, false, Z_D, 31) + 20;
	cx += ui_radio(cx, y, "Choix un", demo.radio == 0, true, Z_D_RADIO, 0) + 20;
	ui_radio(cx, y, "Choix deux", demo.radio == 1, true, Z_D_RADIO, 1);
	y += 40;
	cx = x + ui_switch(x, y, demo.sw ? "Activé" : "Désactivé", demo.sw, true, Z_D_SWITCH, 0) + 24;
	cx += ui_switch(cx, y, "Désactivé", false, true, Z_D, 32) + 24;
	ui_switch(cx, y, "Grisé", true, false, Z_D, 33);
	y += 40;
	demo.slider = rect(x, y, 240, 32);
	ui_slider(demo.slider, demo.vol, true, Z_D_SLIDE, 0);
	ui_slider(rect(x + 260, y, 160, 32), 30, false, Z_D, 34);
	char pct[8]; snprintf(pct, sizeof pct, "%d %%", demo.vol);
	text(rect(x + 436, y, 60, 32), LEFT, F_REG, 14, T.dim, pct);
	y += 40;
	ui_progress(rect(x, y, 240, 8), demo.vol);
	ui_progress(rect(x + 260, y, 160, 8), DIALOG_BUSY);
	y += 20;
	ui_tabs(x, y, tabs, 3, demo.tab, Z_D_TAB);
	ui_segment(x + 330, y, seg, 2, !theme_light, Z_D_SEG);
	y += 48;
	bx = x;
	bx += ui_button(bx, y, "Menu (F1)", B_NORMAL, true, Z_D_MENUBTN, 0) + 8;
	bx += ui_button(bx, y, "Confirmation", B_NORMAL, true, Z_D_ASKBTN, 0) + 8;
	ui_button(bx, y, "Boîte de dialogue", B_NORMAL, true, Z_D_DLGBTN, 0);
	y += 44;
	Rect list = rect(x, y, 300, r.y + r.h - y - 12);
	ui_scroll(w, list, 12 * 32);
	stroke_round(inset(list, -1), 4, T.line);
	Rect old = gfx_clip(list);
	for (int i = 0; i < 12; i++) {
		Rect l = rect(list.x, list.y + i * 32 - w->scroll, list.w, 32);
		if (ui_zone(intersect(l, list), Z_D, 100 + i)) fill_round(inset(l, 2), 4, C_ALL, c_hover());
		char s[24]; snprintf(s, sizeof s, "Ligne %d", i + 1);
		text(rect(l.x + 11, l.y, l.w - 24, l.h), LEFT, F_REG, 14, T.text, s);
	}
	gfx_unclip(old);
	menu_draw(&demo.menu, r, Z_D_MENU);
	menu_draw(&demo.combo, r, Z_D_COMBO);
	ask_draw(&demo.ask, r, Z_D_ASK);
}
static bool demo_done(void *arg, bool ok) { (void)arg; (void)ok; return true; }
static void demo_open_dialog(void) {
	Dialog d = {.title = "Installation", .icon = I_INFO, .text = "Voulez-vous installer cette application ? Elle sera ajoutée au menu Démarrer.", .progress = 40, .ok = "Installer", .cancel = "Annuler", .done = demo_done};
	dialog_open(&d);
}
static void demo_action(Win *w, int id, int arg) {
	if (id == Z_D_MENU) menu_pick(&demo.menu, arg);
	else if (id == Z_D_COMBO) { int c = menu_pick(&demo.combo, arg); if (c) demo.pick = c - 1; }
	else if (id == Z_D_ASK) ask_pick(&demo.ask, arg);
	else if (id == Z_D_CHECK) demo.check = !demo.check;
	else if (id == Z_D_RADIO) demo.radio = arg;
	else if (id == Z_D_SWITCH) demo.sw = !demo.sw;
	else if (id == Z_D_TAB) demo.tab = arg;
	else if (id == Z_D_SEG) { theme_set(!arg); wm_damage_all(); }
	else if (id == Z_D_COMBOBTN) demo_combo();
	else if (id == Z_D_FIELD) demo.focus = arg;
	else if (id == Z_D_MENUBTN) demo_menu(w->r.x + 24, w->r.y + w->r.h - 40);
	else if (id == Z_D_ASKBTN) ask_open(&demo.ask, 1, "Supprimer définitivement ?", "Le fichier « Rapport.docx » sera effacé pour de bon. Cette action ne peut pas être annulée.", "Supprimer", true);
	else if (id == Z_D_DLGBTN) demo_open_dialog();
}
static void demo_mouse(Win *w, int x, int y, int what) {
	static bool drag;
	if (what == MS_DOWN) drag = inside(demo.slider, x, y);
	if (what == MS_RIGHT) demo_menu(x, y);
	else if (drag) demo.vol = ui_slider_at(demo.slider, x);
	if (what == MS_UP) drag = false;
	wm_damage(w->r);
}
static bool demo_key(Win *w, Key k) {
	if (demo.ask.on) ask_key(&demo.ask, k);
	else if (demo.menu.on) menu_key(&demo.menu, k);
	else if (demo.combo.on) { int c = menu_key(&demo.combo, k); if (c > 0) demo.pick = c - 1; }
	else if (k.sym == XKB_KEY_F2) { theme_set(!theme_light); wm_damage_all(); }
	else if (k.sym == XKB_KEY_F1) demo_menu(w->r.x + 24, w->r.y + 100);
	else if (field_key(demo.focus ? demo.name : demo.field, demo.focus ? sizeof demo.name : sizeof demo.field, k)) ;
	else return false;
	wm_damage(w->r);
	return true;
}
static const App app_demo = {.name = "Contrôles", .icon = I_APP, .tile = 0xff6a6a6a, .draw = demo_draw, .action = demo_action, .mouse = demo_mouse, .key = demo_key};
void ui_demo(void) { wm_free_open(&app_demo, "Contrôles", "appli", 690, 660); }
