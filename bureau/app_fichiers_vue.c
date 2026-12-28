// Explorateur : dessin. Onglets dans la barre de titre, navigation, barre de commandes, volet, vues.
#include "app_fichiers_int.h"

#define HEAD 30 // titre d'un groupe
#define PANE 290
#define LIST_W 250
#define LIST_H 28

Rect listr, sider;

static const char *where_of(const Ent *e, char *b) {
	if (e->label && e->label[0] == '/') path_dir(b, e->label); else snprintf(b, PATH_MAX, "%s", e->dir ? e->dir : "");
	return b;
}
static bool home(void) { return !strcmp(path, V_HOME); }
static bool pc(void) { return !strcmp(path, V_PC); }
static int quick_count(void) { int q = 0; while (q < n_ent && !ent[q].sect) q++; return q; }

int columns_of(int out[K_N], int wd[K_N], int room) {
	bool tr = in_trash(), h = home();
	bool has[K_N] = {true, tr || deep || h, true, !h, !h};
	static const int drop[] = {K_TYPE, K_WHERE, K_SIZE, K_DATE};
	int rest = 0;
	for (int i = 1; i < K_N; i++) rest += has[i] ? colw[i] : 0;
	for (int i = 0; i < 4 && rest > room - 190; i++) if (has[drop[i]]) has[drop[i]] = false, rest -= colw[drop[i]];
	int name = colw[K_NAME] ? colw[K_NAME] : iclamp(room - rest - 16, 180, 520), k = 0;
	static const int order[K_N] = {K_NAME, K_WHERE, K_DATE, K_TYPE, K_SIZE}, order_home[K_N] = {K_NAME, K_DATE, K_WHERE, K_TYPE, K_SIZE};
	for (int i = 0; i < K_N; i++) {
		int c = (h ? order_home : order)[i];
		if (!has[c]) continue;
		out[k] = c; wd[k++] = c == K_NAME ? name : colw[c];
	}
	return k;
}
static int row_width(void) {
	int c[K_N], wd[K_N], k = columns_of(c, wd, listr.w - 16), t = 0;
	for (int i = 0; i < k; i++) t += wd[i];
	return imin(t, listr.w - 12);
}
static bool sideways(void) { return view_mode == V_LIST && !ngroups && !home() && !pc(); }
// Cases des affichages en grille (la Liste en devient une quand elle est regroupee).
static const short cell[V_N][2] = {[V_BIG] = {128, 152}, [V_XL] = {216, 248}, [V_MEDIUM] = {100, 108}, [V_SMALL] = {230, 26}, [V_LIST] = {LIST_W, LIST_H}, [V_TILES] = {264, 68}};
static int row_h(void) { return view_mode == V_CONTENT ? 56 : ROW; }
static bool gridded(void) { return view_mode != V_DETAILS && view_mode != V_CONTENT; }
static Rect flat(int k, int rw) { // k-ieme element d'un groupe (ou du dossier)
	if (!gridded()) return rect(0, k * row_h(), view_mode == V_CONTENT ? listr.w - 12 : rw, row_h() - 2);
	if (sideways()) { int rows = imax(1, (listr.h - 14) / LIST_H); return rect(k / rows * LIST_W, k % rows * LIST_H, LIST_W - 8, LIST_H - 2); }
	int cw = cell[view_mode][0], ch = cell[view_mode][1], cols = imax(1, (listr.w - 12) / cw);
	return rect(k % cols * cw, k / cols * ch, cw - 4, ch - (ch > 40 ? 4 : 2));
}
static int block_h(int count, int rw) { Rect r = flat(count - 1, rw); return r.y + r.h + 6; }
// Position d'un element dans le contenu, sans defilement.
static Rect place_of(int i, int q, int rw) {
	if (home()) {
		int cols = imax(1, (listr.w - 12) / 220), tw = (listr.w - 12 - (cols - 1) * 8) / cols;
		if (i < q) return rect(i % cols * (tw + 8), 36 + i / cols * 68, tw, 60);
		int y = 36 + (q + cols - 1) / cols * 68 + 72;
		return rect(0, y + (i - q) * ROW, rw, ROW - 2);
	}
	if (pc()) {
		int cols = imax(1, (listr.w - 12) / 300), tw = imin(360, (listr.w - 12 - (cols - 1) * 10) / cols);
		return rect(i % cols * (tw + 10), 40 + i / cols * 86, tw, 76);
	}
	if (!ngroups) return flat(i, rw);
	int y = 0, g = 0;
	while (g < ngroups - 1 && i >= groups[g].start + groups[g].count) y += HEAD + block_h(groups[g++].count, rw);
	Rect r = flat(i - groups[g].start, rw);
	r.y += y + HEAD;
	return r;
}
Rect item_rect(Win *w, int i) {
	Rect r = place_of(i, home() ? quick_count() : 0, row_width());
	r.x += listr.x; r.y += listr.y;
	if (sideways()) r.x -= w->scroll; else r.y -= w->scroll;
	return r;
}
int item_at(Win *w, int x, int y) {
	if (!inside(listr, x, y)) return -1;
	int q = home() ? quick_count() : 0, rw = row_width();
	int cx = x - listr.x + (sideways() ? w->scroll : 0), cy = y - listr.y + (sideways() ? 0 : w->scroll);
	for (int i = 0; i < n_ent; i++) if (inside(place_of(i, q, rw), cx, cy)) return i;
	return -1;
}
void show_item(Win *w, int i) {
	if (i < 0 || i >= n_ent || listr.h <= 0) return;
	Rect r = place_of(i, home() ? quick_count() : 0, row_width());
	if (sideways()) w->scroll = iclamp(w->scroll, imax(0, r.x + r.w - listr.w), r.x);
	else {
		int top = r.y;
		for (int g = 0; g < ngroups; g++) if (groups[g].start == i) top -= HEAD; // avec le titre de son groupe
		w->scroll = iclamp(w->scroll, imax(0, r.y + r.h - listr.h), imax(0, top));
	}
}

