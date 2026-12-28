// Pense-betes facon Windows 11 : la liste des notes, et chaque note dans sa propre fenetre. Tout est garde au fil de l'eau.
#include "app_commun.h"
#include "acces.h"
#include <time.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#define NN 64
#define LEN 8192
#define NUNDO 16
#define NW 8    // notes ouvertes a la fois
#define LINE 22
#define CARD 92
enum { Z_NEW = 1, Z_OPEN, Z_DEL, Z_MENU, Z_ASK };
enum { C_CUT = 1, C_COPY, C_PASTE, C_ALL_ };

typedef struct { time_t at; int id; char t[LEN]; } Note; // id : ne sert qu'en memoire
typedef struct { // la fenetre d'une note
	Win *w;
	int id, caret, anchor, lastkind, nundo, nrows;
	bool dragging, follow;
	Rect area;             // zone du texte, a l'ecran
	int rows[LEN + 1];     // debut de chaque ligne affichee
	int upos[NUNDO];
	char undo[NUNDO][LEN];
} Ed;
static Note note[NN];
static Ed *eds[NW], *E;
static int nn, cur = -1, doomed, lastid; // cur : la note de la fenetre traitee
static bool dirty, broken;
static Menu menu;
static Ask ask;
static Win *menu_w, *ask_w;       // la fenetre qui montre le menu, la question
#define caret (E->caret)
#define anchor (E->anchor)
#define lastkind (E->lastkind)
#define nundo (E->nundo)
#define nrows (E->nrows)
#define dragging (E->dragging)
#define follow (E->follow)
#define area (E->area)
#define rows (E->rows)
#define upos (E->upos)
#define undo (E->undo)

static const char *file(void) {
	static char p[512];
	if (!*p) snprintf(p, sizeof p, "%s/pense-betes", getenv("BUREAU_NOTES") ?: doc_dir("beretos"));
	return p;
}
// Fichier : « date\ntexte\x1e » par note. Illisible ou trop gros : on n'ecrit plus dessus.
static void load(void) {
	static bool done;
	if (done) return;
	done = true;
	FILE *f = fopen(file(), "re");
	if (!f) { broken = !access(file(), F_OK); return; }
	while (nn < NN) {
		long long at;
		if (fscanf(f, "%lld", &at) != 1 || fgetc(f) != '\n') break;
		Note *n = &note[nn];
		int c, len = 0;
		while ((c = fgetc(f)) != EOF && c != 0x1e) if (len < LEN - 1) n->t[len++] = c; else broken = true;
		n->t[len] = 0;
		n->at = at;
		n->id = ++lastid;
		nn++;
	}
	if (fgetc(f) != EOF) broken = true;
	fclose(f);
}
void pensebete_flush(void) {
	if (!dirty || broken) return;
	char *b = malloc((size_t)NN * (LEN + 32));
	if (!b) return;
	size_t len = 0;
	for (int i = 0; i < nn; i++) len += sprintf(b + len, "%lld\n%s\x1e", (long long)note[i].at, note[i].t);
	if (write_atomic(file(), b, len)) dirty = false;
	free(b);
}

