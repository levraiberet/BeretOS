// Outil Capture d'ecran : l'ecran se fige, on choisit une zone, une fenetre ou tout ; puis annoter, enregistrer, copier.
// Comme sous Windows 11, chaque capture est enregistree et copiee d'office, et les annotations suivent.
#include "acces.h"
#include "wm_int.h"
#include <sys/stat.h>
#include <time.h>
#include <xkbcommon/xkbcommon-keysyms.h>

enum { Z_NEW = 1, Z_CMODE, Z_CDELAY, Z_TOOL, Z_COLOR, Z_UNDO, Z_SAVEAS, Z_COPY, Z_PAINT, Z_PICK, Z_DIR };
enum { MODE_RECT, MODE_WIN, MODE_FULL };
enum { K_PEN, K_MARK, K_ERASE };
typedef struct { int tool, color, n, cap; float *pt; } Stroke;
static uint32_t *frozen, *img, *orig; // l'ecran fige ; la capture annotee et intacte
static int fw, fh, iw, ih, mode, delay, tool, color, ns, scap;
static Stroke *st;
static char path[PATH_MAX];
static bool choosing, was_open, dragging, changed, waiting;
static Rect sel, wins[NAPPS + NEXT + 1];
static int nwins, ax, ay;
static Pick pick;
static Rect shown; // ou l'image est affichee
static const Color colors[] = {0xff1a1a1a, 0xffffffff, 0xffe53935, 0xfffdd835, 0xff43a047, 0xff1e88e5};
#define NCOL 6