// --- barre de titre : les onglets ------------------------------------------------------
static const char *tab_pic(const char *p) {
	if (p[0] == '/' && zip_split(p, NULL, NULL)) return "f-archive";
	if (disk_path(p)) return "f-usb";
	return !strcmp(p, V_HOME) ? "fichiers" : !strcmp(p, V_PC) ? "ordinateur" : !strcmp(p, TRASH_F) ? "corbeille" : folder_pic(p);
}
void vue_title(Win *w, Rect r) {
	(void)w;
	int tw = iclamp((r.w - 60) / ntab, 60, 220), x = r.x + 8;
	for (int i = 0; i < ntab; i++, x += tw) {
		Rect t = rect(x, r.y + 5, tw - 2, r.h - 5);
		bool on = i == at_tab, h = ui_zone(t, on ? Z_TABH : Z_TAB, i);
		if (on) { fill_round(t, 7, C_TL | C_TR, T.surface); fill(rect(t.x, r.y + r.h - 1, t.w, 1), T.surface); }
		else if (h || drop_tab == i) fill_round(rect(t.x, t.y, t.w, t.h - 4), 6, C_ALL, T.hover);
		if (drop_tab == i) stroke_round(rect(t.x, t.y, t.w, t.h - 4), 6, T.accent);
		const char *p = tab_path(i);
		picture(tab_pic(p), t.x + 18, t.y + t.h / 2, 20);
		bool cross = tw >= 96 || on;
		if (tw >= 70) text(rect(t.x + 34, t.y, t.w - 34 - (cross ? 30 : 6), t.h), LEFT, F_REG, 13, on ? T.text : T.dim, title_of(p));
		if (cross) {
			Rect c = rect(t.x + t.w - 28, t.y + (t.h - 22) / 2, 22, 22);
			if (ui_zone(c, Z_TABX, i)) fill_round(c, 5, C_ALL, T.line);
			icon(I_CLOSE, c.x + 11, c.y + 11, 12, T.text);
		}
	}
	Rect plus = rect(x + 4, r.y + 7, 30, 26);
	if (ui_zone(plus, Z_TABNEW, 0)) fill_round(plus, 5, C_ALL, T.hover);
	line(plus.x + 10, plus.y + 13, plus.x + 20, plus.y + 13, 1.4f, T.text);
	line(plus.x + 15, plus.y + 8, plus.x + 15, plus.y + 18, 1.4f, T.text);
}

// --- champ de saisie avec curseur et selection ---------------------------------------------
static void edit_draw(Rect r, const char *hint) {
	ui_zone(r, Z_INPUT, 0);
	fill_round(r, 5, C_ALL, T.field);
	stroke_round(r, 5, T.accent);
	Rect in = rect(r.x + 8, r.y + 1, r.w - 16, r.h - 2);
	char b[PATH_MAX];
	int a = imin(edit.anc, edit.cur), z = imax(edit.anc, edit.cur);
	snprintf(b, sizeof b, "%.*s", edit.cur, edit.s);
	int cx = text_w(F_REG, 14, b), shift = imax(0, cx + 4 - in.w), x = in.x - shift;
	Rect old = gfx_clip(in);
	if (z > a) {
		snprintf(b, sizeof b, "%.*s", a, edit.s);
		int xa = x + text_w(F_REG, 14, b);
		snprintf(b, sizeof b, "%.*s", z, edit.s);
		fill(rect(xa, r.y + 5, x + text_w(F_REG, 14, b) - xa, r.h - 10), theme_light ? 0x40000000 : 0x50ffffff);
	}
	if (edit.s[0]) text_at(F_REG, 14, x, r.y + (r.h + 10) / 2, T.text, edit.s);
	else text(in, LEFT, F_REG, 14, T.dim, hint);
	fill(rect(x + cx, r.y + (r.h - 18) / 2, 1, 18), T.text);
	gfx_unclip(old);
	fill(rect(r.x + 2, r.y + r.h - 2, r.w - 4, 2), T.accent);
}

// --- fil d'Ariane -----------------------------------------------------------------------
static void crumbs(Rect r) {
	bool h = ui_zone(r, Z_PATH, 0);
	fill_round(r, 5, C_ALL, T.field);
	stroke_round(r, 5, h ? T.line : T.edge);
	struct { int arg; char lab[64]; int w; } c[66];
	int k = 0;
#define ADD(a, ...) (c[k].arg = (a), snprintf(c[k].lab, sizeof c[k].lab, __VA_ARGS__), c[k].w = imin(220, text_w(F_REG, 14, c[k].lab) + 16), k++)
	if (home()) ADD(-2, "Accueil");
	else if (pc()) ADD(-1, "Ce PC");
	else if (in_trash()) ADD(strlen(TRASH_F), "Corbeille");
	else {
		ADD(-1, "Ce PC");
		int from = 0;
		if (!strncmp(path, "/mnt/bulk", 9) && (!path[9] || path[9] == '/')) { ADD(9, "Second disque"); from = 9; }
		else if (disk_path(path)) {
			char d[64];
			from = 9 + strcspn(path + 9, "/");
			snprintf(d, sizeof d, "%.*s", from, path);
			ADD(from, "%s", title_of(d));
		}
		else if (!strncmp(path, "/data/windows", 13) && (!path[13] || path[13] == '/')) { ADD(13, "Disque C:"); from = 13; }
		else if (!strncmp(path, "/data", 5) && (!path[5] || path[5] == '/')) { ADD(5, "Données"); from = 5; }
		else { ADD(1, "Système"); from = 0; }
		for (const char *p = path + from; *p && k < 64;) {
			while (*p == '/') p++;
			int l = strcspn(p, "/");
			if (!l) break;
			ADD((int)(p - path) + l, "%.*s", l, p);
			p += l;
		}
	}
#undef ADD
	int total = 0, from = 0;
	for (int i = 0; i < k; i++) total += c[i].w + 14;
	while (from < k - 1 && total > r.w - 44) total -= c[from++].w + 14;
	Rect old = gfx_clip(inset(r, 2));
	int x = r.x + 8;
	picture(tab_pic(path), x + 10, r.y + r.h / 2, 20);
	x += 28;
	for (int i = from; i < k; i++) {
		if (i > from) { icon(I_RIGHT, x + 7, r.y + r.h / 2, 12, T.dim); x += 14; }
		Rect b = rect(x, r.y + 4, imin(c[i].w, r.x + r.w - x - 4), r.h - 8);
		bool hb = ui_zone(intersect(b, r), Z_CRUMBH, c[i].arg), dr = drop_crumb > 0 && drop_crumb == c[i].arg;
		if (hb || dr) fill_round(b, 5, C_ALL, T.hover);
		if (dr) stroke_round(b, 5, T.accent);
		text(b, CENTER, F_REG, 14, T.text, c[i].lab);
		x += c[i].w;
	}
	gfx_unclip(old);
}

