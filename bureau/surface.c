// Le bureau : icones comme sous Windows (grille, selection, rectangle, deplacement, clavier, menus).
// Raccourcis fixes, puis le contenu de /data/Bureau et du Bureau des programmes Windows.
#include "shell_int.h"
#include "app_fichiers.h" // memes operations (progression, conflits, Ctrl+Z) et meme corbeille que l'Explorateur
#include "presse_fichiers.h"
#include <unistd.h>

#define DESK_MAX 128
#define DESK_DIR "/data/Bureau"
#define DESK_WIN "/data/windows/Users/beret/Desktop"
#define DESK_PUB "/data/windows/Users/Public/Desktop" // raccourcis des installeurs « pour tous »
#define SYS 4 // Ce PC, Corbeille, Firefox, Magasin : ni renommes ni supprimes

typedef struct {
	char name[200], path[600];
	const char *pic;
	off_t size;
	time_t mtime;
	bool dir, sys, sel, placed;
	short col, row, scol, srow; // affiche ; choisi (garde sur le disque, meme si l'ecran est plus petit)
} Item;
static Item it[DESK_MAX];
static int n, cur = -1, anchor = -1, hot = -1;
static int view = 1, shown = 1; // 0 grandes, 1 moyennes, 2 petites icones ; icones affichees
static bool focused, dirty_load = true;
static int screen_w, screen_h;
static const struct { short w, h, pic, label; } views[3] = {{110, 120, 64, 80}, {92, 96, 48, 60}, {80, 76, 32, 42}};

enum { G_NONE, G_PRESS, G_MOVE, G_BAND };
static int gest, gx, gy, target = -1; // origine du geste ; cible du depot
static bool was_sel[DESK_MAX], kept_click; // selection d'avant le rectangle
static Rect band;

static int renaming = -1;
static char stem[200], ext[40];
static bool fresh; // le nom est selectionne : la premiere frappe le remplace

static const char *layout_file(void) { return getenv("BUREAU_ICONES") ?: "/data/beretos/bureau-icones"; }
static int cols(void) { return imax(1, (W - 12) / views[view].w); }
static int rows(void) { return imax(1, (H - BAR - 12) / views[view].h); }
static Rect cell(int col, int row) { return rect(6 + col * views[view].w, 8 + row * views[view].h, views[view].w, views[view].h); }
static Rect item_rect(int i) { return cell(it[i].col, it[i].row); }
static void damage(int i) { if (i >= 0 && i < n) wm_damage(inset(item_rect(i), -2)); }
static void damage_all_items(void) { for (int i = 0; i < n; i++) damage(i); }

bool surface_focused(void) { return focused; }
static void rename_end(bool commit);
void surface_blur(void) {
	if (!focused) return;
	if (renaming >= 0) rename_end(true);
	focused = false;
	for (int i = 0; i < n; i++) if (it[i].sel) damage(i);
}

// --- places --------------------------------------------------------------------------------
static struct { char path[600]; short col, row; } kept[DESK_MAX];
static int nkept;
static void settings_load(void) {
	static bool done;
	if (done) return;
	done = true;
	FILE *f = fopen(layout_file(), "re");
	if (!f) return;
	char line[700];
	if (fgets(line, sizeof line, f) && sscanf(line, "vue %d %d", &view, &shown) == 2) view = iclamp(view, 0, 2);
	while (nkept < DESK_MAX && fgets(line, sizeof line, f)) {
		int c, r, at = 0;
		line[strcspn(line, "\n")] = 0;
		if (sscanf(line, "%d %d %n", &c, &r, &at) != 2 || !at || !line[at]) continue;
		snprintf(kept[nkept].path, sizeof kept->path, "%s", line + at);
		kept[nkept].col = c; kept[nkept++].row = r;
	}
	fclose(f);
}
static void settings_save(void) {
	nkept = 0;
	for (int i = 0; i < n; i++) {
		snprintf(kept[nkept].path, sizeof kept->path, "%s", it[i].path);
		kept[nkept].col = it[i].scol; kept[nkept++].row = it[i].srow;
	}
	FILE *f = fopen(layout_file(), "we"); // sans disque de donnees, les places valent jusqu'au redemarrage
	if (!f) return;
	fprintf(f, "vue %d %d\n", view, shown);
	for (int i = 0; i < nkept; i++) fprintf(f, "%d %d %s\n", kept[i].col, kept[i].row, kept[i].path);
	fclose(f);
}
static bool taken(int col, int row, int upto) {
	for (int i = 0; i < upto; i++) if (it[i].placed && it[i].col == col && it[i].row == row) return true;
	return false;
}
// La case libre la plus proche de celle voulue ; col < 0 : la premiere, colonne par colonne.
static void free_cell(int col, int row, short *oc, short *or_) {
	int nc = cols(), nr = rows(), best = 1 << 30;
	*oc = 0; *or_ = 0;
	for (int c = 0; c < nc; c++) for (int r = 0; r < nr; r++) {
		if (taken(c, r, n)) continue;
		int d = col < 0 ? c * nr + r : (c - col) * (c - col) + (r - row) * (r - row);
		if (d < best) { best = d; *oc = c; *or_ = r; }
	}
}
static void layout(void) {
	bool added = false;
	for (int i = 0; i < n; i++) it[i].placed = false;
	for (int i = 0; i < n; i++) { // d'abord les places gardees
		int k = 0;
		while (k < nkept && strcmp(kept[k].path, it[i].path)) k++;
		if (k == nkept) { it[i].scol = -1; continue; }
		it[i].scol = kept[k].col; it[i].srow = kept[k].row;
		if (it[i].scol >= 0 && it[i].scol < cols() && it[i].srow >= 0 && it[i].srow < rows() && !taken(it[i].scol, it[i].srow, n)) {
			it[i].col = it[i].scol; it[i].row = it[i].srow; it[i].placed = true;
		}
	}
	for (int i = 0; i < n; i++) {
		if (it[i].placed) continue;
		free_cell(-1, 0, &it[i].col, &it[i].row);
		it[i].placed = true;
		if (it[i].scol < 0) { it[i].scol = it[i].col; it[i].srow = it[i].row; added = true; }
	}
	if (added) settings_save();
	screen_w = W; screen_h = H;
}

