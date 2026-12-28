// Paint : crayon, pinceau, gomme, remplissage, pipette, texte, formes, selection, annuler, PNG et JPEG.
// Le dessin non enregistre est aussi garde de cote : un arret ne le perd pas.
#include "acces.h"
#include "wm_int.h"
#include <sys/stat.h>
#include <xkbcommon/xkbcommon-keysyms.h>

enum { Z_MBAR = 1, Z_MENU, Z_TOOL, Z_SIZE, Z_COLOR, Z_FILLED, Z_ASK, Z_PICK, Z_UNDO, Z_REDO, Z_ZOOM };
enum { P_SELECT, P_PENCIL, P_BRUSH, P_ERASER, P_FILL, P_PICKER, P_TEXT, P_LINE, P_RECT, P_ELLIPSE, P_ARROW, NTOOL };
enum { C_NEW = 1, C_OPEN, C_SAVE, C_SAVEAS, C_UNDO, C_REDO, C_CUT, C_COPY, C_PASTE, C_DEL, C_SELALL, C_ROT, C_FLIPH, C_FLIPV };
enum { ASK_NEW = 1, ASK_OPEN, ASK_CLOSE };
#define WHITE 0x00ffffff
#define UNDO_MEM (40u << 20)
typedef struct { int x, y, w, h, ow, oh, nw, nh; uint32_t *old, *new_; } Op; // rectangle change, avant et apres
static uint32_t *img, *before;
static int iw, ih, tool = P_BRUSH, size_i = 1, col, zoom = 100, sx, sy;
static Op ops[64];
static int nops, opos, saved, kept = -1, stamp; // stamp : version du dessin
static size_t opmem;
static bool filled, down, recovered;
static int x0_, y0_, lx, ly, drag_kind; // 0 rien, 1 trait, 2 forme, 3 nouvelle selection, 4 deplacement, 5 taille
static uint32_t *fpx; // selection soulevee (ou collage), pas encore posee
static Rect fr, sel;
static int grab_x, grab_y, nw_, nh_;
static char path[PATH_MAX], txt[400];
static bool typing;
static int tx, ty, after; // after : question en attente d'un enregistrement
static Menu menu;
static Ask ask;
static Pick pick;
static bool pick_saving;
static const int sizes[] = {1, 4, 8, 16, 32};
static const uint32_t palette[20] = {0x000000, 0x7f7f7f, 0x880015, 0xed1c24, 0xff7f27, 0xfff200, 0x22b14c, 0x00a2e8, 0x3f48cc, 0xa349a4,
	0xffffff, 0xc3c3c3, 0xb97a57, 0xffaec9, 0xffc90e, 0xefe4b0, 0xb5e61d, 0x99d9ea, 0x7092be, 0xc8bfe7};

static void damage(void) { wm_damage_app(&app_paint); }
static bool dirty(void) { return stamp != saved; }
static int thick(void) { return sizes[size_i]; }
static void target(void) { gfx_target(img, iw, ih); }
static void restore_target(void) { gfx_target(screen_px, W, H); }

// --- annuler, retablir ----------------------------------------------------------------------------
static void op_free(Op *o) { opmem -= (size_t)(o->old ? (size_t)(o->w * o->h) * 8 : 0); free(o->old); free(o->new_); o->old = o->new_ = NULL; }
static void op_drop_first(void) { op_free(&ops[0]); memmove(ops, ops + 1, --nops * sizeof *ops); if (opos) opos--; }
static void begin(void) { // garde l'image d'avant le geste
	free(before);
	before = malloc((size_t)iw * ih * 4);
	if (before) memcpy(before, img, (size_t)iw * ih * 4);
}
static uint32_t *cut_rect(const uint32_t *s, int w, int x, int y, int cw, int ch) {
	uint32_t *o = malloc((size_t)cw * ch * 4 + 4);
	if (o) for (int j = 0; j < ch; j++) memcpy(o + (size_t)j * cw, s + (size_t)(y + j) * w + x, cw * 4);
	return o;
}
static void commit(int ow, int oh) { // ow, oh : taille d'avant
	if (!before) return;
	int ax = 0, ay = 0, bx = iw, by = ih;
	if (ow == iw && oh == ih) { // le plus petit rectangle change
		while (ay < ih && !memcmp(before + (size_t)ay * iw, img + (size_t)ay * iw, iw * 4)) ay++;
		if (ay == ih) goto end;
		while (!memcmp(before + (size_t)(by - 1) * iw, img + (size_t)(by - 1) * iw, iw * 4)) by--;
		ax = iw; bx = 0;
		for (int y = ay; y < by; y++) {
			const uint32_t *a = before + (size_t)y * iw, *b = img + (size_t)y * iw;
			for (int x = 0; x < ax; x++) if (a[x] != b[x]) { ax = x; break; }
			for (int x = iw - 1; x >= bx; x--) if (a[x] != b[x]) { bx = x + 1; break; }
		}
	}
	while (nops > opos) op_free(&ops[--nops]);
	if (saved > opos) saved = -1;
	if (nops == 64) op_drop_first();
	bool resized = ow != iw || oh != ih;
	Op o = {ax, ay, bx - ax, by - ay, ow, oh, iw, ih, NULL, NULL};
	o.old = resized ? cut_rect(before, ow, 0, 0, ow, oh) : cut_rect(before, iw, ax, ay, o.w, o.h);
	o.new_ = cut_rect(img, iw, ax, ay, o.w, o.h);
	if (o.old && o.new_) {
		if (resized) { o.w = iw; o.h = ih; }
		ops[nops++] = o; opos = nops;
		opmem += (size_t)o.w * o.h * 8;
		while (opmem > UNDO_MEM && nops > 1) op_drop_first();
	} else { free(o.old); free(o.new_); }
	stamp++;
end:
	free(before); before = NULL;
}
static bool resize(int w, int h) { // contenu garde en haut a gauche, le reste en blanc
	uint32_t *n = malloc((size_t)w * h * 4);
	if (!n) return false;
	for (size_t i = 0; i < (size_t)w * h; i++) n[i] = WHITE;
	for (int y = 0; y < imin(h, ih); y++) memcpy(n + (size_t)y * w, img + (size_t)y * iw, imin(w, iw) * 4);
	free(img); img = n; iw = w; ih = h;
	return true;
}
static void history(int way) {
	if (way < 0 ? !opos : opos == nops) return;
	Op *o = &ops[way < 0 ? --opos : opos++];
	int w = way < 0 ? o->ow : o->nw, h = way < 0 ? o->oh : o->nh;
	const uint32_t *src = way < 0 ? o->old : o->new_;
	if (o->ow != o->nw || o->oh != o->nh) {
		uint32_t *n = malloc((size_t)w * h * 4);
		if (!n) return;
		memcpy(n, src, (size_t)w * h * 4);
		free(img); img = n; iw = w; ih = h;
	} else for (int j = 0; j < o->h; j++) memcpy(img + (size_t)(o->y + j) * iw + o->x, src + (size_t)j * o->w, o->w * 4);
	stamp++;
}