// --- barre de commandes -------------------------------------------------------------------
static int cbtn(int x, int y, int ic, const char *label, bool chevron, bool on, int cmd) {
	int wd = 12 + (ic >= 0 ? 24 : 0) + text_w(F_REG, 14, label) + (chevron ? 18 : 0) + 8;
	Rect b = rect(x, y, wd, 32);
	if (on && ui_zone(b, Z_CMD, cmd)) fill_round(b, 5, C_ALL, ui_pressed(b, Z_CMD, cmd) ? T.line : T.hover);
	int tx = x + 10;
	if (ic >= 0) { icon(ic, tx + 9, y + 16, 18, on ? T.text : T.line); tx += 26; }
	text(rect(tx, y, wd, 32), LEFT, F_REG, 14, on ? T.text : T.dim, label);
	if (chevron) icon(I_DOWN, x + wd - 14, y + 17, 12, T.dim);
	return wd + 2;
}
static int cicon(int x, int y, enum Icon ic, bool on, int cmd) { ui_icon_button(rect(x, y, 36, 32), ic, on, Z_CMD, cmd); return 38; }
static int csep(int x, int y) { fill(rect(x + 4, y + 6, 1, 20), T.line); return 10; }
static void commands(Rect r) {
	int x = r.x + 8, y = r.y + 4, k = nsel(), end = r.x + r.w - 8, q = first_sel();
	bool tr = in_trash(), virt = home() || pc(), busy = ops_busy(), here = !virt && !tr && !zipped, wide = r.w >= 700;
	if (tr) {
		x += cbtn(x, y, I_TRASH, wide ? "Vider la corbeille" : "Vider", false, n_ent && !busy, C_EMPTY);
		x += cbtn(x, y, I_RESTOREF, "Restaurer", false, k && !busy, C_RESTORE);
		x += csep(x, y);
		x += cicon(x, y, I_CLOSE, k && !busy, C_DELETE);
	} else {
		x += cbtn(x, y, I_ADD, "Nouveau", true, here, M_NEW);
		x += csep(x, y);
		x += cicon(x, y, I_CUT, k && !virt && !zipped, C_CUT);
		x += cicon(x, y, I_COPY, k, C_COPY);
		x += cicon(x, y, I_PASTE, presse_liste(NULL, NULL) && !busy && here, C_PASTE);
		x += cicon(x, y, I_RENAME, k >= 1 && here, C_RENAME);
		x += cicon(x, y, I_TRASH, k && !busy && !virt && !zipped, C_TRASH);
	}
	if (x + 200 <= end) {
		x += csep(x, y);
		x += cbtn(x, y, -1, "Trier", true, !virt, M_SORT);
		x += cbtn(x, y, wide ? I_LIST : -1, "Afficher", true, !virt, M_VIEW);
	}
	if (x + 36 <= end) x += cicon(x, y, I_MORE, true, M_MORE);
	int t = k == 1 && q >= 0 && !ent[q].isdir ? ent[q].type : -1;
	if (((here && t >= 0 && ftype_at(t)->open == O_ARCH) || zipped) && x + 140 <= end) { x += csep(x, y); cbtn(x, y, I_ARCHIVE, "Extraire tout", false, !busy, C_EXTRACT); }
}

// --- volet de navigation ----------------------------------------------------------------------
static void side(Rect r) {
	static char seen[PATH_MAX];
	int gaps = 0, total = 0, at = -1;
	for (int i = 0; i < nplaces; i++) {
		gaps += places[i].gap;
		if (at < 0 && !strcmp(path, places[i].path)) at = i;
	}
	// les lignes se serrent un peu avant qu'il faille defiler
	int step = iclamp((r.h - 16 - gaps * 13) / imax(1, nplaces), 28, 32);
	total = 12 + nplaces * step + gaps * 13;
	sider = r;
	if (at >= 0 && strcmp(seen, path)) { // nouveau dossier : sa ligne est amenee dans le volet
		int y = 6 + at * step;
		for (int i = 0; i <= at; i++) y += places[i].gap * 13;
		side_scroll = iclamp(side_scroll, y + step - r.h, y);
	}
	snprintf(seen, sizeof seen, "%s", path);
	side_scroll = iclamp(side_scroll, 0, imax(0, total - r.h));
	Rect old = gfx_clip(r);
	int y = r.y + 6 - side_scroll;
	for (int i = 0; i < nplaces; i++) {
		const Place *p = &places[i];
		if (p->gap) { fill(rect(r.x + 14, y + 5, r.w - 28, 1), T.line); y += 13; }
		Rect b = rect(r.x + 6, y, r.w - 12, step - 2);
		y += step;
		if (b.y + b.h <= r.y || b.y >= r.y + r.h) continue;
		bool h = ui_zone(intersect(b, r), Z_SIDEH, i), on = !strcmp(path, p->path);
		if (on) { fill_round(b, 5, C_ALL, T.soft); fill_round(rect(b.x, b.y + 6, 3, b.h - 12), 1, C_ALL, T.accent); }
		else if (h || drop_side == i) fill_round(b, 5, C_ALL, T.hover);
		if (drop_side == i) stroke_round(b, 5, T.accent);
		int x = b.x + 6 + imin(p->depth, 6) * 12, cy = b.y + b.h / 2;
		if (p->kids) {
			Rect t = rect(x - 2, cy - 9, 18, 18);
			if (ui_zone(intersect(t, r), Z_TWIST, i)) fill_round(t, 4, C_ALL, T.line);
			icon(p->open ? I_DOWN : I_RIGHT, x + 7, cy, 10, T.dim);
		}
		picture(p->pic, x + 26, cy, 20);
		int end = b.x + b.w - 4;
		if (p->eject) {
			Rect e = rect(end - 22, cy - 11, 22, 22);
			if (ui_zone(intersect(e, r), Z_EJECT, i)) fill_round(e, 4, C_ALL, T.line);
			for (int k = 0; k < 5; k++) fill(rect(e.x + 11 - k, e.y + 6 + k, 2 * k + 1, 1), T.text);
			fill(rect(e.x + 6, e.y + 14, 11, 2), T.text);
			end -= 24;
		} else if (p->pinned) { icon(I_PIN, end - 8, cy, 12, T.dim); end -= 16; }
		text(rect(x + 40, b.y, end - x - 40, b.h), LEFT, on ? F_BOLD : F_REG, 13, T.text, p->name);
	}
	if (total > r.h) {
		int len = imax(24, r.h * r.h / total);
		fill_round(rect(r.x + r.w - 4, r.y + (r.h - len) * side_scroll / (total - r.h), 3, len), 1, C_ALL, T.dim);
	}
	gfx_unclip(old);
}