// --- contenu -------------------------------------------------------------------------------
static void add(const char *name, const char *path, const char *pic, const struct stat *st, bool sys) {
	if (n == DESK_MAX) return;
	Item *e = &it[n++];
	*e = (Item){.pic = pic, .sys = sys};
	snprintf(e->name, sizeof e->name, "%s", name);
	snprintf(e->path, sizeof e->path, "%s", path);
	if (st) { e->size = st->st_size; e->mtime = st->st_mtime; e->dir = S_ISDIR(st->st_mode); }
}
static bool any_in(const char *p) {
	DIR *d = opendir(p);
	bool any = false;
	for (struct dirent *e; d && !any && (e = readdir(d));) any = strcmp(e->d_name, ".") && strcmp(e->d_name, "..");
	if (d) closedir(d);
	return any;
}
static int by_name(const void *pa, const void *pb) { // sans l'extension d'abord : "a.txt" avant "a - Copie.txt"
	const Item *a = pa, *b = pb;
	const char *x = a->dir ? NULL : strrchr(a->name, '.'), *y = b->dir ? NULL : strrchr(b->name, '.');
	size_t la = x ? (size_t)(x - a->name) : strlen(a->name), lb = y ? (size_t)(y - b->name) : strlen(b->name);
	int c = strncasecmp(a->name, b->name, la < lb ? la : lb);
	if (!c) c = (la > lb) - (la < lb);
	return c ? c : strcasecmp(a->name, b->name);
}
void surface_load(bool force) { // relit seulement ce qui a change
	static struct timespec seen[4];
	static const char *const dirs[] = {DESK_DIR, DESK_WIN, DESK_PUB, TRASH "/files"};
	struct stat st;
	bool same_ = !force && !dirty_load && n > 0;
	for (int i = 0; i < 4; i++) {
		if (stat(dirs[i], &st)) memset(&st, 0, sizeof st);
		if (memcmp(&seen[i], &st.st_mtim, sizeof seen[i])) { seen[i] = st.st_mtim; same_ = false; }
	}
	if (same_) { if (W != screen_w || H != screen_h) { layout(); wm_damage_all(); } return; }
	if (gest) return; // pas pendant qu'on tire les icones
	dirty_load = false;
	settings_load();
	static char sel[DESK_MAX][600];
	int nsel = 0;
	for (int i = 0; i < n; i++) if (it[i].sel) strcpy(sel[nsel++], it[i].path);
	char at[600] = "", ren[600] = "";
	if (cur >= 0 && cur < n) strcpy(at, it[cur].path);
	if (renaming >= 0) strcpy(ren, it[renaming].path);
	damage_all_items();
	n = 0; cur = anchor = hot = renaming = -1;
	add("Ce PC", "/data", "ordinateur", NULL, true);
	add("Corbeille", TRASH "/files", any_in(dirs[3]) ? "corbeille-pleine" : "corbeille", NULL, true);
	add("Firefox", "firefox", "firefox", NULL, true);
	add("Magasin", "magasin", "magasin", NULL, true);
	for (int i = 0; i < 3; i++) {
		DIR *d = opendir(dirs[i]);
		for (struct dirent *e; d && (e = readdir(d));) {
			char p[600], name[200];
			if (e->d_name[0] == '.' || snprintf(p, sizeof p, "%s/%s", dirs[i], e->d_name) >= (int)sizeof p || stat(p, &st)) continue;
			size_t l = strlen(e->d_name);
			bool lnk = l > 4 && !strcasecmp(e->d_name + l - 4, ".lnk"); // sans extension, comme Windows
			snprintf(name, sizeof name, "%.*s", (int)(lnk ? l - 4 : l), e->d_name);
			add(name, p, fichiers_pic(e->d_name, S_ISDIR(st.st_mode)), &st, false);
		}
		if (d) closedir(d);
	}
	qsort(it + SYS, n - SYS, sizeof *it, by_name);
	for (int i = 0; i < n; i++) {
		for (int k = 0; k < nsel; k++) if (!strcmp(sel[k], it[i].path)) it[i].sel = true;
		if (!strcmp(at, it[i].path)) cur = anchor = i;
		if (!strcmp(ren, it[i].path)) renaming = i;
	}
	layout();
	damage_all_items();
}
static void reload(void) { surface_load(true); }