// --- le texte ----------------------------------------------------------------------------------
static int next(const char *s, int p) { if (s[p]) p++; while ((s[p] & 0xc0) == 0x80) p++; return p; }
static int prev(const char *s, int p) { if (p) p--; while (p && (s[p] & 0xc0) == 0x80) p--; return p; }
static int width(const char *s, int a, int z) {
	char b[LEN];
	memcpy(b, s + a, z - a);
	b[z - a] = 0;
	return text_w(F_REG, 15, b);
}
static void wrap(const char *s, int room) { // coupe au dernier espace, ou au milieu d'un mot trop long
	int a = 0, x = 0, space = -1;
	nrows = 0;
	rows[nrows++] = 0;
	for (int p = 0; s[p];) {
		int q = next(s, p);
		if (s[p] == '\n') { rows[nrows++] = a = q; x = 0; space = -1; p = q; continue; }
		x += width(s, p, q);
		if (x > room && s[p] != ' ' && p > a) {
			a = space > a ? space : p;
			rows[nrows++] = a;
			x = width(s, a, q);
			space = -1;
		}
		if (s[p] == ' ') space = q;
		p = q;
	}
}
static int row_of(int p) { int r = 0; while (r + 1 < nrows && rows[r + 1] <= p) r++; return r; }
static int row_end(const char *s, int r) { // position la plus a droite d'une ligne
	if (r + 1 >= nrows) return strlen(s);
	int z = rows[r + 1];
	return z > rows[r] && (s[z - 1] == '\n' || s[z - 1] == ' ') ? z - 1 : z;
}
static int at_x(const char *s, int r, int x) {
	int p = rows[r], z = row_end(s, r), acc = 0;
	while (p < z) {
		int q = next(s, p), cw = width(s, p, q);
		if (acc + cw / 2 > x) break;
		acc += cw;
		p = q;
	}
	return p;
}
static void remember(int kind) { // une etape par mot tape, une par collage ou effacement de selection
	if (kind && kind == lastkind) return;
	lastkind = kind;
	if (nundo == NUNDO) { memmove(undo, undo + 1, sizeof undo - LEN); memmove(upos, upos + 1, sizeof upos - sizeof *upos); nundo--; }
	strcpy(undo[nundo], note[cur].t);
	upos[nundo++] = caret;
}
static void changed(void) { note[cur].at = time(NULL); dirty = true; follow = true; }
static void insert(const char *s, size_t n, int kind) {
	char *t = note[cur].t;
	int a = imin(caret, anchor), z = imax(caret, anchor), len = strlen(t);
	if (!n && a == z) return;
	remember(a == z ? kind : 0);
	while (n && len - (z - a) + (int)n > LEN - 1) { n--; while (n && (s[n] & 0xc0) == 0x80) n--; }
	memmove(t + a + n, t + z, len - z + 1);
	memcpy(t + a, s, n);
	caret = anchor = a + n;
	changed();
}
static void paste(void) {
	const char *c = clip_get();
	char b[LEN];
	size_t n = 0;
	for (; *c && n < LEN - 1; c++) if (*c != '\r' && *c != 0x1e) b[n++] = *c;
	if (n) insert(b, n, 0);
}
static void copy(void) { int a = imin(caret, anchor), z = imax(caret, anchor); if (z > a) clip_set(note[cur].t + a, z - a); }
static void command(int c) {
	if (c == C_CUT) { copy(); insert("", 0, 0); }
	else if (c == C_COPY) copy();
	else if (c == C_PASTE) paste();
	else if (c == C_ALL_) { anchor = 0; caret = strlen(note[cur].t); }
}

// --- notes et fenetres ---------------------------------------------------------------------------
static const App app_note;
static int index_of(int id) { for (int i = 0; i < nn; i++) if (note[i].id == id) return i; return -1; }
static bool blank(int i) { return !note[i].t[strspn(note[i].t, " \n")]; }
static int slot_of(const Win *w) { for (int k = 0; k < NW; k++) if (eds[k] && eds[k]->w == w) return k; return -1; }
static bool select_(const Win *w) { // la fenetre traitee et sa note
	int k = slot_of(w);
	E = k < 0 ? NULL : eds[k];
	cur = E ? index_of(E->id) : -1;
	return cur >= 0;
}
static void refresh(void) {
	wm_damage_app(&app_pensebete);
	for (int k = 0; k < NW; k++) if (eds[k] && !eds[k]->w->min) wm_damage(eds[k]->w->r);
}
static void forget(int k) { // la fenetre s'en va
	if (menu_w == eds[k]->w) menu.on = false, menu_w = NULL;
	if (ask_w == eds[k]->w) ask.on = false, ask_w = NULL;
	free(eds[k]);
	eds[k] = NULL;
	E = NULL;
}
static void drop(int i) {
	for (int k = 0; k < NW; k++) if (eds[k] && eds[k]->id == note[i].id) { Win *w = eds[k]->w; forget(k); wm_close(w); }
	memmove(note + i, note + i + 1, (--nn - i) * sizeof *note);
	dirty = true;
	pensebete_flush();
	refresh();
}
static void show(int i) {
	int free_ = -1, open_ = 0;
	for (int k = 0; k < NW; k++) {
		if (eds[k] && eds[k]->id == note[i].id) { wm_show(eds[k]->w); return; }
		if (eds[k]) open_++;
		else if (free_ < 0) free_ = k;
	}
	Ed *e = free_ < 0 ? NULL : calloc(1, sizeof *e);
	Win *list_ = wm_win(&app_pensebete);
	Win *w = e ? wm_free_open(&app_note, "Pense-bête", "pensebete", 320, 320) : NULL;
	if (!w) { free(e); toast(I_WARN, "Pense-bêtes", "Trop de notes ouvertes : fermez-en une."); return; }
	w->fixed = false; // redimensionnable, reductible
	e->w = w;
	e->id = note[i].id;
	E = e;
	caret = anchor = strlen(note[i].t);
	follow = true;
	eds[free_] = e;
	if (list_ && list_->open) // a cote de la liste, en escalier
		wm_place(w, rect(iclamp(list_->r.x + list_->r.w + 12 + open_ * 32, 0, imax(0, W - 320)), iclamp(list_->r.y + open_ * 32, 0, imax(0, H - BAR - 320)), 320, 320));
}
static void add(void) {
	if (nn == NN) { toast(I_WARN, "Pense-bêtes", "Trop de notes : supprimez-en une."); return; }
	memmove(note + 1, note, nn++ * sizeof *note);
	note[0] = (Note){.at = time(NULL), .id = ++lastid};
	dirty = true;
	show(0);
	refresh();
}
static void ask_delete(Win *w, int i) {
	if (blank(i)) { drop(i); return; }
	doomed = note[i].id;
	ask_w = w;
	ask_open(&ask, 0, "Supprimer cette note ?", "Son texte sera perdu.", "Supprimer", true);
}