// --- contenu -----------------------------------------------------------------------------------
static void date(char *b, size_t k, time_t t) { strftime(b, k, "%d/%m/%Y %H:%M", localtime(&t)); }
static void item_icon(int i, int cx, int cy, int size) {
	const Ent *e = &ent[i];
	char full[PATH_MAX];
	const char *pic = e->pic ? e->pic : e->isdir && ent_path(full, i) ? folder_pic(full) : fichiers_pic(ent_label(e), e->isdir);
	if (!picture(pic, cx, cy, size)) icon(e->isdir ? I_FOLDER : I_FILE, cx, cy, size, T.dim);
	if (e->link) { // petite fleche de raccourci
		Rect b = rect(cx - size / 2, cy + size / 2 - 9, 10, 10);
		fill_round(b, 2, C_ALL, 0xffffffff);
		line(b.x + 3, b.y + 7, b.x + 7, b.y + 3, 1.2f, 0xff202020); line(b.x + 4, b.y + 3, b.x + 7, b.y + 3, 1.2f, 0xff202020); line(b.x + 7, b.y + 3, b.x + 7, b.y + 6, 1.2f, 0xff202020);
	}
}
static bool dimmed(int i) { return ent[i].name[0] == '.' || is_cut(i); }
static void highlight(int i, Rect l, bool hover) {
	if (ent[i].sel) fill_round(l, 4, C_ALL, T.soft); else if (hover) fill_round(l, 4, C_ALL, T.hover);
	if (drop_item == i) { fill_round(l, 4, C_ALL, T.hover); stroke_round(l, 4, T.accent); }
	else if (i == cur && ent[i].sel) stroke_round(l, 4, T.edge);
}
// Deux lignes centrees, coupees aux espaces quand c'est possible.
static void two_lines(Rect r, Color c, const char *s, bool all) {
	if (text_w(F_REG, 13, s) <= r.w) { text(rect(r.x, r.y, r.w, 18), CENTER, F_REG, 13, c, s); return; }
	char a[NAME_MAX * 2 + 8];
	int end = 0, cut = 0;
	while (s[end]) {
		int next = end;
		do next++; while ((s[next] & 0xc0) == 0x80);
		snprintf(a, sizeof a, "%.*s", next, s);
		if (text_w(F_REG, 13, a) > r.w) break;
		end = next;
		if (strchr(" _-.", s[end - 1])) cut = end;
	}
	if (cut > end / 2) end = cut;
	snprintf(a, sizeof a, "%.*s", end, s);
	text(rect(r.x, r.y, r.w, 18), CENTER, F_REG, 13, c, a);
	Rect b = rect(r.x, r.y + 17, r.w, 18);
	if (!all || text_w(F_REG, 13, s + end) <= r.w) text(b, CENTER, F_REG, 13, c, s + end);
	else text(b, LEFT, F_REG, 13, c, s + end);
}
// Miniature d'une image dans une case de side points (48, 96 ou 192) ; sinon l'icone de taille ico.
static void visual(int i, int cx, int cy, int side, int ico) {
	int tw, th;
	const uint32_t *t = NULL;
	char p[PATH_MAX];
	if (side >= 48 && !ent[i].isdir && !zipped && image_name(ent[i].name) && ent_path(p, i))
		t = side > THUMB ? thumb_get_big(p, ent[i].mtime, ent[i].size, &tw, &th) : thumb_get(p, ent[i].mtime, ent[i].size, &tw, &th);
	if (!t) { item_icon(i, cx, cy, ico); return; }
	static uint32_t half[THUMB / 2 * THUMB / 2];
	if (side < THUMB) { // moitie : moyenne de quatre points
		int w = imax(1, tw / 2), h = imax(1, th / 2);
		for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
			int x1 = imin(tw - 1, x * 2 + 1), y1 = imin(th - 1, y * 2 + 1);
			uint32_t a = t[y * 2 * tw + x * 2], b = t[y * 2 * tw + x1], c = t[y1 * tw + x * 2], d = t[y1 * tw + x1];
			uint32_t rb = ((a & 0xff00ff) + (b & 0xff00ff) + (c & 0xff00ff) + (d & 0xff00ff)) >> 2, ag = ((a >> 8 & 0xff00ff) + (b >> 8 & 0xff00ff) + (c >> 8 & 0xff00ff) + (d >> 8 & 0xff00ff)) >> 2;
			half[y * w + x] = (rb & 0xff00ff) | (ag & 0xff00ff) << 8;
		}
		t = half; tw = w; th = h;
	}
	blit(t, tw, th, cx - tw / 2, cy - th / 2, true);
	stroke_round(rect(cx - tw / 2 - 1, cy - th / 2 - 1, tw + 2, th + 2), 2, T.edge);
}
static void rename_field(Rect r) { edit_draw(rect(r.x, r.y, imax(r.w, 120), r.h), "Nom"); }
static void draw_row(int i, Rect l, const int *c, const int *wd, int k, Rect v) {
	bool h = ui_zone(intersect(l, v), Z_ROW, i);
	highlight(i, l, h);
	Color fg = dimmed(i) ? T.dim : T.text;
	int x = l.x;
	char b[PATH_MAX];
	for (int j = 0; j < k; x += wd[j], j++) {
		Rect cell = rect(x + 8, l.y, imin(wd[j] - 14, l.x + l.w - x - 8), l.h);
		if (cell.w <= 0) break;
		if (c[j] == K_NAME) {
			item_icon(i, x + 20, l.y + l.h / 2, 20);
			Rect n = rect(x + 38, l.y, wd[j] - 44, l.h);
			if (input == 1 && i == cur) rename_field(rect(n.x - 6, n.y, n.w, n.h));
			else text(n, LEFT, F_REG, 14, fg, ent_label(&ent[i]));
		} else if (c[j] == K_DATE) { date(b, sizeof b, ent[i].mtime); text(cell, LEFT, F_REG, 13, T.dim, b); }
		else if (c[j] == K_TYPE) text(cell, LEFT, F_REG, 13, T.dim, kind_of(&ent[i]));
		else if (c[j] == K_WHERE) text(cell, LEFT, F_REG, 13, T.dim, where_of(&ent[i], b));
		else if (!ent[i].isdir) { fmt_bytes(b, sizeof b, ent[i].size); text(cell, RIGHT, F_REG, 13, T.dim, b); }
	}
}
static void header(Rect r, const int *c, const int *wd, int k) {
	static const char *const l[K_N] = {"Nom", "Emplacement", "Modifié le", "Type", "Taille"};
	int x = r.x;
	for (int j = 0; j < k; x += wd[j], j++) {
		Rect h = rect(x, r.y, imin(wd[j], r.x + r.w - x), r.h);
		if (h.w <= 0) break;
		if (!home() && ui_zone(h, Z_SORT, c[j])) fill_round(h, 4, C_ALL, T.hover);
		const char *lab = l[c[j]];
		if (in_trash()) lab = c[j] == K_WHERE ? "Emplacement d'origine" : c[j] == K_DATE ? "Date de suppression" : lab;
		else if (deep && c[j] == K_WHERE) lab = "Dossier";
		char t[64];
		snprintf(t, sizeof t, "%s%s", lab, !home() && sortk == c[j] ? desc ? "  ↓" : "  ↑" : "");
		text(rect(h.x + 8, h.y, h.w - 14, h.h), c[j] == K_SIZE ? RIGHT : LEFT, F_REG, 13, T.dim, t);
		Rect sep = rect(x + wd[j] - 4, r.y, 8, r.h);
		bool hs = sep.x < r.x + r.w && ui_zone(sep, Z_COLSEP | UI_DRAG, c[j]);
		fill(rect(x + wd[j] - 1, r.y + 6, hs ? 2 : 1, r.h - 12), hs ? T.accent : T.line);
	}
}
static void content_(Win *w, Rect v) {
	int rw = row_width(), q = home() ? quick_count() : 0;
	int c[K_N], wd[K_N], k = columns_of(c, wd, v.w - 16);
	bool side_ = sideways();
	int total = 0;
	for (int i = 0; i < n_ent; i++) { Rect p = place_of(i, q, rw); total = imax(total, side_ ? p.x + p.w : p.y + p.h); }
	if (side_) {
		w->scroll_max = imax(0, total - v.w);
		w->scroll = iclamp(w->scroll, 0, w->scroll_max);
		if (w->scroll_max) {
			int len = imax(30, (int64_t)v.w * v.w / total), x = v.x + (int64_t)(v.w - len) * w->scroll / w->scroll_max;
			fill_round(rect(x, v.y + v.h - 7, len, 5), 2, C_ALL, T.dim);
		}
	} else ui_scroll(w, v, total + 8);
	Rect old = gfx_clip(v);
	int sx = side_ ? w->scroll : 0, sy = side_ ? 0 : w->scroll;
	if (home()) {
		text(rect(v.x + 4 - sx, v.y + 4 - sy, 300, 26), LEFT, F_BOLD, 14, T.text, "Accès rapide");
		int cols = imax(1, (v.w - 12) / 220), y = v.y - sy + 36 + (q + cols - 1) / cols * 68 + 8;
		text(rect(v.x + 4, y, 300, 26), LEFT, F_BOLD, 14, T.text, "Récents");
		header(rect(v.x, y + 32, rw, 28), c, wd, k);
		if (q == n_ent) text(rect(v.x, y + 72, v.w, 24), CENTER, F_REG, 13, T.dim, "Les fichiers que vous ouvrez apparaîtront ici.");
	}
	if (pc()) text(rect(v.x + 4, v.y + 6 - sy, 300, 26), LEFT, F_BOLD, 14, T.text, "Périphériques et lecteurs");
	for (int g = 0, y = v.y - sy; g < ngroups; y += HEAD + block_h(groups[g++].count, rw)) {
		if (y + HEAD < v.y || y > v.y + v.h) continue;
		char t[96];
		snprintf(t, sizeof t, "%s  (%d)", groups[g].label, groups[g].count);
		int tw = text_w(F_BOLD, 13, t);
		text(rect(v.x + 8, y + 2, v.w - 16, 24), LEFT, F_BOLD, 13, T.text, t);
		fill(rect(v.x + tw + 20, y + 14, imax(0, (gridded() ? v.w - 16 : rw) - tw - 24), 1), T.line);
	}
	for (int i = 0; i < n_ent; i++) {
		Rect l = place_of(i, q, rw);
		l.x += v.x - sx; l.y += v.y - sy;
		if (empty(intersect(l, v))) continue;
		ent_need(i);
		Color fg = dimmed(i) ? T.dim : T.text;
		if (home() && i < q) {
			bool h = ui_zone(intersect(l, v), Z_ROW, i);
			fill_round(l, 6, C_ALL, T.raised);
			highlight(i, l, h);
			stroke_round(l, 6, T.edge);
			item_icon(i, l.x + 30, l.y + 30, 40);
			char b[PATH_MAX];
			text(rect(l.x + 60, l.y + 9, l.w - 68, 22), LEFT, F_BOLD, 14, fg, ent_label(&ent[i]));
			text(rect(l.x + 60, l.y + 31, l.w - 68, 20), LEFT, F_REG, 12, T.dim, where_of(&ent[i], b));
		} else if (pc()) {
			bool h = ui_zone(intersect(l, v), Z_ROW, i);
			highlight(i, l, h);
			picture(ent[i].pic, l.x + 34, l.y + l.h / 2, 48);
			text(rect(l.x + 66, l.y + 8, l.w - 74, 22), LEFT, F_REG, 14, T.text, ent_label(&ent[i]));
			Rect bar = rect(l.x + 66, l.y + 34, l.w - 80, 12);
			double used = ent[i].size ? 1 - (double)ent[i].avail / ent[i].size : 0;
			if (ent[i].avail < 0) { // cle pas encore lue
				char s[64], t[32];
				fmt_bytes(t, sizeof t, ent[i].size);
				snprintf(s, sizeof s, "Disque amovible de %s", t);
				text(rect(l.x + 66, l.y + 34, l.w - 74, 20), LEFT, F_REG, 12, T.dim, s);
				continue;
			}
			fill(bar, T.line);
			fill(rect(bar.x, bar.y, iclamp(bar.w * used, 0, bar.w), bar.h), used > 0.9 ? T.danger : T.dim);
			char a[32], b[32], s[96];
			fmt_bytes(a, sizeof a, ent[i].avail); fmt_bytes(b, sizeof b, ent[i].size);
			snprintf(s, sizeof s, "%s libres sur %s", a, b);
			text(rect(l.x + 66, l.y + 50, l.w - 74, 20), LEFT, F_REG, 12, T.dim, s);
		} else if (!home() && (view_mode == V_BIG || view_mode == V_XL || view_mode == V_MEDIUM)) {
			bool h = ui_zone(intersect(l, v), Z_ROW, i);
			highlight(i, l, h);
			int side = view_mode == V_XL ? THUMB_BIG : view_mode == V_BIG ? THUMB : 48, ico = view_mode == V_XL ? 96 : view_mode == V_BIG ? 64 : 48;
			visual(i, l.x + l.w / 2, l.y + 6 + side / 2, side, ico);
			Rect n = rect(l.x + 4, l.y + side + 12, l.w - 8, 36);
			if (input == 1 && i == cur) rename_field(rect(n.x, n.y, n.w, 28));
			else two_lines(n, fg, ent_label(&ent[i]), true);
		} else if (!home() && (view_mode == V_LIST || view_mode == V_SMALL)) {
			bool h = ui_zone(intersect(l, v), Z_ROW, i);
			highlight(i, l, h);
			item_icon(i, l.x + 16, l.y + l.h / 2, view_mode == V_SMALL ? 16 : 20);
			Rect n = rect(l.x + 34, l.y, l.w - 40, l.h);
			if (input == 1 && i == cur) rename_field(rect(n.x - 6, n.y, n.w + 6, n.h));
			else text(n, LEFT, F_REG, 14, fg, ent_label(&ent[i]));
		} else if (!home() && view_mode == V_TILES) {
			bool h = ui_zone(intersect(l, v), Z_ROW, i);
			highlight(i, l, h);
			visual(i, l.x + 32, l.y + l.h / 2, 48, 48);
			Rect n = rect(l.x + 64, l.y + 5, l.w - 70, 20);
			if (input == 1 && i == cur) rename_field(rect(n.x - 6, n.y, n.w, 26));
			else text(n, LEFT, F_REG, 14, fg, ent_label(&ent[i]));
			text(rect(n.x, l.y + 24, n.w, 18), LEFT, F_REG, 12, T.dim, kind_of(&ent[i]));
			char b[32];
			if (!ent[i].isdir) { fmt_bytes(b, sizeof b, ent[i].size); text(rect(n.x, l.y + 42, n.w, 18), LEFT, F_REG, 12, T.dim, b); }
		} else if (!home() && view_mode == V_CONTENT) {
			bool h = ui_zone(intersect(l, v), Z_ROW, i);
			highlight(i, l, h);
			visual(i, l.x + 32, l.y + l.h / 2, 48, 40);
			fill(rect(l.x + 8, l.y + l.h + 1, l.w - 16, 1), T.line);
			int right = imin(240, l.w / 3);
			Rect n = rect(l.x + 68, l.y + 7, l.w - 80 - right, 20);
			if (input == 1 && i == cur) rename_field(rect(n.x - 6, n.y, n.w, 26));
			else text(n, LEFT, F_REG, 14, fg, ent_label(&ent[i]));
			text(rect(n.x, l.y + 29, n.w, 18), LEFT, F_REG, 12, T.dim, kind_of(&ent[i]));
			char b[64], t[96];
			date(b, sizeof b, ent[i].mtime);
			snprintf(t, sizeof t, "Modifié le %s", b);
			text(rect(l.x + l.w - right - 8, l.y + 7, right, 20), RIGHT, F_REG, 12, T.dim, t);
			if (!ent[i].isdir) {
				fmt_bytes(b, sizeof b, ent[i].size);
				snprintf(t, sizeof t, "Taille : %s", b);
				text(rect(l.x + l.w - right - 8, l.y + 29, right, 18), RIGHT, F_REG, 12, T.dim, t);
			}
		} else draw_row(i, l, c, wd, k, v);
	}
	if (!n_ent && !home() && !pc()) {
		const char *s = searching ? "Recherche en cours…" : query[0] ? "Aucun élément ne correspond à votre recherche." : in_trash() ? "La corbeille est vide." : "Ce dossier est vide.";
		text(rect(v.x, v.y + 24, v.w, 24), CENTER, F_REG, 14, T.dim, s);
	}
	gfx_unclip(old);
	thumb_flush();
}