// --- dessin dans l'image ----------------------------------------------------------------------------
static void stroke(float ax, float ay, float bx, float by) {
	uint32_t c = tool == P_ERASER ? WHITE : palette[col];
	if (tool == P_BRUSH) { target(); line(ax + 0.5f, ay + 0.5f, bx + 0.5f, by + 0.5f, thick() + 1, 0xff000000u | c); restore_target(); return; }
	int t = tool == P_PENCIL ? imax(1, thick() / 4) : thick() * 2, steps = imax(1, imax(abs((int)(bx - ax)), abs((int)(by - ay))));
	for (int i = 0; i <= steps; i++) { // crayon et gomme : des carres nets
		int x = lroundf(ax + (bx - ax) * i / steps) - t / 2, y = lroundf(ay + (by - ay) * i / steps) - t / 2;
		for (int j = imax(0, y); j < imin(ih, y + t); j++) for (int k = imax(0, x); k < imin(iw, x + t); k++) img[(size_t)j * iw + k] = c;
	}
}
static void shape(int ax, int ay, int bx, int by) {
	Color c = 0xff000000u | palette[col];
	float t = imax(1, thick() / 2 + 1);
	bool shift = held_mods() & M_SHIFT;
	if (shift && (tool == P_RECT || tool == P_ELLIPSE)) { int m = imax(abs(bx - ax), abs(by - ay)); bx = ax + (bx < ax ? -m : m); by = ay + (by < ay ? -m : m); }
	if (shift && (tool == P_LINE || tool == P_ARROW)) {
		if (abs(bx - ax) > 2 * abs(by - ay)) by = ay; else if (abs(by - ay) > 2 * abs(bx - ax)) bx = ax;
		else { int m = imin(abs(bx - ax), abs(by - ay)); bx = ax + (bx < ax ? -m : m); by = ay + (by < ay ? -m : m); }
	}
	float x = imin(ax, bx), y = imin(ay, by), x2 = imax(ax, bx), y2 = imax(ay, by);
	target();
	if (tool == P_RECT) {
		if (filled) fill(rect(x, y, x2 - x + 1, y2 - y + 1), c);
		else { int k = t; fill(rect(x, y, x2 - x + 1, k), c); fill(rect(x, y2 - k + 1, x2 - x + 1, k), c); fill(rect(x, y, k, y2 - y + 1), c); fill(rect(x2 - k + 1, y, k, y2 - y + 1), c); }
	} else if (tool == P_ELLIPSE) {
		float cx = (x + x2) / 2 + 0.5f, cy = (y + y2) / 2 + 0.5f, rx = (x2 - x) / 2 + 0.5f, ry = (y2 - y) / 2 + 0.5f;
		if (filled) ellipse(cx, cy, rx, ry, c);
		else { float px = cx + rx, py = cy; for (int i = 1; i <= 180; i++) { float a = i * (float)M_PI / 90, qx = cx + rx * cosf(a), qy = cy + ry * sinf(a); line(px, py, qx, qy, t, c); px = qx; py = qy; } }
	} else {
		line(ax + 0.5f, ay + 0.5f, bx + 0.5f, by + 0.5f, t, c);
		if (tool == P_ARROW) {
			float a = atan2f(by - ay, bx - ax), l = 8 + t * 3;
			for (int s = -1; s <= 1; s += 2) line(bx + 0.5f, by + 0.5f, bx - l * cosf(a + s * 0.5f), by - l * sinf(a + s * 0.5f), t, c);
		}
	}
	restore_target();
}
static void flood(int x, int y) { // lignes par lignes, avec une petite tolerance pour les bords adoucis
	if (x < 0 || y < 0 || x >= iw || y >= ih) return;
	uint32_t from = img[(size_t)y * iw + x] & 0xffffff, to = palette[col];
	uint8_t *done = calloc((size_t)iw * ih, 1);
	int cap = 1024, n = 0, (*stack)[2] = malloc(cap * sizeof *stack);
	if (!done || !stack) { free(done); free(stack); return; }
#define SAME(i) (!done[i] && abs((int)(img[i] >> 16 & 255) - (int)(from >> 16 & 255)) <= 24 && abs((int)(img[i] >> 8 & 255) - (int)(from >> 8 & 255)) <= 24 && abs((int)(img[i] & 255) - (int)(from & 255)) <= 24)
	stack[n][0] = x; stack[n++][1] = y;
	while (n) {
		x = stack[--n][0]; y = stack[n][1];
		size_t row = (size_t)y * iw;
		if (!SAME(row + x)) continue;
		while (x > 0 && SAME(row + x - 1)) x--;
		bool up = false, dn = false;
		for (; x < iw && SAME(row + x); x++) {
			done[row + x] = 1; img[row + x] = to;
			for (int s = -1; s <= 1; s += 2) {
				if (y + s < 0 || y + s >= ih) continue;
				bool *span = s < 0 ? &up : &dn, m = SAME(row + (long)s * iw + x);
				if (m && !*span) {
					if (n == cap) { void *p = realloc(stack, 2 * cap * sizeof *stack); if (!p) goto end; stack = p; cap *= 2; }
					stack[n][0] = x; stack[n++][1] = y + s;
				}
				*span = m;
			}
		}
	}
end:
	free(done); free(stack);
}
static int text_size(void) { static const int s[] = {14, 20, 28, 48, 72}; return s[size_i]; }
static void put_text(void) {
	if (!typing) return;
	typing = false;
	if (!txt[0]) return;
	begin();
	target();
	char l[400];
	int y = ty, ts = text_size();
	for (const char *p = txt;; y += ts * 4 / 3) {
		int n = strcspn(p, "\n");
		snprintf(l, sizeof l, "%.*s", n, p);
		text_at(F_REG, ts, tx, y + ts, 0xff000000u | palette[col], l);
		if (!p[n]) break;
		p += n + 1;
	}
	restore_target();
	commit(iw, ih);
}
static void stamp_float(void) { // pose la selection soulevee ; before a ete pris avant de la soulever
	if (!fpx) return;
	for (int j = imax(0, -fr.y); j < fr.h && fr.y + j < ih; j++)
		for (int i = imax(0, -fr.x); i < fr.w && fr.x + i < iw; i++) img[(size_t)(fr.y + j) * iw + fr.x + i] = fpx[(size_t)j * fr.w + i];
	free(fpx); fpx = NULL;
}
static void settle(void) { // tout ce qui flotte rejoint l'image
	put_text();
	if (fpx) { int w = iw, h = ih; stamp_float(); commit(w, h); }
	sel = rect(0, 0, 0, 0);
}
static void lift(void) {
	if (fpx || empty(sel)) return;
	Rect r = intersect(sel, rect(0, 0, iw, ih));
	if (empty(r)) return;
	begin();
	if (!(fpx = cut_rect(img, iw, r.x, r.y, r.w, r.h))) return;
	fr = r;
	for (int j = r.y; j < r.y + r.h; j++) for (int i = r.x; i < r.x + r.w; i++) img[(size_t)j * iw + i] = WHITE;
}
static void copy_sel(void) {
	Rect r = fpx ? fr : empty(sel) ? rect(0, 0, iw, ih) : intersect(sel, rect(0, 0, iw, ih));
	if (empty(r)) return;
	uint32_t *p = fpx ? cut_rect(fpx, fr.w, 0, 0, fr.w, fr.h) : cut_rect(img, iw, r.x, r.y, r.w, r.h);
	size_t n;
	unsigned char *png = p ? img_png(p, r.w, r.h, 1, &n) : NULL;
	if (png) clip_set_png(png, n, p, r.w, r.h); else free(p);
}
static void del_sel(void) {
	if (!fpx && empty(sel)) return;
	lift();
	free(fpx); fpx = NULL;
	commit(iw, ih);
	sel = rect(0, 0, 0, 0);
}
static void paste(void) {
	int w, h;
	const uint32_t *p = clip_pixels(&w, &h);
	if (!p) { if (typing) { size_t n = strlen(txt); snprintf(txt + n, sizeof txt - n, "%s", clip_get()); } return; }
	settle();
	int ow = iw, oh = ih;
	begin();
	if ((w > iw || h > ih) && !resize(imax(w, iw), imax(h, ih))) return;
	if (iw != ow || ih != oh) { commit(ow, oh); begin(); } // l'agrandissement s'annule a part
	if (!(fpx = cut_rect(p, w, 0, 0, w, h))) return;
	fr = sel = rect(imin(iw - 1, sx * 100 / zoom), imin(ih - 1, sy * 100 / zoom), w, h);
	tool = P_SELECT;
	stamp++;
}
static void turn(int what) { // pivoter, retourner
	settle();
	int ow = iw, oh = ih, nw = what == C_ROT ? ih : iw, nh = what == C_ROT ? iw : ih;
	uint32_t *n = malloc((size_t)nw * nh * 4);
	if (!n) return;
	begin();
	for (int y = 0; y < ih; y++)
		for (int x = 0; x < iw; x++) {
			int dx = what == C_ROT ? ih - 1 - y : what == C_FLIPH ? iw - 1 - x : x, dy = what == C_ROT ? x : what == C_FLIPV ? ih - 1 - y : y;
			n[(size_t)dy * nw + dx] = img[(size_t)y * iw + x];
		}
	free(img); img = n; iw = nw; ih = nh;
	commit(ow, oh);
}