// --- dessin ------------------------------------------------------------------------------------
static void draw_list(Win *w, Rect r) {
	ui_button(r.x + 12, r.y + 10, "Nouvelle note", B_PRIMARY, nn < NN, Z_NEW, 0);
	Rect v = rect(r.x, r.y + 52, r.w, r.h - 52);
	ui_scroll(w, v, nn * (CARD + 8) + 8);
	Rect old = gfx_clip(v);
	for (int i = 0; i < nn; i++) {
		Rect c = rect(r.x + 12, v.y + i * (CARD + 8) - w->scroll, r.w - 24, CARD), seen = intersect(c, v);
		if (empty(seen)) continue;
		bool hot = ui_zone(seen, Z_OPEN, i);
		fill_round(c, 8, C_ALL, hot ? T.hover : T.panel);
		stroke_round(c, 8, T.line);
		char when[24];
		struct tm t, n;
		time_t now_ = time(NULL);
		localtime_r(&note[i].at, &t);
		localtime_r(&now_, &n);
		strftime(when, sizeof when, t.tm_yday == n.tm_yday && t.tm_year == n.tm_year ? "%H:%M" : "%d/%m/%Y", &t);
		text(rect(c.x + 12, c.y + 6, c.w - 60, 20), LEFT, F_REG, 12, T.dim, when);
		const char *s = note[i].t + strspn(note[i].t, "\n");
		for (int l = 0; l < 3 && *s; l++) {
			char b[200];
			int len = strcspn(s, "\n"), k = imin(len, sizeof b - 1);
			while (k && (s[k] & 0xc0) == 0x80) k--;
			snprintf(b, sizeof b, "%.*s", k, s);
			text(rect(c.x + 12, c.y + 28 + l * 19, c.w - 24, 19), LEFT, F_REG, 14, T.text, b);
			s += len;
			if (*s) s++;
		}
		Rect del = rect(c.x + c.w - 36, c.y + 4, 28, 26);
		if (hot || ui_zone(del, Z_DEL, i)) { ui_icon_button(del, I_TRASH, true, Z_DEL, i); ui_tip(del, "Supprimer"); }
	}
	gfx_unclip(old);
	if (!nn) text(rect(r.x, v.y + 60, r.w, 24), CENTER, F_REG, 14, T.dim, broken ? "Le fichier des notes est illisible." : "Aucune note.");
}
static void draw_text(Win *w, Rect r) {
	const char *s = note[cur].t;
	area = rect(r.x + 12, r.y + 10, r.w - 24, r.h - 18);
	wrap(s, area.w);
	if (follow) {
		follow = false;
		int y = row_of(caret) * LINE;
		w->scroll = iclamp(w->scroll, y + LINE - area.h, y);
	}
	ui_scroll(w, rect(r.x, area.y, r.w, area.h), nrows * LINE);
	Rect old = gfx_clip(area);
	int a = imin(caret, anchor), z = imax(caret, anchor);
	for (int i = w->scroll / LINE; i < nrows; i++) {
		int y = area.y + i * LINE - w->scroll, b = rows[i], e = i + 1 < nrows ? rows[i + 1] : (int)strlen(s);
		if (y >= area.y + area.h) break;
		if (z > a && a < e && z > b) {
			int x0 = width(s, b, imax(a, b)), x1 = width(s, b, imin(z, e));
			fill(rect(area.x + x0, y, imax(x1 - x0, 4), LINE), T.pick);
		}
		char line_[LEN];
		int k = e - b - (e > b && s[e - 1] == '\n');
		memcpy(line_, s + b, k);
		line_[k] = 0;
		text(rect(area.x, y, area.w + 40, LINE), LEFT, F_REG, 15, T.text, line_);
	}
	int cr = row_of(caret);
	fill(rect(area.x + width(s, rows[cr], caret), area.y + cr * LINE - w->scroll + 2, 2, LINE - 4), T.text);
	gfx_unclip(old);
	if (!*s) text(rect(area.x + 6, area.y, area.w, LINE), LEFT, F_REG, 15, T.dim, "Prenez une note…");
}
static void overlays(Win *w, Rect r) {
	if (menu_w == w) menu_draw(&menu, r, Z_MENU);
	if (ask_w == w) ask_draw(&ask, r, Z_ASK);
}
static void draw(Win *w, Rect r) { // la liste
	load();
	fill_round(r, 8, C_BL | C_BR, T.surface);
	draw_list(w, r);
	overlays(w, r);
}
static void draw_note(Win *w, Rect r) {
	fill_round(r, w->max ? 0 : 8, C_BL | C_BR, T.surface);
	if (select_(w)) draw_text(w, r);
	overlays(w, r);
}
static void title(Win *w, Rect r) { // nouvelle note et suppression dans la barre de titre
	Rect a = rect(r.x + 4, r.y + 4, 36, r.h - 8), b = rect(r.x + 44, r.y + 4, 36, r.h - 8);
	ui_icon_button(a, I_ADD, true, Z_NEW, 0);
	ui_icon_button(b, I_TRASH, true, Z_DEL, 0);
	ui_tip(a, "Nouvelle note (Ctrl+N)");
	ui_tip(b, "Supprimer la note (Ctrl+D)");
	(void)w;
}