static void ghost(void) { // ce qu'on deplace, pres de la souris
	int k = nsel(), i = first_sel();
	if (drag != 2 || i < 0) return;
	char t[NAME_MAX + 64], to[NAME_MAX + 64] = "";
	if (k == 1) snprintf(t, sizeof t, "%s", ent_label(&ent[i])); else snprintf(t, sizeof t, "%d éléments", k);
	const char *dest = drop_item >= 0 ? ent_label(&ent[drop_item]) : drop_side >= 0 ? places[drop_side].name : drop_tab >= 0 ? title_of(tab_path(drop_tab)) : NULL;
	char cr[PATH_MAX];
	if (!dest && drop_crumb > 0) { snprintf(cr, sizeof cr, "%.*s", drop_crumb, path); dest = title_of(cr); }
	if (dest) snprintf(to, sizeof to, "%s %s", drop_copy ? "+ Copier dans" : "→ Déplacer vers", dest);
	int w = imin(320, imax(text_w(F_REG, 13, t) + 48, text_w(F_REG, 12, to) + 24)), h = to[0] ? 52 : 32;
	Rect b = rect(mouse_x + 14, mouse_y + 10, w, h);
	shadow(b, 6, 12, T.shadow);
	fill_round(b, 6, C_ALL, T.surface);
	stroke_round(b, 6, T.line);
	item_icon(i, b.x + 18, b.y + 16, 20);
	text(rect(b.x + 34, b.y + 4, b.w - 40, 24), LEFT, F_REG, 13, T.text, t);
	if (to[0]) text(rect(b.x + 12, b.y + 28, b.w - 20, 20), LEFT, F_REG, 12, T.dim, to);
}