// --- selection -----------------------------------------------------------------------------
static void select_(int i, bool on) { if (i >= 0 && i < n && it[i].sel != on) { it[i].sel = on; damage(i); } }
static void clear(void) { for (int i = 0; i < n; i++) select_(i, false); }
static void only(int i) { for (int k = 0; k < n; k++) select_(k, k == i); cur = anchor = i; }
static int order_of(int i) { return it[i].col * 1000 + it[i].row; }
static void range(int i) { // Maj : tout ce qui est entre, dans l'ordre de la grille
	int a = anchor >= 0 ? order_of(anchor) : 0, b = order_of(i);
	for (int k = 0; k < n; k++) select_(k, order_of(k) >= imin(a, b) && order_of(k) <= imax(a, b));
	cur = i;
}
static int at_point(int x, int y) {
	if (shown) for (int i = 0; i < n; i++) if (inside(inset(item_rect(i), 2), x, y)) return i;
	return -1;
}
// Les chemins choisis (sans les raccourcis fixes) ; valables jusqu'au prochain appel.
static int chosen_paths(char ***out) {
	static char *v[DESK_MAX];
	static char buf[DESK_MAX][600];
	int k = 0;
	for (int i = 0; i < n; i++) if (it[i].sel && !it[i].sys) { strcpy(buf[k], it[i].path); v[k] = buf[k]; k++; }
	*out = v;
	return k;
}

// --- operations sur les fichiers ------------------------------------------------------------
static void start(int op, char **v, int k, const char *to) {
	if (k && !ops_start(op, v, k, to)) toast(I_WARN, "Patientez", "Une opération est déjà en cours.");
}
static bool confirm_delete(void *arg, bool ok) {
	(void)arg;
	char **v;
	int k = chosen_paths(&v);
	if (ok) start(OP_DELETE, v, k, NULL);
	return true;
}
static void remove_chosen(bool forever) {
	char **v;
	int k = chosen_paths(&v);
	if (!k) return;
	if (!forever) { start(OP_TRASH, v, k, NULL); return; }
	char t[300];
	if (k == 1) snprintf(t, sizeof t, "« %.200s » sera effacé pour de bon.", path_base(v[0]));
	else snprintf(t, sizeof t, "%d éléments seront effacés pour de bon.", k);
	dialog_open(&(Dialog){.title = "Supprimer définitivement ?", .icon = I_TRASH, .progress = -1, .text = t, .ok = "Supprimer", .cancel = "Annuler", .done = confirm_delete});
}
static bool confirm_empty(void *arg, bool ok) {
	(void)arg;
	char *one = TRASH_F;
	if (ok) { ops_trash_dirs(); start(OP_EMPTY, &one, 1, NULL); }
	return true;
}
static void hold(bool cut) { // le meme presse-papiers que l'Explorateur et les applications
	char **v;
	int k = chosen_paths(&v);
	if (k) presse_poser(v, k, cut);
}
static const char *clip_path(void) { // un chemin copie ailleurs (Terminal, application)
	const char *t = clip_get();
	return t[0] == '/' && !strchr(t, '\n') && !access(t, F_OK) ? t : NULL;
}
bool surface_can_paste(void) { return !ops_busy() && (presse_liste(NULL, NULL) || clip_path()); }
static void paste(const char *to) {
	if (presse_liste(NULL, NULL)) { presse_coller(to); return; }
	static char p[600];
	const char *t = clip_path();
	if (!t) return;
	snprintf(p, sizeof p, "%s", t);
	char *v[] = {p};
	start(OP_COPY, v, 1, to);
}