// --- entrees -----------------------------------------------------------------------------------
static void answer(int a) {
	int i = index_of(doomed);
	if (a != A_NONE) ask_w = NULL, doomed = 0;
	if (a == A_OK && i >= 0) drop(i);
}
static void action(Win *w, int id, int arg) { // la liste
	if (id == Z_ASK) answer(ask_pick(&ask, arg));
	else if (id == Z_NEW) add();
	else if (id == Z_OPEN && arg < nn) show(arg);
	else if (id == Z_DEL && arg < nn) ask_delete(w, arg);
	wm_damage_all();
}
static bool key(Win *w, Key k) {
	if (ask.on && ask_w == w) answer(ask_key(&ask, k));
	else if ((k.mods & M_CTRL) && lower_sym(k.sym) == XKB_KEY_n) add();
	else return false;
	wm_damage_all();
	return true;
}
static void note_action(Win *w, int id, int arg) {
	if (!select_(w)) return;
	if (id == Z_ASK) answer(ask_pick(&ask, arg));
	else if (id == Z_MENU) { int c = menu_pick(&menu, arg); if (c) command(c); }
	else if (id == Z_NEW) add();
	else if (id == Z_DEL) ask_delete(w, cur);
	refresh();
}
static void mouse(Win *w, int x, int y, int what) {
	if (!select_(w) || (ask.on && ask_w == w) || (menu.on && menu_w == w)) return;
	int r = iclamp((y - area.y + w->scroll) / LINE, 0, nrows - 1);
	if (what == MS_DOWN && inside(area, x, y)) {
		caret = at_x(note[cur].t, r, x - area.x);
		if (!(held_mods() & M_SHIFT)) anchor = caret;
		dragging = true;
		lastkind = 0;
	} else if (what == MS_MOVE && dragging) { caret = at_x(note[cur].t, r, x - area.x); follow = true; }
	else if (what == MS_UP) dragging = false;
	else if (what == MS_RIGHT && inside(area, x, y)) {
		bool sel = caret != anchor;
		menu_w = w;
		menu_open(&menu, x, y);
		menu_add(&menu, "Couper", C_CUT, sel);
		menu_add(&menu, "Copier", C_COPY, sel);
		menu_add(&menu, "Coller", C_PASTE, *clip_get());
		menu_add(&menu, NULL, 0, false);
		menu_add(&menu, "Tout sélectionner", C_ALL_, *note[cur].t);
	} else return;
	wm_damage(w->r);
}
static bool note_key(Win *w, Key k) {
	if (!select_(w)) return false;
	bool ctrl = k.mods & M_CTRL, shift = k.mods & M_SHIFT, enter = k.sym == XKB_KEY_Return || k.sym == XKB_KEY_KP_Enter;
	uint32_t s = lower_sym(k.sym);
	if (ask.on && ask_w == w) answer(ask_key(&ask, k));
	else if (menu.on && menu_w == w) { int c = menu_key(&menu, k); if (c > 0) command(c); }
	else if (ctrl && s == XKB_KEY_n) add();
	else if (ctrl && s == XKB_KEY_d) ask_delete(w, cur);
	else if (ctrl && s == XKB_KEY_w) wm_request_close(w);
	else if (ctrl && s == XKB_KEY_a) command(C_ALL_);
	else if (ctrl && s == XKB_KEY_c) copy();
	else if (ctrl && s == XKB_KEY_x) command(C_CUT);
	else if (ctrl && s == XKB_KEY_v) paste();
	else if (ctrl && s == XKB_KEY_z) {
		if (nundo) { strcpy(note[cur].t, undo[--nundo]); caret = anchor = upos[nundo]; lastkind = 0; changed(); }
	} else if (s == XKB_KEY_Left || s == XKB_KEY_Right || s == XKB_KEY_Up || s == XKB_KEY_Down || s == XKB_KEY_Home || s == XKB_KEY_End) {
		const char *t = note[cur].t;
		int r = row_of(caret), x = width(t, rows[r], caret);
		if (s == XKB_KEY_Left) caret = !shift && caret != anchor ? imin(caret, anchor) : prev(t, caret);
		else if (s == XKB_KEY_Right) caret = !shift && caret != anchor ? imax(caret, anchor) : next(t, caret);
		else if (s == XKB_KEY_Up) caret = r ? at_x(t, r - 1, x) : 0;
		else if (s == XKB_KEY_Down) caret = r + 1 < nrows ? at_x(t, r + 1, x) : (int)strlen(t);
		else if (s == XKB_KEY_Home) caret = ctrl ? 0 : rows[r];
		else caret = ctrl ? (int)strlen(t) : row_end(t, r);
		if (!shift) anchor = caret;
		lastkind = 0;
		follow = true;
	} else if (s == XKB_KEY_BackSpace || s == XKB_KEY_Delete) {
		const char *t = note[cur].t;
		if (caret == anchor) anchor = s == XKB_KEY_Delete ? next(t, caret) : prev(t, caret);
		insert("", 0, 0);
	} else if (enter) insert("\n", 1, 0);
	else if (!ctrl && !(k.mods & M_ALT) && k.cp >= 32 && k.cp != 127) {
		char u[8];
		insert(u, utf8_put(u, k.cp), k.cp == ' ' ? 2 : 1);
	} else return false;
	refresh();
	return true;
}
static void wheel(Win *w, int n) { w->scroll = iclamp(w->scroll - n * 3 * LINE, 0, w->scroll_max); }
static void tick(Win *w) { (void)w; pensebete_flush(); }
static void closed(Win *w) { if (ask_w == w) ask.on = false, ask_w = NULL; pensebete_flush(); }
static void note_closed(Win *w) { // une note restee vide ne s'entasse pas
	int k = slot_of(w);
	if (k < 0) return;
	int i = index_of(eds[k]->id);
	forget(k);
	if (i >= 0 && blank(i)) drop(i);
	pensebete_flush();
}
static const App app_note = {.img = "pensebete", .name = "Pense-bête", .icon = I_EDIT, .tile = 0xffb59a2e, .min_w = 240, .min_h = 180, .group = &app_pensebete,
	.draw = draw_note, .title = title, .action = note_action, .key = note_key, .mouse = mouse, .wheel = wheel, .tick = tick, .close = note_closed};
const App app_pensebete = {.img = "pensebete", .name = "Pense-bêtes", .words = "note memo post-it sticky notes", .icon = I_EDIT, .tile = 0xffb59a2e,
	.w = 360, .h = 500, .min_w = 280, .min_h = 320, .draw = draw, .action = action, .key = key, .wheel = wheel, .tick = tick, .close = closed};