// --- fichier -----------------------------------------------------------------------------------------
static const char *recovery(const char *ext) {
	static char p[96];
	const char *d = access("/data", W_OK) ? "/tmp" : "/data/beretos";
	mkdir(d, 0755);
	snprintf(p, sizeof p, "%s/paint-reprise.%s", d, ext);
	return p;
}
static void forget_recovery(void) { unlink(recovery("png")); unlink(recovery("txt")); kept = -1; }
static void keep_recovery(void) { // copie de cote tant que le dessin n'est pas enregistre
	if (!img || kept == stamp || down) return;
	if (!dirty() && !fpx) { forget_recovery(); kept = stamp; return; }
	uint32_t *p = img;
	if (fpx) { // la selection soulevee compte aussi
		if (!(p = malloc((size_t)iw * ih * 4))) return;
		memcpy(p, img, (size_t)iw * ih * 4);
		for (int j = imax(0, -fr.y); j < fr.h && fr.y + j < ih; j++) for (int i = imax(0, -fr.x); i < fr.w && fr.x + i < iw; i++) p[(size_t)(fr.y + j) * iw + fr.x + i] = fpx[(size_t)j * fr.w + i];
	}
	if (img_save(recovery("png"), p, iw, ih, 1)) { write_atomic(recovery("txt"), path, strlen(path)); kept = stamp; }
	if (p != img) free(p);
}
void paint_flush(void) { if (img) keep_recovery(); }
static void forget_all(void) {
	while (nops) op_free(&ops[--nops]);
	opos = 0; opmem = 0;
	free(fpx); fpx = NULL; free(before); before = NULL;
	sel = rect(0, 0, 0, 0);
	typing = down = false; drag_kind = 0;
	sx = sy = 0;
}
static bool blank(int w, int h) {
	uint32_t *n = malloc((size_t)w * h * 4);
	if (!n) return false;
	for (size_t i = 0; i < (size_t)w * h; i++) n[i] = WHITE;
	forget_all();
	free(img); img = n; iw = w; ih = h;
	path[0] = 0; stamp = saved = 0; kept = -1;
	return true;
}
static void open_file(const char *p) {
	int w, h;
	uint32_t *n = img_load(p, &w, &h);
	if (!n) { toast(I_IMAGE, "Image non ouverte", "PNG ou JPEG, 12 millions de points au plus."); return; }
	forget_all();
	free(img); img = n; iw = w; ih = h;
	snprintf(path, sizeof path, "%s", p);
	stamp = saved = 0; kept = -1;
	forget_recovery();
}
static void save_as(void) { pick_saving = true; pick_open(&pick, true, path[0] ? path : "Sans titre.png", ".png"); }
static void proceed(Win *w, int kind) {
	after = 0;
	if (kind == ASK_NEW) { blank(1152, 648); forget_recovery(); }
	else if (kind == ASK_OPEN) { pick_saving = false; pick_open(&pick, false, doc_dir("Images"), ".png .jpg .jpeg"); }
	else { saved = stamp; forget_recovery(); wm_close(w); }
}
static bool write_to(Win *w, const char *p) {
	settle();
	const char *e = strrchr(p, '.');
	char real[PATH_MAX];
	// Un JPEG ouvert n'est jamais remplace par un PNG sous le meme nom.
	if (e && (!strcasecmp(e, ".jpg") || !strcasecmp(e, ".jpeg"))) { snprintf(real, sizeof real, "%.*s.png", (int)(e - p), p); if (!access(real, F_OK)) { save_as(); return false; } p = real; }
	if (!img_save(p, img, iw, ih, 6)) { toast(I_IMAGE, "Enregistrement impossible", "Le dessin reste ouvert."); after = 0; return false; }
	snprintf(path, sizeof path, "%s", p);
	saved = stamp;
	forget_recovery(); kept = stamp;
	toast(I_IMAGE, "Image enregistrée", path);
	if (after) proceed(w, after);
	return true;
}
static void save(Win *w) { if (path[0]) write_to(w, path); else save_as(); }
static void guard(Win *w, int kind) { // avant de perdre le dessin, la question
	settle();
	if (!dirty()) { proceed(w, kind); return; }
	char b[300];
	const char *n = strrchr(path, '/');
	snprintf(b, sizeof b, "Voulez-vous enregistrer les modifications de\n« %.200s » ?", n ? n + 1 : "Sans titre");
	ask_open(&ask, kind, "Paint", b, "Enregistrer", false);
	ask.alt = "Ne pas enregistrer";
}
static void answer(Win *w, int code, int kind) {
	if (code == A_OK) { after = kind; save(w); }
	else if (code == A_ALT) { saved = stamp; forget_recovery(); proceed(w, kind); }
}
static void picked(Win *w, int r) {
	if (r < 0) { after = 0; return; }
	if (r != 1) return;
	if (pick_saving) write_to(w, pick.path); else open_file(pick.path);
}
void paint_image(const uint32_t *p, int w, int h) {
	wm_launch(&app_paint);
	if (dirty() || fpx || typing) { toast(I_IMAGE, "Un dessin est déjà en cours", "Enregistrez-le, puis recommencez."); return; }
	if (!blank(w, h)) return;
	memcpy(img, p, (size_t)w * h * 4);
	stamp++;
	damage();
}
static void command(Win *w, int c) {
	switch (c) {
	case C_NEW: guard(w, ASK_NEW); break;
	case C_OPEN: guard(w, ASK_OPEN); break;
	case C_SAVE: save(w); break;
	case C_SAVEAS: save_as(); break;
	case C_UNDO: if (fpx || typing) settle(); history(-1); break;
	case C_REDO: settle(); history(1); break;
	case C_CUT: if (fpx || !empty(sel)) { copy_sel(); del_sel(); } break;
	case C_COPY: copy_sel(); break;
	case C_PASTE: paste(); break;
	case C_DEL: del_sel(); break;
	case C_SELALL: settle(); tool = P_SELECT; sel = rect(0, 0, iw, ih); break;
	case C_ROT: case C_FLIPH: case C_FLIPV: turn(c); break;
	}
}