// --- renommer -------------------------------------------------------------------------------
static void rename_start(int i) {
	if (i < SYS || i >= n || it[i].sys) return;
	const char *b = path_base(it[i].path), *dot = it[i].dir ? NULL : strrchr(b, '.');
	if (!dot || dot == b) dot = b + strlen(b);
	snprintf(stem, sizeof stem, "%.*s", (int)(dot - b), b);
	snprintf(ext, sizeof ext, "%s", dot);
	renaming = i; fresh = true; focused = true;
	only(i);
	damage(i);
}
static void rename_end(bool commit) {
	int i = renaming;
	renaming = -1;
	if (i < 0 || i >= n) return;
	wm_damage(inset(item_rect(i), -80));
	char to[900], dir[600];
	snprintf(dir, sizeof dir, "%s", it[i].path);
	char *s = strrchr(dir, '/');
	if (!commit || !s || !stem[0] || strchr(stem, '/')) return;
	*s = 0;
	if (snprintf(to, sizeof to, "%s/%s%s", dir, stem, ext) >= (int)sizeof it[i].path || !strcmp(to, it[i].path)) return;
	if (!access(to, F_OK)) { toast(I_WARN, "Nom déjà pris", "Un élément porte déjà ce nom."); return; }
	if (rename(it[i].path, to)) { toast(I_WARN, "Renommage impossible", strerror(errno)); return; }
	ops_note(it[i].path, to);
	snprintf(it[i].path, sizeof it[i].path, "%s", to); // il garde sa place et reste choisi
	settings_save();
	reload();
}

// --- ouvrir, ranger ------------------------------------------------------------------------
static void open_item(int i) {
	if (i < 0 || i >= n) return;
	if (i == 2 && it[i].sys) wm_launch(&app_firefox);
	else if (i == 3 && it[i].sys) wm_launch(&app_magasin);
	else fichiers_open(it[i].path);
}
static void open_chosen(void) {
	static char path[8][600];
	int k = 0;
	for (int i = 0; i < n && k < 8; i++) if (it[i].sel) strcpy(path[k++], it[i].path);
	surface_blur();
	for (int j = 0; j < k; j++) {
		if (!strcmp(path[j], "firefox")) wm_launch(&app_firefox);
		else if (!strcmp(path[j], "magasin")) wm_launch(&app_magasin);
		else fichiers_open(path[j]);
	}
}
static int sort_key;
static int by_key(const void *pa, const void *pb) {
	const Item *a = pa, *b = pb;
	if (a->dir != b->dir) return a->dir ? -1 : 1; // les dossiers d'abord
	int c = 0;
	if (sort_key == 1) c = (a->size > b->size) - (a->size < b->size);
	if (sort_key == 2) {
		const char *x = a->dir ? "" : strrchr(a->name, '.'), *y = b->dir ? "" : strrchr(b->name, '.');
		c = strcasecmp(x ? x : "", y ? y : "");
	}
	if (sort_key == 3) c = (a->mtime < b->mtime) - (a->mtime > b->mtime); // les plus recents d'abord
	return c ? c : by_name(a, b);
}
static void arrange(void) { // tout ranger, dans l'ordre du tableau
	for (int i = 0; i < n; i++) { it[i].col = it[i].scol = i / rows(); it[i].row = it[i].srow = i % rows(); }
	settings_save();
	wm_damage_all();
}
static void sort(int key) {
	sort_key = key;
	cur = anchor = -1;
	qsort(it + SYS, n - SYS, sizeof *it, by_key);
	arrange();
}
static void set_view(int v) { // les rangs gardent leur ordre dans la nouvelle grille
	if (v == view) return;
	static int order[DESK_MAX];
	int per = rows();
	for (int i = 0; i < n; i++) order[i] = it[i].col * per + it[i].row;
	view = v;
	for (int i = 0; i < n; i++) { it[i].scol = order[i] / per; it[i].srow = order[i] % per; it[i].col = imin(it[i].scol, cols() - 1); it[i].row = imin(it[i].srow, rows() - 1); }
	settings_save();
	surface_load(true);
	wm_damage_all();
}