static void damage(void) { wm_damage_app(&app_capture); }
// --- annotations : rejouees sur la capture intacte, l'annulation est gratuite ------------------------
static void draw_stroke(const Stroke *s, int from) {
	if (s->tool == K_MARK) { // surligneur : chaque point du trace une seule fois, en transparence
		float x0 = s->pt[0], y0 = s->pt[1], x1 = x0, y1 = y0;
		for (int i = 0; i < s->n; i++) { x0 = fminf(x0, s->pt[2 * i]); x1 = fmaxf(x1, s->pt[2 * i]); y0 = fminf(y0, s->pt[2 * i + 1]); y1 = fmaxf(y1, s->pt[2 * i + 1]); }
		int bx = imax(0, x0 - 10), by = imax(0, y0 - 10), bx2 = imin(iw, x1 + 11), by2 = imin(ih, y1 + 11);
		if (bx2 <= bx || by2 <= by) return;
		uint8_t *mask = calloc(bx2 - bx, by2 - by);
		if (!mask) return;
		for (int i = 0; i < s->n; i++) {
			float ux = s->pt[2 * i], uy = s->pt[2 * i + 1], vx = s->pt[2 * (i + 1 < s->n ? i + 1 : i)], vy = s->pt[2 * (i + 1 < s->n ? i + 1 : i) + 1];
			float dx = vx - ux, dy = vy - uy, l2 = dx * dx + dy * dy;
			for (int y = imax(by, fminf(uy, vy) - 10); y < imin(by2, fmaxf(uy, vy) + 11); y++)
				for (int x = imax(bx, fminf(ux, vx) - 10); x < imin(bx2, fmaxf(ux, vx) + 11); x++) {
					float t = l2 > 0 ? ((x - ux) * dx + (y - uy) * dy) / l2 : 0;
					t = t < 0 ? 0 : t > 1 ? 1 : t;
					if (hypotf(x - ux - t * dx, y - uy - t * dy) <= 9) mask[(y - by) * (bx2 - bx) + x - bx] = 1;
				}
		}
		Color c = colors[s->color];
		for (int y = by; y < by2; y++)
			for (int x = bx; x < bx2; x++)
				if (mask[(y - by) * (bx2 - bx) + x - bx]) { // produit des couleurs : le texte reste lisible
					uint32_t p = img[(size_t)y * iw + x], r = (p >> 16 & 255) * (c >> 16 & 255) / 255, g = (p >> 8 & 255) * (c >> 8 & 255) / 255, b = (p & 255) * (c & 255) / 255;
					img[(size_t)y * iw + x] = r << 16 | g << 8 | b;
				}
		free(mask);
		return;
	}
	for (int i = from; i < s->n; i++) {
		int j = i ? i - 1 : 0;
		float ux = s->pt[2 * j], uy = s->pt[2 * j + 1], vx = s->pt[2 * i], vy = s->pt[2 * i + 1];
		if (s->tool == K_PEN) { gfx_target(img, iw, ih); line(ux, uy, vx, vy, 4, colors[s->color]); gfx_target(screen_px, W, H); continue; }
		int steps = 1 + hypotf(vx - ux, vy - uy) / 4;
		for (int k = 0; k <= steps; k++) { // gomme : la capture d'origine revient
			int cx = ux + (vx - ux) * k / steps, cy = uy + (vy - uy) * k / steps;
			for (int y = imax(0, cy - 12); y < imin(ih, cy + 12); y++)
				if (imin(iw, cx + 12) > imax(0, cx - 12)) memcpy(img + (size_t)y * iw + imax(0, cx - 12), orig + (size_t)y * iw + imax(0, cx - 12), (imin(iw, cx + 12) - imax(0, cx - 12)) * 4);
		}
	}
}
static void replay(void) {
	memcpy(img, orig, (size_t)iw * ih * 4);
	for (int i = 0; i < ns; i++) draw_stroke(&st[i], 0);
}
static void clear_strokes(void) { while (ns) free(st[--ns].pt); }
static void copy_clip(void) {
	size_t n;
	unsigned char *png = img_png(img, iw, ih, 1, &n);
	uint32_t *px = malloc((size_t)iw * ih * 4);
	if (png && px) { memcpy(px, img, (size_t)iw * ih * 4); clip_set_png(png, n, px, iw, ih); }
	else { free(png); free(px); }
}
static void save_changes(void) { // les annotations rejoignent le fichier deja enregistre
	if (!changed || !img) return;
	if (path[0] && img_save(path, img, iw, ih, 6)) changed = false;
}
static void keep(void) { // nouvelle capture : fichier et presse-papiers, sans rien demander
	const char *dir = doc_dir("captures");
	char name[64];
	time_t t = time(NULL);
	strftime(name, sizeof name, "capture-%Y-%m-%d-%H%M%S", localtime(&t));
	snprintf(path, sizeof path, "%s/%s.png", dir, name);
	for (int i = 2; !access(path, F_OK) && i < 100; i++) snprintf(path, sizeof path, "%s/%s-%d.png", dir, name, i);
	copy_clip();
	if (img_save(path, img, iw, ih, 6)) toast(I_CAMERA, "Capture enregistrée et copiée", path);
	else { toast(I_CAMERA, "Capture copiée, non enregistrée", "Utilisez Enregistrer sous."); path[0] = 0; changed = true; }
}
static void take(Rect r) {
	r = intersect(r, rect(0, 0, fw, fh));
	if (r.w < 3 || r.h < 3) return;
	uint32_t *a = malloc((size_t)r.w * r.h * 4), *b = malloc((size_t)r.w * r.h * 4);
	if (!a || !b) { free(a); free(b); return; }
	save_changes();
	for (int y = 0; y < r.h; y++) memcpy(a + (size_t)y * r.w, frozen + (size_t)(r.y + y) * fw + r.x, r.w * 4);
	memcpy(b, a, (size_t)r.w * r.h * 4);
	free(img); free(orig); img = a; orig = b; iw = r.w; ih = r.h;
	clear_strokes();
	changed = false;
	keep();
}
static void leave(Win *w, bool taken) {
	choosing = dragging = false;
	free(frozen); frozen = NULL;
	wm_ext_state(w, X_UNFULL);
	if (!taken && !was_open && !img) wm_close(w);
	else wm_damage_all();
}
static void finish(Win *w, Rect r) { take(r); leave(w, true); }
void capture_start(void) {
	Win *w = wm_win(&app_capture);
	if (choosing) return;
	was_open = w->open;
	nwins = 0;
	for (int i = nopen - 1; i >= 0; i--) if (!order[i]->min && order[i] != w && nwins < NAPPS + NEXT) wins[nwins++] = order[i]->r;
	wins[nwins++] = rect(0, H - BAR, W, BAR);
	bool min = w->min;
	if (w->open) w->min = true; // l'outil ne se photographie pas
	const uint32_t *s = wm_recompose();
	w->min = min;
	free(frozen);
	if (!(frozen = malloc((size_t)W * H * 4))) return;
	memcpy(frozen, s, (size_t)W * H * 4);
	fw = W; fh = H;
	wm_launch(&app_capture);
	choosing = true; dragging = false; sel = rect(0, 0, 0, 0);
	pick_close(&pick);
	wm_ext_state(w, X_FULL);
	wm_damage_all();
	if (mode == MODE_FULL) finish(w, rect(0, 0, fw, fh));
}
static void delayed(char *out, int status, int arg) { (void)out; (void)status; (void)arg; waiting = false; capture_start(); }
static void begin(Win *w) {
	save_changes();
	if (!delay) { capture_start(); return; }
	if (waiting) return;
	waiting = true;
	wm_minimize(w);
	job_run((const char *const[]){"sleep", delay == 3 ? "3" : "10", NULL}, delayed, 0);
}
// --- dessin ------------------------------------------------------------------------------------------
static const char *const modes[] = {"Rectangle", "Fenêtre", "Plein écran"};
static Rect choice_rect(int i) { return rect(fw / 2 - 196 + i * 116, 12, 112, 36); } // i = 3 : fermer
static void draw_choose(Rect r) {
	blit(frozen, fw, fh, r.x, r.y, false);
	Color dim = 0x73000000;
	if (empty(sel)) fill(r, dim);
	else {
		fill(rect(0, 0, r.w, sel.y), dim);
		fill(rect(0, sel.y, sel.x, sel.h), dim);
		fill(rect(sel.x + sel.w, sel.y, r.w - sel.x - sel.w, sel.h), dim);
		fill(rect(0, sel.y + sel.h, r.w, r.h - sel.y - sel.h), dim);
		stroke_round(inset(sel, -1), 0, 0xffffffff);
		char s[32];
		snprintf(s, sizeof s, "%d × %d", sel.w, sel.h);
		Rect l = rect(sel.x, sel.y + sel.h + 6, text_w(F_REG, 13, s) + 16, 24);
		fill_round(l, 4, C_ALL, T.surface);
		text(l, CENTER, F_REG, 13, T.text, s);
	}
	Rect bar = rect(fw / 2 - 204, 6, 408, 48);
	shadow(bar, 8, 20, T.shadow);
	fill_round(bar, 8, C_ALL, T.surface);
	stroke_round(bar, 8, T.line);
	for (int i = 0; i < 3; i++) {
		Rect c = choice_rect(i);
		if (i == mode) { fill_round(c, 5, C_ALL, T.hover); fill_round(rect(c.x + c.w / 2 - 10, c.y + c.h - 4, 20, 3), 1, C_ALL, T.accent); }
		text(c, CENTER, F_REG, 14, T.text, modes[i]);
	}
	Rect x = choice_rect(3);
	icon(I_CLOSE, x.x + 20, x.y + 18, 16, T.text);
}
static int chip(int x, int y, const char *label, bool on, bool en, int id, int arg) {
	int w = text_w(F_REG, 13, label) + 20;
	Rect b = rect(x, y, w, 30);
	bool h = en && ui_zone(b, id, arg);
	if (on) fill_round(b, 5, C_ALL, T.soft); else if (h) fill_round(b, 5, C_ALL, T.hover);
	if (on) stroke_round(b, 5, T.accent);
	text(b, CENTER, F_REG, 13, en ? T.text : T.line, label);
	return w + 4;
}
static void draw(Win *w, Rect r) {
	if (choosing) { draw_choose(w->r); return; }
	fill_round(r, w->max ? 0 : 8, C_BL | C_BR, T.surface);
	int x = r.x + 10, y = r.y + 8;
	x += ui_button(x, y - 1, "Nouveau", B_PRIMARY, true, Z_NEW, 0) + 12;
	for (int i = 0; i < 3; i++) x += chip(x, y, modes[i], i == mode, true, Z_CMODE, i);
	char d[24];
	snprintf(d, sizeof d, delay ? "Délai : %d s" : "Sans délai", delay);
	x += chip(x + 8, y, d, false, true, Z_CDELAY, 0) + 8;
	y += 40; x = r.x + 10;
	static const char *const tools[] = {"Stylo", "Surligneur", "Gomme"};
	for (int i = 0; i < 3; i++) x += chip(x, y, tools[i], i == tool, img, Z_TOOL, i);
	x += 8;
	for (int i = 0; i < NCOL; i++, x += 24) {
		Rect b = rect(x, y + 4, 22, 22);
		ui_zone(b, Z_COLOR, i);
		ellipse(x + 11, y + 15, 8, 8, colors[i]);
		if (i == color) ring(x + 11, y + 15, 10.5f, 1.5f, T.text); else ring(x + 11, y + 15, 8, 1, T.edge);
	}
	x += 8;
	x += chip(x, y, "Annuler", false, ns, Z_UNDO, 0);
	chip(x, y, "Copier", false, img, Z_COPY, 0);
	int by = r.y + r.h - 40;
	Rect v = rect(r.x + 10, r.y + 88, r.w - 20, r.h - 88 - 48);
	fill_round(v, 6, C_ALL, T.panel);
	if (img) {
		float k = fminf(1, fminf((v.w - 16.f) / iw, (v.h - 16.f) / ih));
		int dw = imax(1, iw * k), dh = imax(1, ih * k);
		shown = rect(v.x + (v.w - dw) / 2, v.y + (v.h - dh) / 2, dw, dh);
		img_show(img, iw, ih, shown, v);
		x = r.x + 10;
		x += chip(x, by, "Enregistrer sous…", false, true, Z_SAVEAS, 0);
		x += chip(x, by, "Modifier dans Paint", false, true, Z_PAINT, 0);
		x += chip(x, by, "Ouvrir le dossier", false, path[0], Z_DIR, 0);
		if (path[0]) text(rect(x + 8, by, r.x + r.w - x - 18, 30), RIGHT, F_REG, 12, T.dim, strrchr(path, '/') + 1);
	} else {
		text(rect(v.x, v.y + v.h / 2 - 26, v.w, 24), CENTER, F_BOLD, 15, T.text, "Cliquez sur Nouveau pour capturer l'écran");
		text(rect(v.x, v.y + v.h / 2 + 2, v.w, 22), CENTER, F_REG, 13, T.dim, "Raccourci : Windows + Maj + S");
	}
	pick_draw(&pick, r, Z_PICK);
}
static void picked(int r) {
	if (r != 1 || !img) return;
	if (img_save(pick.path, img, iw, ih, 6)) { snprintf(path, sizeof path, "%s", pick.path); changed = false; toast(I_CAMERA, "Capture enregistrée", path); }
	else toast(I_CAMERA, "Enregistrement impossible", "Choisissez un autre dossier.");
}
static void save_as(void) { pick_open(&pick, true, path[0] ? path : "capture.png", ".png"); }
static void undo(void) {
	if (!ns) return;
	free(st[--ns].pt);
	replay();
	changed = true;
	save_changes(); copy_clip();
}
static void action(Win *w, int id, int arg) {
	if (id == Z_NEW) begin(w);
	else if (id == Z_CMODE) mode = arg;
	else if (id == Z_CDELAY) delay = delay == 0 ? 3 : delay == 3 ? 10 : 0;
	else if (id == Z_TOOL) { tool = arg; if (arg == K_MARK && color < 2) color = 3; }
	else if (id == Z_COLOR) color = arg;
	else if (id == Z_UNDO) undo();
	else if (id == Z_COPY && img) { copy_clip(); toast(I_CAMERA, "Capture copiée", "Elle est dans le presse-papiers."); }
	else if (id == Z_SAVEAS) save_as();
	else if (id == Z_PAINT && img) { save_changes(); paint_image(img, iw, ih); }
	else if (id == Z_DIR && path[0]) { save_changes(); fichiers_dir(doc_dir("captures")); }
	else if (id == Z_PICK) picked(pick_action(&pick, arg));
}
static void point(Stroke *s, int x, int y) {
	if (s->n == s->cap) {
		float *p = realloc(s->pt, (s->cap + 64) * 2 * sizeof *p);
		if (!p) return;
		s->pt = p; s->cap += 64;
	}
	s->pt[2 * s->n] = (x - shown.x) * (float)iw / shown.w;
	s->pt[2 * s->n + 1] = (y - shown.y) * (float)ih / shown.h;
	s->n++;
}
static void mouse(Win *w, int x, int y, int what) {
	if (choosing) {
		if (what == MS_RIGHT) { leave(w, false); return; }
		if (what == MS_DOWN) {
			for (int i = 0; i < 4; i++)
				if (inside(choice_rect(i), x, y)) {
					if (i == 3) leave(w, false);
					else { mode = i; sel = rect(0, 0, 0, 0); if (i == MODE_FULL) finish(w, rect(0, 0, fw, fh)); else wm_damage_all(); }
					return;
				}
			dragging = true; ax = x; ay = y;
			sel = rect(x, y, 0, 0);
		}
		if (!dragging) return;
		if (mode == MODE_WIN) {
			sel = rect(0, 0, 0, 0);
			for (int i = 0; i < nwins && empty(sel); i++) if (inside(wins[i], x, y)) sel = intersect(wins[i], rect(0, 0, fw, fh));
		} else sel = rect(imin(ax, x), imin(ay, y), abs(x - ax) + 1, abs(y - ay) + 1);
		if (what == MS_UP) {
			dragging = false;
			if (sel.w >= 3 && sel.h >= 3) finish(w, sel);
			else sel = rect(0, 0, 0, 0);
		}
		wm_damage_all();
		return;
	}
	if (!img || pick.on) return;
	if (what == MS_DOWN) {
		if (!inside(shown, x, y)) return;
		if (ns == scap) { Stroke *p = realloc(st, (scap + 32) * sizeof *p); if (!p) return; st = p; scap += 32; }
		st[ns] = (Stroke){.tool = tool, .color = color};
		point(&st[ns], x, y);
		if (!st[ns].n) return;
		ns++; dragging = true;
		if (tool != K_MARK) draw_stroke(&st[ns - 1], 0);
	} else if (what == MS_MOVE && dragging) {
		point(&st[ns - 1], x, y);
		if (tool == K_MARK) replay(); else draw_stroke(&st[ns - 1], st[ns - 1].n - 1);
	} else if (what == MS_UP && dragging) {
		dragging = false;
		if (tool == K_MARK) replay();
		changed = true;
		save_changes(); copy_clip();
	} else return;
	damage();
}
static bool key(Win *w, Key k) {
	bool ctrl = k.mods & M_CTRL;
	uint32_t s = lower_sym(k.sym);
	if (choosing) {
		if (s == XKB_KEY_Escape) leave(w, false);
		return true;
	}
	if (pick.on) picked(pick_key(&pick, k));
	else if (ctrl && s == XKB_KEY_n) begin(w);
	else if (ctrl && s == XKB_KEY_z) undo();
	else if (ctrl && s == XKB_KEY_c && img) copy_clip();
	else if (ctrl && s == XKB_KEY_s && img) save_as();
	else return false;
	damage();
	return true;
}
static void wheel(Win *w, int d) { (void)w; if (pick.on) pick_wheel(&pick, d); }
static bool closing(Win *w) {
	if (choosing) { leave(w, false); return false; }
	save_changes();
	if (changed && img) { save_as(); toast(I_CAMERA, "Capture pas encore enregistrée", "Choisissez où l'enregistrer."); changed = false; return false; }
	return true;
}
static void closed(Win *w) {
	(void)w;
	save_changes();
	clear_strokes();
	free(st); free(img); free(orig); free(frozen);
	st = NULL; img = orig = frozen = NULL; scap = 0;
	choosing = dragging = changed = false;
	path[0] = 0;
	pick_close(&pick);
}
const App app_capture = {.img = "capture", .name = "Outil Capture", .words = "capture ecran photo snipping screenshot", .icon = I_CAMERA, .tile = 0xff6a6a6a,
	.w = 760, .h = 520, .min_w = 640, .min_h = 320, .draw = draw, .action = action, .key = key, .mouse = mouse, .wheel = wheel, .closing = closing, .close = closed};