// --- fenetre -----------------------------------------------------------------------------------------
#define TOP 118
#define STAT 26
static const char *const tool_name[] = {"Sélection", "Crayon", "Pinceau", "Gomme", "Remplissage", "Pipette", "Texte", "Ligne", "Rectangle", "Ellipse", "Flèche"};
static Rect view_in(Rect r) { return rect(r.x, r.y + TOP, r.w, r.h - TOP - STAT); }
static Rect canvas(Rect v) { return rect(v.x + 12 - sx, v.y + 12 - sy, iw * zoom / 100, ih * zoom / 100); }
static void to_img(Win *w, int x, int y, int *ix, int *iy) {
	Rect c = canvas(view_in(wm_content(w)));
	*ix = floorf((x - c.x) * 100.f / zoom); *iy = floorf((y - c.y) * 100.f / zoom);
}
static void tool_icon(int t, int x, int y, Color c) { // petits dessins au trait, 20 px
	float w = 1.5f;
	switch (t) {
	case P_SELECT: for (int i = 0; i < 4; i++) { fill(rect(x - 8 + i * 5, y - 7, 3, 1), c); fill(rect(x - 8 + i * 5, y + 6, 3, 1), c); } for (int i = 0; i < 3; i++) { fill(rect(x - 8, y - 5 + i * 4, 1, 3), c); fill(rect(x + 9, y - 5 + i * 4, 1, 3), c); } break;
	case P_PENCIL: line(x - 7, y + 7, x - 5, y + 2, w, c); line(x - 7, y + 7, x - 2, y + 5, w, c); line(x - 5, y + 2, x + 4, y - 7, w, c); line(x - 2, y + 5, x + 7, y - 4, w, c); line(x + 4, y - 7, x + 7, y - 4, w, c); break;
	case P_BRUSH: line(x + 7, y - 7, x, y + 1, 3, c); ellipse(x - 3, y + 4, 4, 4, c); line(x - 6, y + 6, x - 8, y + 8, 2, c); break;
	case P_ERASER: line(x - 8, y + 2, x + 1, y - 7, w, c); line(x + 1, y - 7, x + 8, y, w, c); line(x + 8, y, x - 1, y + 8, w, c); line(x - 1, y + 8, x - 8, y + 2, w, c); line(x - 3, y - 3, x + 4, y + 3, w, c); break;
	case P_FILL: line(x - 8, y, x, y - 8, w, c); line(x, y - 8, x + 6, y - 2, w, c); line(x + 6, y - 2, x - 2, y + 6, w, c); line(x - 2, y + 6, x - 8, y, w, c); line(x - 8, y, x + 6, y - 2, w, c); ellipse(x + 7, y + 5, 2.5f, 3, c); break;
	case P_PICKER: line(x - 8, y + 8, x + 2, y - 2, 2, c); line(x - 1, y - 5, x + 5, y + 1, w, c); ellipse(x + 5, y - 5, 3.5f, 3.5f, c); break;
	case P_TEXT: text(rect(x - 10, y - 10, 20, 20), CENTER, F_BOLD, 18, c, "A"); break;
	case P_LINE: line(x - 7, y + 7, x + 7, y - 7, w, c); break;
	case P_RECT: stroke_round(rect(x - 8, y - 6, 17, 13), 1, c); break;
	case P_ELLIPSE: ring(x, y, 7, w, c); break;
	case P_ARROW: line(x - 7, y + 7, x + 7, y - 7, w, c); line(x + 7, y - 7, x, y - 6, w, c); line(x + 7, y - 7, x + 6, y, w, c); break;
	}
}
static bool square(Rect b, bool on, int id, int arg) {
	bool h = ui_zone(b, id, arg);
	if (on) { fill_round(b, 5, C_ALL, T.soft); stroke_round(b, 5, T.accent); } else if (h) fill_round(b, 5, C_ALL, T.hover);
	return h;
}
static void draw(Win *w, Rect r) {
	(void)w;
	fill(rect(r.x, r.y, r.w, TOP), T.surface);
	static const char *const mb[] = {"Fichier", "Édition", "Image"};
	int x = r.x + 6;
	for (int i = 0; i < 3; i++) {
		Rect b = rect(x, r.y + 3, text_w(F_REG, 14, mb[i]) + 20, 26);
		if (ui_zone(b, Z_MBAR, i)) fill_round(b, 4, C_ALL, T.hover);
		text(b, CENTER, F_REG, 14, T.text, mb[i]);
		x += b.w + 2;
	}
	x += 10;
	Rect u = rect(x, r.y + 1, 30, 30), rd = rect(x + 32, r.y + 1, 30, 30);
	ui_icon_button(u, I_RESTOREF, opos > 0 || fpx, Z_UNDO, 0);
	ui_icon_button(rd, I_FORWARD, opos < nops, Z_REDO, 0);
	// Outils sur deux rangs, tailles, couleurs
	int ox = r.x + 10, oy = r.y + 36;
	for (int i = 0; i < NTOOL; i++) {
		Rect b = rect(ox + i % 6 * 32, oy + i / 6 * 32, 30, 30);
		square(b, i == tool, Z_TOOL, i);
		tool_icon(i, b.x + 15, b.y + 15, T.text);
	}
	x = ox + 6 * 32 + 8;
	fill(rect(x - 4, oy, 1, 62), T.line);
	for (int i = 0; i < 5; i++) {
		Rect b = rect(x + i % 3 * 30, oy + i / 3 * 32, 28, 30);
		square(b, i == size_i, Z_SIZE, i);
		ellipse(b.x + 14, b.y + 15, 1 + i * 2.3f, 1 + i * 2.3f, T.text);
	}
	Rect fb = rect(x + 60, oy + 32, 28, 30);
	square(fb, false, Z_FILLED, 0);
	if (filled) fill_round(rect(fb.x + 6, fb.y + 8, 16, 14), 2, C_ALL, T.text); else stroke_round(rect(fb.x + 6, fb.y + 8, 16, 14), 2, T.text);
	x += 98;
	fill(rect(x - 4, oy, 1, 62), T.line);
	fill_round(rect(x + 2, oy + 8, 42, 42), 6, C_ALL, 0xff000000u | palette[col]);
	stroke_round(rect(x + 2, oy + 8, 42, 42), 6, T.dim);
	x += 52;
	for (int i = 0; i < 20; i++) {
		Rect b = rect(x + i % 10 * 24, oy + 6 + i / 10 * 26, 22, 22);
		ui_zone(b, Z_COLOR, i);
		ellipse(b.x + 11, b.y + 11, 9, 9, 0xff000000u | palette[i]);
		ring(b.x + 11, b.y + 11, i == col ? 10.5f : 9, i == col ? 1.5f : 1, i == col ? T.text : T.edge);
	}
	text(rect(rd.x + 44, r.y + 1, r.x + r.w - rd.x - 56, 30), RIGHT, F_REG, 13, T.dim, tool_name[tool]);
	fill(rect(r.x, r.y + TOP - 1, r.w, 1), T.line);
	Rect v = view_in(r), c = canvas(v);
	fill(v, T.panel);
	Rect old = gfx_clip(v);
	shadow(c, 0, 10, T.shadow);
	img_show(img, iw, ih, c, v);
	float k = zoom / 100.f;
	if (fpx) img_show(fpx, fr.w, fr.h, rect(c.x + fr.x * k, c.y + fr.y * k, fr.w * k, fr.h * k), intersect(v, c));
	Rect s = fpx ? fr : sel;
	if (!empty(s)) {
		Rect b = rect(c.x + s.x * k, c.y + s.y * k, s.w * k, s.h * k);
		for (int i = 0; i < b.w; i += 8) { fill(rect(b.x + i, b.y - 1, 4, 1), 0xff606060); fill(rect(b.x + i, b.y + b.h, 4, 1), 0xff606060); }
		for (int i = 0; i < b.h; i += 8) { fill(rect(b.x - 1, b.y + i, 1, 4), 0xff606060); fill(rect(b.x + b.w, b.y + i, 1, 4), 0xff606060); }
	}
	if (typing) {
		int ts = text_size() * zoom / 100, y = c.y + ty * k, x = c.x + tx * k, wd = 0;
		char l[400];
		for (const char *p = txt;; y += ts * 4 / 3) {
			int n = strcspn(p, "\n");
			snprintf(l, sizeof l, "%.*s", n, p);
			wd = text_at(F_REG, imax(6, ts), x, y + ts, 0xff000000u | palette[col], l);
			if (!p[n]) break;
			p += n + 1;
		}
		fill(rect(x + wd + 1, y + 2, 1, ts + 4), 0xff000000);
	}
	if (drag_kind == 5) stroke_round(rect(c.x, c.y, nw_ * zoom / 100, nh_ * zoom / 100), 0, T.text);
	Rect h = rect(c.x + c.w, c.y + c.h, 8, 8); // poignee : taille de l'image
	fill(h, 0xffffffff); stroke_round(h, 0, 0xff303030);
	gfx_unclip(old);
	int y = r.y + r.h - STAT;
	fill(rect(r.x, y, r.w, STAT), T.surface);
	fill(rect(r.x, y, r.w, 1), T.line);
	char st[160];
	const char *n = strrchr(path, '/');
	snprintf(st, sizeof st, "%s%s   |   %d × %d px%s%s", n ? n + 1 : "Sans titre", dirty() ? " •" : "", iw, ih, recovered ? "   |   " : "", recovered ? "Dessin retrouvé" : "");
	text(rect(r.x + 12, y, r.w - 130, STAT), LEFT, F_REG, 12, T.dim, st);
	char z[16];
	snprintf(z, sizeof z, "%d %%", zoom);
	Rect zb = rect(r.x + r.w - 70, y + 2, 60, STAT - 4);
	if (ui_zone(zb, Z_ZOOM, 0)) fill_round(zb, 3, C_ALL, T.hover);
	text(zb, CENTER, F_REG, 12, T.text, z);
	menu_draw(&menu, r, Z_MENU);
	ask_draw(&ask, r, Z_ASK);
	pick_draw(&pick, r, Z_PICK);
}
static void set_zoom(int z) {
	static const int steps[] = {12, 25, 50, 75, 100, 150, 200, 300, 400, 600, 800};
	int i = 4;
	for (int k = 0; k < 11; k++) if (steps[k] <= zoom) i = k;
	if (z) i = iclamp(i + z, 0, 10); else i = 4;
	sx = sx * steps[i] / zoom; sy = sy * steps[i] / zoom;
	zoom = steps[i];
}
static void mouse(Win *w, int x, int y, int what) {
	if (ask.on || pick.on || menu.on) return;
	Rect v = view_in(wm_content(w)), c = canvas(v);
	int ix, iy;
	to_img(w, x, y, &ix, &iy);
	if (what == MS_RIGHT) return;
	if (what == MS_DOWN) {
		if (!inside(v, x, y)) return;
		recovered = false;
		down = true; x0_ = lx = ix; y0_ = ly = iy; drag_kind = 0;
		if (inside(rect(c.x + c.w - 3, c.y + c.h - 3, 14, 14), x, y)) { settle(); drag_kind = 5; nw_ = iw; nh_ = ih; }
		else if (tool == P_SELECT) {
			Rect s = fpx ? fr : sel;
			if (!empty(s) && inside(s, ix, iy)) { lift(); drag_kind = 4; grab_x = ix - fr.x; grab_y = iy - fr.y; }
			else { settle(); drag_kind = 3; }
		} else if (tool == P_TEXT) {
			put_text();
			if (ix >= 0 && iy >= 0 && ix < iw && iy < ih) { typing = true; txt[0] = 0; tx = ix; ty = iy - text_size() / 2; }
		} else {
			settle();
			if (ix < 0 || iy < 0 || ix >= iw || iy >= ih) return;
			if (tool == P_PICKER) {
				uint32_t p = img[(size_t)iy * iw + ix] & 0xffffff;
				int best = 0, dist = 1 << 30;
				for (int i = 0; i < 20; i++) {
					int dr = (int)(p >> 16) - (int)(palette[i] >> 16), dg = (int)(p >> 8 & 255) - (int)(palette[i] >> 8 & 255), db = (int)(p & 255) - (int)(palette[i] & 255), d = dr * dr + dg * dg + db * db;
					if (d < dist) dist = d, best = i;
				}
				col = best;
			} else if (tool == P_FILL) { begin(); flood(ix, iy); commit(iw, ih); }
			else if (tool >= P_LINE) { begin(); drag_kind = 2; }
			else { begin(); drag_kind = 1; stroke(ix, iy, ix, iy); }
		}
	} else if (!down) return;
	if (drag_kind == 1) stroke(lx, ly, ix, iy);
	if (drag_kind == 2 && before && what != MS_DOWN) { memcpy(img, before, (size_t)iw * ih * 4); shape(x0_, y0_, ix, iy); }
	if (drag_kind == 3) sel = intersect(rect(imin(x0_, ix), imin(y0_, iy), abs(ix - x0_) + 1, abs(iy - y0_) + 1), rect(0, 0, iw, ih));
	if (drag_kind == 4 && fpx) { fr.x = ix - grab_x; fr.y = iy - grab_y; stamp += what == MS_UP; }
	if (drag_kind == 5) { nw_ = iclamp(ix, 1, 4096); nh_ = iclamp(iy, 1, 2304); }
	lx = ix; ly = iy;
	if (what == MS_UP) {
		down = false;
		if (drag_kind == 1 || drag_kind == 2) commit(iw, ih);
		if (drag_kind == 3 && sel.w < 3 && sel.h < 3) sel = rect(0, 0, 0, 0);
		if (drag_kind == 5 && (nw_ != iw || nh_ != ih)) { int ow = iw, oh = ih; begin(); if (resize(nw_, nh_)) commit(ow, oh); }
		drag_kind = 0;
	}
	damage();
}
static void open_menu(Win *w, int which) {
	Zone *z = NULL;
	for (int i = 0; i < w->nzones; i++) if (w->zones[i].id == Z_MBAR && w->zones[i].arg == which) z = &w->zones[i];
	if (!z) return;
	bool s = fpx || !empty(sel);
	int cw, ch;
	menu_open(&menu, z->r.x, z->r.y + z->r.h + 2);
	if (which == 0) {
		menu_add(&menu, "Nouveau\tCtrl+N", C_NEW, true);
		menu_add(&menu, "Ouvrir…\tCtrl+O", C_OPEN, true);
		menu_add(&menu, "Enregistrer\tCtrl+S", C_SAVE, true);
		menu_add(&menu, "Enregistrer sous…", C_SAVEAS, true);
	} else if (which == 1) {
		menu_add(&menu, "Annuler\tCtrl+Z", C_UNDO, opos > 0 || fpx);
		menu_add(&menu, "Rétablir\tCtrl+Y", C_REDO, opos < nops);
		menu_add(&menu, NULL, 0, false);
		menu_add(&menu, "Couper\tCtrl+X", C_CUT, s);
		menu_add(&menu, "Copier\tCtrl+C", C_COPY, true);
		menu_add(&menu, "Coller\tCtrl+V", C_PASTE, clip_pixels(&cw, &ch) != NULL);
		menu_add(&menu, "Supprimer\tSuppr", C_DEL, s);
		menu_add(&menu, "Tout sélectionner\tCtrl+A", C_SELALL, true);
	} else {
		menu_add(&menu, "Pivoter d'un quart de tour", C_ROT, true);
		menu_add(&menu, "Retourner horizontalement", C_FLIPH, true);
		menu_add(&menu, "Retourner verticalement", C_FLIPV, true);
	}
}
static void action(Win *w, int id, int arg) {
	recovered = false;
	if (id == Z_ASK) { int kind = ask.kind; answer(w, ask_pick(&ask, arg), kind); }
	else if (id == Z_PICK) picked(w, pick_action(&pick, arg));
	else if (id == Z_MENU) { int c = menu_pick(&menu, arg); if (c) command(w, c); }
	else if (id == Z_MBAR) open_menu(w, arg);
	else if (id == Z_TOOL) { settle(); tool = arg; }
	else if (id == Z_SIZE) size_i = arg;
	else if (id == Z_COLOR) col = arg;
	else if (id == Z_FILLED) filled = !filled;
	else if (id == Z_UNDO) command(w, C_UNDO);
	else if (id == Z_REDO) command(w, C_REDO);
	else if (id == Z_ZOOM) set_zoom(0);
}
static bool key(Win *w, Key k) {
	bool ctrl = k.mods & M_CTRL, shift = k.mods & M_SHIFT;
	uint32_t s = lower_sym(k.sym);
	if (ask.on) { int kind = ask.kind; answer(w, ask_key(&ask, k), kind); goto out; }
	if (pick.on) { picked(w, pick_key(&pick, k)); goto out; }
	if (menu.on) { int c = menu_key(&menu, k); if (c > 0) command(w, c); goto out; }
	if (typing && !ctrl) {
		if (s == XKB_KEY_Escape) put_text();
		else if (s == XKB_KEY_Return || s == XKB_KEY_KP_Enter) { size_t n = strlen(txt); if (n + 2 < sizeof txt) strcpy(txt + n, "\n"); }
		else if (!field_key(txt, sizeof txt, k)) return false;
		goto out;
	}
	int c = 0;
	if (ctrl && s == XKB_KEY_n) c = C_NEW;
	else if (ctrl && s == XKB_KEY_o) c = C_OPEN;
	else if (ctrl && shift && s == XKB_KEY_s) c = C_SAVEAS;
	else if (ctrl && s == XKB_KEY_s) c = C_SAVE;
	else if (ctrl && s == XKB_KEY_z) c = C_UNDO;
	else if (ctrl && s == XKB_KEY_y) c = C_REDO;
	else if (ctrl && s == XKB_KEY_x) c = C_CUT;
	else if (ctrl && s == XKB_KEY_c) c = C_COPY;
	else if (ctrl && s == XKB_KEY_v) c = C_PASTE;
	else if (ctrl && s == XKB_KEY_a) c = C_SELALL;
	else if (s == XKB_KEY_Delete) c = C_DEL;
	if (c) command(w, c);
	else if (s == XKB_KEY_Escape) settle();
	else if (ctrl && (s == XKB_KEY_plus || s == XKB_KEY_equal || s == XKB_KEY_KP_Add)) set_zoom(1);
	else if (ctrl && (s == XKB_KEY_minus || s == XKB_KEY_KP_Subtract)) set_zoom(-1);
	else if (ctrl && (k.code == 11 || k.code == 82)) set_zoom(0);
	else return false;
out:
	damage();
	return true;
}
static void wheel(Win *w, int d) {
	if (pick.on) { pick_wheel(&pick, d); return; }
	Rect v = view_in(wm_content(w));
	int mw = imax(0, iw * zoom / 100 + 40 - v.w), mh = imax(0, ih * zoom / 100 + 40 - v.h);
	if (held_mods() & M_CTRL) set_zoom(d > 0 ? 1 : -1);
	else if (held_mods() & M_SHIFT) sx = iclamp(sx - d * 60, 0, mw);
	else sy = iclamp(sy - d * 60, 0, mh);
}
static void opened(Win *w) {
	(void)w;
	menu.on = ask.on = recovered = false; after = 0;
	if (img) return;
	int wd, ht;
	uint32_t *p = img_load(recovery("png"), &wd, &ht);
	if (p) { // un dessin non enregistre attendait
		forget_all();
		img = p; iw = wd; ih = ht; stamp = 1; saved = 0; kept = 1; recovered = true;
		if (read_file(recovery("txt"), path, sizeof path) <= 0) path[0] = 0;
		return;
	}
	blank(1152, 648);
}
static void tick(Win *w) { (void)w; keep_recovery(); }
static bool closing(Win *w) {
	if (!img) return true;
	settle();
	if (!dirty()) return true;
	guard(w, ASK_CLOSE);
	return false;
}
static void closed(Win *w) {
	(void)w;
	keep_recovery(); // rien ne reste a garder si tout est enregistre
	forget_all();
	free(img); img = NULL;
	pick_close(&pick);
}
const App app_paint = {.img = "paint", .name = "Paint", .words = "dessin dessiner image peinture", .icon = I_IMAGE, .tile = 0xff3a7bd5,
	.w = 960, .h = 660, .min_w = 640, .min_h = 420, .open = opened, .draw = draw, .action = action, .key = key, .mouse = mouse, .wheel = wheel, .tick = tick, .closing = closing, .close = closed};