// --- dessin ----------------------------------------------------------------------------------
static void shade(Rect t, const char *s) { // blanc ombre ; en clair, le fond est pale : sombre sur un lisere blanc
	text(rect(t.x + 1, t.y + 1, t.w, 16), CENTER, F_REG, 12, theme_light ? 0xe0ffffff : 0xb0000000, s);
	text(rect(t.x, t.y, t.w, 16), CENTER, F_REG, 12, theme_light ? 0xff1b1b1b : 0xffffffff, s);
}
static void label(Rect r, const char *s, bool all) { // deux lignes au plus, ombrees
	int lines = all ? 4 : 2;
	Rect t = rect(r.x + 3, r.y, r.w - 6, lines * 15);
	char one[200];
	snprintf(one, sizeof one, "%s", s);
	if (text_w(F_REG, 12, one) <= t.w) {
		shade(t, one);
		return;
	}
	const char *p = s;
	for (int l = 0; l < lines && *p; l++) {
		int fit = 0, space = 0;
		for (int i = 0; p[i];) {
			int next = i + 1;
			while ((p[next] & 0xc0) == 0x80) next++;
			snprintf(one, sizeof one, "%.*s", next, p);
			if (text_w(F_REG, 12, one) > t.w) break;
			fit = i = next;
			if (p[next - 1] == ' ' || p[next - 1] == '-' || p[next - 1] == '_') space = next;
		}
		bool last = l == lines - 1;
		int take = !p[fit] || last || !space ? fit : space;
		if (!take) break;
		snprintf(one, sizeof one, "%.*s", take, p);
		if (last && p[take]) snprintf(one, sizeof one, "%s", p); // text() met les points
		shade(rect(t.x, t.y + l * 15, t.w, 16), one);
		p += take;
	}
}
static void draw_item(int i, Rect r, bool back) {
	Rect b = inset(r, 2);
	if (back && (it[i].sel || i == target)) { fill_round(b, 4, C_ALL, theme_light ? 0x1c000000 : 0x38ffffff); stroke_round(b, 4, theme_light ? (focused || i == target ? 0x50000000 : 0x28000000) : focused || i == target ? 0x60ffffff : 0x30ffffff); }
	else if (back && i == hot) { fill_round(b, 4, C_ALL, theme_light ? 0x0e000000 : 0x1cffffff); stroke_round(b, 4, theme_light ? 0x1c000000 : 0x28ffffff); }
	if (back && focused && i == cur && !it[i].sel) stroke_round(b, 4, 0x80ffffff);
	int s = views[view].pic;
	if (!picture(it[i].pic, r.x + r.w / 2, r.y + 6 + s / 2, s)) picture("f-inconnu", r.x + r.w / 2, r.y + 6 + s / 2, s);
	Rect l = rect(r.x, r.y + s + 12, r.w, r.h - s - 12);
	if (i != renaming) label(l, it[i].name, false);
}
static Rect rename_rect(void) {
	Rect r = item_rect(renaming);
	char t[260];
	snprintf(t, sizeof t, "%s%s", stem, ext);
	int w = iclamp(text_w(F_REG, 12, t) + 16, r.w - 4, 320);
	return rect(iclamp(r.x + r.w / 2 - w / 2, 2, W - w - 2), r.y + views[view].pic + 10, w, 22);
}
void surface_draw(void) { // avec le fond : sous les fenetres
	if (!shown) return;
	Rect area = gfx_clip(rect(0, 0, W, H));
	gfx_unclip(area);
	for (int i = 0; i < n; i++) {
		Rect r = item_rect(i);
		if (!empty(intersect(area, r))) draw_item(i, r, true);
	}
	if (renaming >= 0) {
		Rect r = rename_rect();
		fill_round(r, 3, C_ALL, T.panel);
		stroke_round(r, 3, T.accent);
		int sw = text_w(F_REG, 12, stem), ew = text_w(F_REG, 12, ext), x = r.x + imax(6, (r.w - sw - ew) / 2);
		if (fresh && stem[0]) fill(rect(x, r.y + 3, sw, 16), 0x60808080);
		text(rect(x, r.y, sw + 2, r.h), LEFT, F_REG, 12, T.text, stem);
		if (!fresh) fill(rect(x + sw + 1, r.y + 4, 1, 14), T.text);
		text(rect(x + sw + 2, r.y, ew + 4, r.h), LEFT, F_REG, 12, T.text, ext);
	}
	if (gest == G_BAND) { fill(band, theme_light ? 0x20000000 : 0x30ffffff); stroke_round(band, 0, theme_light ? 0x80000000 : 0x90ffffff); }
}
static int mouse_dx, mouse_dy;
void surface_over(void) { // les icones que l'on tire passent au-dessus de tout
	if (gest != G_MOVE) return;
	for (int i = 0, k = 0; i < n && k < 12; i++) {
		if (!it[i].sel) continue;
		Rect r = item_rect(i);
		r.x += mouse_dx; r.y += mouse_dy;
		draw_item(i, r, false);
		k++;
	}
}
void surface_zones(void) { if (shown) for (int i = 0; i < n; i++) ui_zone(item_rect(i), Z_DESK, i); }
void surface_hover(int i) {
	if (i == hot) return;
	damage(hot); hot = i; damage(hot);
}