// --- volet d'apercu ou de details -----------------------------------------------------------
// Debut d'un fichier texte, garde tant que le fichier ne change pas.
static const char *head_of(const char *p, time_t mtime) {
	static char path_[PATH_MAX], text_[6000];
	static time_t at;
	static bool ok;
	if (at == mtime && !strcmp(path_, p)) return ok ? text_ : NULL;
	snprintf(path_, sizeof path_, "%s", p);
	at = mtime; ok = false;
	int fd = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	struct stat s;
	if (fd >= 0 && !fstat(fd, &s) && S_ISREG(s.st_mode)) {
		ssize_t n = read(fd, text_, sizeof text_ - 1);
		if (n >= 0) { text_[n] = 0; ok = !memchr(text_, 0, n); } // un zero : ce n'est pas du texte
	}
	if (fd >= 0) close(fd);
	return ok ? text_ : NULL;
}
static void line_(Rect r, int *y, const char *name, const char *value) {
	if (*y + 38 > r.y + r.h) return;
	text(rect(r.x + 16, *y, r.w - 32, 18), LEFT, F_REG, 12, T.dim, name);
	text(rect(r.x + 16, *y + 17, r.w - 32, 20), LEFT, F_REG, 13, T.text, value);
	*y += 44;
}
static void side_pane(Rect r) {
	fill(rect(r.x, r.y, 1, r.h), T.line);
	int k = nsel(), i = first_sel();
	if (k == 1) ent_need(i);
	Rect old = gfx_clip(r);
	char b[PATH_MAX], t[128];
	if (pane == P_PREVIEW) {
		if (k != 1) text(rect(r.x + 8, r.y + r.h / 2 - 12, r.w - 16, 24), CENTER, F_REG, 13, T.dim, k ? "Sélectionnez un seul fichier." : "Sélectionnez un fichier à prévisualiser.");
		else {
			bool done = false;
			if (!ent[i].isdir && !zipped && ent_path(b, i)) {
				if (image_name(ent[i].name)) { visual(i, r.x + r.w / 2, r.y + r.h / 2, THUMB_BIG, 96); done = true; }
				else {
					int ty = ftype(ent[i].name);
					const char *s = (ty < 0 || ftype_at(ty)->open == O_TEXT || ftype_at(ty)->open == O_CODE) ? head_of(b, ent[i].mtime) : NULL;
					if (s && *s) {
						done = true;
						for (int y = r.y + 8; *s && y + 18 < r.y + r.h; y += 18) {
							int n = strcspn(s, "\n");
							char l[240];
							int c = imin(n, sizeof l - 1);
							while (c && (s[c] & 0xc0) == 0x80) c--;
							snprintf(l, sizeof l, "%.*s", c, s);
							for (char *q = l; *q; q++) if ((unsigned char)*q < 32) *q = ' ';
							text(rect(r.x + 12, y, r.w - 20, 18), LEFT, F_MONO, 12, T.text, l);
							s += n + (s[n] == '\n');
						}
					}
				}
			}
			if (!done) {
				item_icon(i, r.x + r.w / 2, r.y + r.h / 2 - 30, 96);
				text(rect(r.x + 8, r.y + r.h / 2 + 30, r.w - 16, 24), CENTER, F_REG, 13, T.dim, "Aucun aperçu disponible.");
			}
		}
	} else {
		int y = r.y + 12;
		if (k == 1) {
			visual(i, r.x + r.w / 2, y + 50, THUMB, 96);
			y += 108;
			two_lines(rect(r.x + 12, y, r.w - 24, 36), T.text, ent_label(&ent[i]), true);
			y += 46;
			line_(r, &y, "Type", kind_of(&ent[i]));
			if (!ent[i].isdir) { fmt_bytes(t, sizeof t, ent[i].size); line_(r, &y, "Taille", t); }
			date(t, sizeof t, ent[i].mtime);
			line_(r, &y, "Modifié le", t);
			line_(r, &y, "Emplacement", where_of(&ent[i], b)[0] ? b : path);
		} else {
			picture(tab_pic(path), r.x + r.w / 2, y + 50, 96);
			y += 108;
			two_lines(rect(r.x + 12, y, r.w - 24, 36), T.text, title_of(path), true);
			y += 46;
			snprintf(t, sizeof t, "%d élément%s", k ? k : n_ent, (k ? k : n_ent) > 1 ? "s" : "");
			line_(r, &y, k ? "Sélection" : "Contenu", t);
			if (k) {
				double sum = 0;
				for (int j = 0; j < n_ent; j++) if (ent[j].sel && !ent[j].isdir) { ent_need(j); sum += ent[j].size; }
				fmt_bytes(t, sizeof t, sum);
				line_(r, &y, "Taille des fichiers", t);
			}
		}
	}
	gfx_unclip(old);
	thumb_flush();
}