// --- souris -----------------------------------------------------------------------------------
void surface_press(int i) {
	if (renaming >= 0) {
		if (inside(rename_rect(), mouse_x, mouse_y)) { fresh = false; damage(renaming); wm_damage(rename_rect()); return; }
		rename_end(true);
	}
	focused = true;
	int mods = held_mods();
	gx = mouse_x; gy = mouse_y; mouse_dx = mouse_dy = 0; target = -1;
	if (i < 0 || i >= n) {
		if (!(mods & M_CTRL)) clear();
		for (int k = 0; k < n; k++) was_sel[k] = it[k].sel;
		gest = G_BAND; band = rect(gx, gy, 0, 0);
		return;
	}
	kept_click = false;
	if (mods & M_CTRL) { select_(i, !it[i].sel); cur = anchor = i; }
	else if (mods & M_SHIFT) range(i);
	else if (!it[i].sel) only(i);
	else { kept_click = true; cur = i; } // deja choisi : on peut tirer tout le groupe
	gest = it[i].sel ? G_PRESS : G_NONE;
	damage(i);
}
bool surface_dragging(void) { return gest != G_NONE; }
static void damage_ghost(void) {
	for (int i = 0, k = 0; i < n && k < 12; i++) if (it[i].sel) { Rect r = item_rect(i); r.x += mouse_dx; r.y += mouse_dy; wm_damage(inset(r, -4)); k++; }
}
void surface_motion(void) {
	if (gest == G_BAND) {
		wm_damage(inset(band, -2));
		band = rect(imin(gx, mouse_x), imin(gy, mouse_y), abs(mouse_x - gx), abs(mouse_y - gy));
		wm_damage(inset(band, -2));
		for (int i = 0; i < n && shown; i++) select_(i, was_sel[i] != !empty(intersect(band, inset(item_rect(i), 12))));
		return;
	}
	if (gest == G_PRESS && abs(mouse_x - gx) + abs(mouse_y - gy) > 5) gest = G_MOVE;
	if (gest != G_MOVE) return;
	damage_ghost();
	mouse_dx = mouse_x - gx; mouse_dy = mouse_y - gy;
	damage_ghost();
	int t = mouse_y < H - BAR && !wm_under() ? at_point(mouse_x, mouse_y) : -1;
	if (t >= 0 && (it[t].sel || !(it[t].dir || t == 1))) t = -1; // seulement un dossier ou la corbeille
	if (t != target) { damage(target); target = t; damage(target); }
}
static void drop(void) {
	damage_ghost();
	if (target >= 0) {
		char **v, to[600];
		int k = chosen_paths(&v);
		strcpy(to, it[target].path);
		if (target == 1 && it[target].sys) start(OP_TRASH, v, k, NULL);
		else start(OP_MOVE, v, k, to);
		return;
	}
	if (mouse_y >= H - BAR || wm_under()) return;
	int dc = (int)((float)mouse_dx / views[view].w + (mouse_dx < 0 ? -0.5f : 0.5f)), dr = (int)((float)mouse_dy / views[view].h + (mouse_dy < 0 ? -0.5f : 0.5f));
	if (!dc && !dr) return;
	static short want[DESK_MAX][2];
	for (int i = 0; i < n; i++) if (it[i].sel) {
		want[i][0] = iclamp(it[i].col + dc, 0, cols() - 1); want[i][1] = iclamp(it[i].row + dr, 0, rows() - 1);
		it[i].placed = false; damage(i);
	}
	for (int i = 0; i < n; i++) if (it[i].sel) {
		free_cell(want[i][0], want[i][1], &it[i].col, &it[i].row);
		it[i].scol = it[i].col; it[i].srow = it[i].row; it[i].placed = true; damage(i);
	}
	settings_save();
}
bool surface_release(void) {
	static double last;
	static int last_i = -1;
	int g = gest;
	gest = G_NONE;
	if (!g) return false;
	if (g == G_BAND) { wm_damage(inset(band, -2)); for (int i = 0; i < n; i++) if (it[i].sel) { cur = anchor = i; break; } return true; }
	int i = at_point(gx, gy);
	if (g == G_MOVE) { drop(); damage(target); target = -1; wm_damage_all(); last_i = -1; return true; }
	int mods = held_mods();
	if (i < 0) return true;
	if (kept_click && !(mods & (M_CTRL | M_SHIFT))) only(i);
	bool twice = last_i == i && now() - last < 0.45 && !(mods & (M_CTRL | M_SHIFT));
	last_i = twice ? -1 : i; last = now();
	if (twice) { surface_blur(); open_item(i); }
	return true;
}

// --- menus ------------------------------------------------------------------------------------
void surface_context(int i, int x, int y) {
	if (renaming >= 0) rename_end(true);
	focused = true;
	if (i >= 0 && i < n) { if (!it[i].sel) only(i); else cur = i; }
	else clear();
	ctx_begin(x, y);
	if (i >= 0 && i < n) {
		int k = 0;
		for (int j = 0; j < n; j++) k += it[j].sel && !it[j].sys;
		menu_add(&ctx, "Ouvrir", M_DOPEN, true);
		if (it[i].sys && i == 1) {
			menu_add(&ctx, "Vider la corbeille", M_EMPTY, any_in(TRASH "/files"));
			menu_icon(&ctx, I_TRASH);
		} else if (!it[i].sys) {
			menu_add(&ctx, NULL, 0, false);
			menu_add(&ctx, "Couper", M_CUT, true);
			menu_add(&ctx, "Copier", M_COPY, true);
			menu_add(&ctx, "Renommer", M_RENAME, k == 1);
			menu_add(&ctx, "Supprimer", M_DEL, true);
			menu_icon(&ctx, I_TRASH);
			if (it[i].dir) menu_add(&ctx, "Coller", M_PASTE_IN, surface_can_paste());
			menu_add(&ctx, NULL, 0, false);
			menu_add(&ctx, "Propriétés", M_PROPS, true);
		}
		ctx_show();
		return;
	}
	menu_sub(&ctx, "Affichage", true);
	menu_icon(&ctx, I_EYE);
	static const char *const sizes[] = {"Grandes icônes", "Icônes moyennes", "Petites icônes"};
	for (int v = 0; v < 3; v++) { menu_add(&ctx, sizes[v], M_VIEW0 + v, true); menu_check(&ctx, v == view); }
	menu_add(&ctx, NULL, 0, false);
	menu_add(&ctx, "Afficher les icônes du Bureau", M_SHOWICONS, true);
	menu_check(&ctx, shown);
	menu_end(&ctx);
	menu_sub(&ctx, "Trier par", shown);
	menu_icon(&ctx, I_SORT);
	static const char *const keys[] = {"Nom", "Taille", "Type d'élément", "Modifié le"};
	for (int k = 0; k < 4; k++) menu_add(&ctx, keys[k], M_SORT0 + k, true);
	menu_end(&ctx);
	menu_add(&ctx, "Actualiser", M_REFRESH, true);
	menu_add(&ctx, NULL, 0, false);
	menu_add(&ctx, "Coller", M_PASTE, surface_can_paste());
	menu_sub(&ctx, "Nouveau", true);
	menu_icon(&ctx, I_ADD);
	menu_add(&ctx, "Dossier", M_NEWDIR, true);
	menu_icon(&ctx, I_NEWDIR);
	menu_add(&ctx, "Document texte", M_NEWTXT, true);
	menu_icon(&ctx, I_NEWFILE);
	menu_end(&ctx);
	menu_add(&ctx, NULL, 0, false);
	menu_add(&ctx, "Ouvrir dans l'Explorateur", M_FILES, true);
	menu_icon(&ctx, I_FOLDER);
	menu_add(&ctx, "Ouvrir dans le Terminal", M_TERM, true);
	menu_add(&ctx, "Capture d'écran", M_SHOT, true);
	menu_icon(&ctx, I_CAMERA);
	menu_keys(&ctx, "Impr écran");
	menu_add(&ctx, NULL, 0, false);
	menu_add(&ctx, "Paramètres d'affichage", M_DISPLAY, true);
	menu_icon(&ctx, I_SYSTEM);
	menu_add(&ctx, "Personnaliser", M_PERSO, true);
	menu_icon(&ctx, I_EDIT);
	ctx_show();
}
static void new_item(bool dir) {
	mkdir(DESK_DIR, 0755);
	const char *what = dir ? "Nouveau dossier" : "Nouveau document texte", *e = dir ? "" : ".txt";
	char p[600];
	for (int k = 1; k < 100; k++) {
		if (k > 1) snprintf(p, sizeof p, DESK_DIR "/%s (%d)%s", what, k, e);
		else snprintf(p, sizeof p, DESK_DIR "/%s%s", what, e);
		int fd = dir ? -1 : open(p, O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0644);
		if (dir ? !mkdir(p, 0755) : fd >= 0) { if (fd >= 0) close(fd); break; }
		if (errno != EEXIST) return;
	}
	if (chown(DESK_DIR, 1000, 1000) || chown(p, 1000, 1000)) {}
	ops_note(NULL, p);
	reload();
	for (int i = 0; i < n; i++) if (!strcmp(it[i].path, p) && shown) rename_start(i); // comme Windows : le nom est a saisir
}
bool surface_command(int c) {
	if (c >= M_VIEW0 && c <= M_VIEW0 + 2) { set_view(c - M_VIEW0); return true; }
	if (c >= M_SORT0 && c <= M_SORT0 + 3) { sort(c - M_SORT0); return true; }
	switch (c) {
	case M_SHOWICONS: shown = !shown; settings_save(); wm_damage_all(); return true;
	case M_DOPEN: open_chosen(); return true;
	case M_EMPTY: dialog_open(&(Dialog){.title = "Vider la corbeille ?", .icon = I_TRASH, .progress = -1, .text = "Tout ce qu'elle contient sera effacé pour de bon.", .ok = "Vider", .cancel = "Annuler", .done = confirm_empty}); return true;
	case M_REFRESH: reload(); wm_damage_all(); return true;
	case M_CUT: hold(true); return true;
	case M_COPY: hold(false); return true;
	case M_PASTE: mkdir(DESK_DIR, 0755); paste(DESK_DIR); return true;
	case M_PASTE_IN: if (cur >= 0 && it[cur].dir) paste(it[cur].path); return true;
	case M_RENAME: rename_start(cur); return true;
	case M_DEL: remove_chosen(false); return true;
	case M_NEWDIR: new_item(true); return true;
	case M_NEWTXT: new_item(false); return true;
	case M_PROPS: { char **v; int k = chosen_paths(&v); if (k) props_open(v, k); return true; }
	}
	return false;
}