static void extract_box(Rect r) {
	if (!xopen) return;
	ui_zone(r, Z_INPUT, 1);
	fill(r, 0x60000000);
	int w = imin(520, r.w - 24), h = 232;
	Rect b = rect(r.x + (r.w - w) / 2, r.y + (r.h - h) / 2, w, h);
	shadow(b, 8, 18, T.shadow);
	fill_round(b, 8, C_ALL, T.surface);
	stroke_round(b, 8, T.line);
	text(rect(b.x + 24, b.y + 16, w - 48, 28), LEFT, F_BOLD, 18, T.text, "Extraire les dossiers compressés");
	text(rect(b.x + 24, b.y + 54, w - 48, 22), LEFT, F_REG, 14, T.text, "Les fichiers seront extraits dans ce dossier :");
	edit_draw(rect(b.x + 24, b.y + 84, w - 48, 32), "Dossier");
	ui_check(b.x + 24, b.y + 128, "Afficher les dossiers extraits", xshow, true, Z_XSHOW, 0);
	int bw = (w - 56) / 2;
	ui_button_r(rect(b.x + 24, b.y + h - 48, bw, 32), "Extraire", B_PRIMARY, true, Z_XOK, 0);
	ui_button_r(rect(b.x + 32 + bw, b.y + h - 48, bw, 32), "Annuler", B_NORMAL, true, Z_XNO, 0);
}
void vue_draw(Win *w, Rect r) {
	// navigation et adresse
	int y = r.y + 6, x = r.x + 6;
	ui_icon_button(rect(x, y, 34, 32), I_BACK, npast || deep, Z_NAV, 0);
	ui_icon_button(rect(x + 36, y, 34, 32), I_FORWARD, nnext, Z_NAV, 1);
	ui_icon_button(rect(x + 72, y, 34, 32), I_UP, !home() && !pc(), Z_NAV, 2);
	ui_icon_button(rect(x + 108, y, 34, 32), I_RESTART, true, Z_NAV, 3);
	int sw = iclamp(r.w / 4, 160, 280);
	Rect addr = rect(x + 148, y, r.w - 148 - sw - 22, 32), find = rect(r.x + r.w - sw - 8, y, sw, 32);
	if (input == 2) edit_draw(addr, "Chemin du dossier"); else crumbs(addr);
	char hint[NAME_MAX + 32];
	snprintf(hint, sizeof hint, "Rechercher dans %s", title_of(path));
	bool can = !home() && !pc();
	if (input == 3) edit_draw(rect(find.x, find.y, find.w - (query[0] ? 30 : 0), 32), hint);
	else {
		bool h = can && ui_zone(find, Z_SEARCH, 0);
		fill_round(find, 5, C_ALL, T.field);
		stroke_round(find, 5, h ? T.line : T.edge);
		text(rect(find.x + 10, find.y, find.w - 40, 32), LEFT, F_REG, 13, query[0] ? T.text : T.dim, query[0] ? query : can ? hint : "");
	}
	if (query[0]) { Rect c = rect(find.x + find.w - 28, find.y + 4, 24, 24); if (ui_zone(c, Z_SEARCHX, 0)) fill_round(c, 5, C_ALL, T.hover); icon(I_CLOSE, c.x + 12, c.y + 12, 12, T.text); }
	else if (input != 3) icon(I_SEARCH, find.x + find.w - 18, find.y + 16, 16, T.dim);
	fill(rect(r.x, r.y + 44, r.w, 1), T.line);
	commands(rect(r.x, r.y + 45, r.w, 40));
	fill(rect(r.x, r.y + 85, r.w, 1), T.line);
	// volet, contenu, barre d'etat
	int top = r.y + 86, sy = r.y + r.h - 28, sdw = r.w >= 640 ? SIDE : 0;
	if (sdw) { side(rect(r.x, top, sdw, sy - top)); fill(rect(r.x + sdw, top, 1, sy - top), T.line); }
	int pw = pane && r.w - sdw >= 560 ? PANE : 0; // fenetre etroite : le volet s'efface
	Rect m = rect(r.x + sdw + 8, top + 4, r.w - sdw - 12 - pw, sy - top - 4);
	bool det = !home() && !pc() && view_mode == V_DETAILS;
	listr = det ? rect(m.x, m.y + 30, m.w, m.h - 30) : m;
	if (det) {
		int c[K_N], wd[K_N], k = columns_of(c, wd, listr.w - 16);
		header(rect(m.x, m.y, m.w, 28), c, wd, k);
	}
	content_(w, listr);
	if (pw) side_pane(rect(r.x + r.w - pw, top, pw, sy - top));
	if (drag == 3 && !empty(band)) {
		Rect old = gfx_clip(listr);
		fill(band, theme_light ? 0x20000000 : 0x28ffffff);
		stroke_round(band, 0, T.dim);
		gfx_unclip(old);
	}
	fill(rect(r.x, sy, r.w, 1), T.line);
	char st[200], sz[32];
	int k = nsel();
	double bytes = 0;
	bool dirs = false;
	for (int i = 0; i < n_ent; i++) if (ent[i].sel) { if (ent[i].isdir) dirs = true; else { ent_need(i); bytes += ent[i].size; } }
	int len = snprintf(st, sizeof st, "%d élément%s", n_ent, n_ent > 1 ? "s" : "");
	if (k) {
		len += snprintf(st + len, sizeof st - len, "    |    %d élément%s sélectionné%s", k, k > 1 ? "s" : "", k > 1 ? "s" : "");
		if (!dirs) { fmt_bytes(sz, sizeof sz, bytes); snprintf(st + len, sizeof st - len, "  %s", sz); }
	}
	if (searching) snprintf(st, sizeof st, "Recherche dans les sous-dossiers…");
	int stw = imin(text_w(F_REG, 12, st) + 16, r.w / 2);
	text(rect(r.x + 12, sy + 1, stw, 27), LEFT, F_REG, 12, T.dim, st);
	int rx = r.x + r.w - 8;
	if (can) for (int i = 0; i < 2; i++) {
		int mode = i ? V_DETAILS : V_BIG;
		rx -= 28;
		Rect b = rect(rx, sy + 3, 26, 23);
		bool h = ui_zone(b, Z_VIEWBTN, mode);
		if (view_mode == mode) fill_round(b, 4, C_ALL, T.soft); else if (h) fill_round(b, 4, C_ALL, T.hover);
		icon(i ? I_LIST : I_IMAGE, b.x + 13, b.y + 11, 14, T.text);
	}
	const char *msg = note[0] ? note : input == 3 && query[0] && !deep ? "Entrée : chercher aussi dans les sous-dossiers" : "";
	if (msg[0]) text(rect(r.x + 12 + stw, sy + 1, rx - r.x - 20 - stw, 27), RIGHT, F_REG, 12, note[0] && note_bad ? T.danger : T.text, msg);
	ghost();
	menu_draw(&menu, r, Z_MENU);
	extract_box(r);
	ask_draw(&ask, r, Z_ASK);
}