// --- clavier ----------------------------------------------------------------------------------
static void move(int dx, int dy, bool extend) {
	if (cur < 0) { for (int i = 0; i < n; i++) if (!it[i].col && !it[i].row) cur = i; if (cur >= 0) only(cur); return; }
	int best = -1, score = 1 << 30;
	for (int i = 0; i < n; i++) {
		int along = dx ? (it[i].col - it[cur].col) * dx : (it[i].row - it[cur].row) * dy, cross = abs(dx ? it[i].row - it[cur].row : it[i].col - it[cur].col);
		if (along <= 0) continue;
		int s = cross * 1000 + along;
		if (s < score) { score = s; best = i; }
	}
	if (best < 0) return;
	damage(cur);
	if (extend) { select_(best, true); cur = best; } else only(best);
	damage(best);
}
static void ends(bool last) {
	int best = -1;
	for (int i = 0; i < n; i++) if (best < 0 || (last ? order_of(i) > order_of(best) : order_of(i) < order_of(best))) best = i;
	only(best);
}
void surface_key(Key k) {
	if (renaming >= 0) {
		wm_damage(inset(rename_rect(), -4));
		if (k.sym == XKB_KEY_Return || k.sym == XKB_KEY_KP_Enter || k.sym == XKB_KEY_Tab) rename_end(true);
		else if (k.sym == XKB_KEY_Escape) rename_end(false);
		else if (k.sym == XKB_KEY_Left || k.sym == XKB_KEY_Right || k.sym == XKB_KEY_End || k.sym == XKB_KEY_Home) fresh = false;
		else {
			bool types = k.sym == XKB_KEY_BackSpace || k.sym == XKB_KEY_Delete || (k.cp >= 32 && k.cp != 127 && !(k.mods & (M_CTRL | M_ALT))) || ((k.mods & M_CTRL) && (k.cp == 'v' || k.sym == XKB_KEY_v));
			if (fresh && types) { stem[0] = 0; fresh = false; if (k.sym == XKB_KEY_BackSpace || k.sym == XKB_KEY_Delete) k.sym = 0, k.cp = 0; }
			field_key(stem, sizeof stem - sizeof ext, k);
		}
		if (renaming >= 0) wm_damage(inset(rename_rect(), -4));
		return;
	}
	bool ctrl = k.mods & M_CTRL, shift = k.mods & M_SHIFT, enter = k.sym == XKB_KEY_Return || k.sym == XKB_KEY_KP_Enter;
	uint32_t s = lower_sym(k.sym);
	if (k.sym == XKB_KEY_Menu || (shift && k.sym == XKB_KEY_F10)) {
		Rect r = cur >= 0 && shown && it[cur].sel ? item_rect(cur) : rect(W / 2, H / 3, 0, 0);
		surface_context(cur >= 0 && shown && it[cur].sel ? cur : -1, r.x + r.w / 2, r.y + r.h / 2);
		return;
	}
	if (k.sym == XKB_KEY_F5) { reload(); wm_damage_all(); return; }
	if (ctrl && s == 'v') { mkdir(DESK_DIR, 0755); paste(DESK_DIR); return; }
	if (!shown) return;
	if (ctrl && s == 'a') { for (int i = 0; i < n; i++) select_(i, true); return; }
	if (ctrl && s == 'c') { hold(false); return; }
	if (ctrl && s == 'x') { hold(true); return; }
	if (k.sym == XKB_KEY_Left) move(-1, 0, shift);
	else if (k.sym == XKB_KEY_Right) move(1, 0, shift);
	else if (k.sym == XKB_KEY_Up) move(0, -1, shift);
	else if (k.sym == XKB_KEY_Down) move(0, 1, shift);
	else if (k.sym == XKB_KEY_Home) ends(false);
	else if (k.sym == XKB_KEY_End) ends(true);
	else if (enter) open_chosen();
	else if (k.sym == XKB_KEY_F2) rename_start(cur);
	else if (k.sym == XKB_KEY_Delete) remove_chosen(shift);
	else if (k.sym == XKB_KEY_Escape) clear();
	else if (ctrl && (k.sym == XKB_KEY_z || k.sym == XKB_KEY_Z)) { if (!ops_busy() && !ops_undo()) toast(I_LOG, "Annuler", "Rien à annuler."); }
	else if (k.cp > 32 && !ctrl && !(k.mods & M_ALT)) { // la lettre : l'icone suivante qui commence ainsi
		for (int j = 1; j <= n; j++) {
			int i = (imax(cur, 0) + j) % n;
			if ((uint32_t)(it[i].name[0] | 32) == (k.cp | 32)) { only(i); break; }
		}
	}
}
