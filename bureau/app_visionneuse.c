// Photos : PNG et JPEG, decodes par un processus a part dans une memoire partagee. Zoom, rotation,
// plein ecran, bande des images voisines, mise a la Corbeille.
#include "app_fichiers.h"
#include <png.h>
#include <turbojpeg.h>
#include <xkbcommon/xkbcommon-keysyms.h>

enum { Z_PREV_I = 1, Z_NEXT_I, Z_FIT, Z_ONE, Z_LESS, Z_MORE, Z_ROT, Z_FILES, Z_DEL, Z_FULL, Z_INFO, Z_STRIP };
#define BIG 2560 // au-dela, l'image est reduite au decodage
#define TOP 48
#define STRIP 80
#define CELL 64
static char path[PATH_MAX], **list;
static int nlist, at;
static uint32_t *img, *cache;
static int iw, ih, ow, oh, rot, serial, orient;
static size_t imgbytes;
static off_t fsize;
static bool loading, failed, running; // running : un seul decodage a la fois
static float zoom, cx, cy; // zoom : pixels d'ecran par pixel d'origine (0 : ajuste) ; centre en pixels decodes
static struct { int serial, vw, vh, rot; float k, cx, cy; Color bg; } key_;
static Color back_;

#define base path_base
bool image_name(const char *n) {
	const char *d = strrchr(n, '.');
	return d && (!strcasecmp(d, ".png") || !strcasecmp(d, ".jpg") || !strcasecmp(d, ".jpeg"));
}
static unsigned char *slurp(const char *p, size_t max, size_t *n) {
	FILE *f = fopen(p, "re");
	unsigned char *b = f ? malloc(max) : NULL;
	*n = b ? fread(b, 1, max, f) : 0;
	if (f) fclose(f);
	return b;
}
static int exif_orientation(const unsigned char *d, size_t n) { // les photos de telephone sont couchees
	for (size_t i = 2; i + 4 < n && d[i] == 0xff;) {
		size_t l = d[i + 2] << 8 | d[i + 3];
		if (d[i + 1] == 0xe1 && i + 18 < n && !memcmp(d + i + 4, "Exif\0\0", 6)) {
			const unsigned char *t = d + i + 10;
			size_t m = n - i - 10;
			bool le = t[0] == 'I';
#define U16(p) (le ? t[p] | t[(p) + 1] << 8 : t[p] << 8 | t[(p) + 1])
			size_t o = le ? U16(4) : U16(6);
			if (o + 2 > m) return 0;
			int c = U16(o);
			for (int k = 0; k < c && o + 2 + 12 * (k + 1) <= m; k++)
				if (U16(o + 2 + 12 * k) == 0x112) { int v = U16(o + 10 + 12 * k); return v == 6 ? 1 : v == 3 ? 2 : v == 8 ? 3 : 0; }
			return 0;
		}
		if (d[i + 1] == 0xda) break;
		i += 2 + l;
	}
	return 0;
}
static void shrink(uint32_t *out, int w, int h, const uint32_t *s, int sw, int sh) { // moyenne par blocs
	for (int y = 0; y < h; y++) {
		int y0 = (int64_t)y * sh / h, y1 = imax(y0 + 1, (int64_t)(y + 1) * sh / h);
		for (int x = 0; x < w; x++) {
			int x0 = (int64_t)x * sw / w, x1 = imax(x0 + 1, (int64_t)(x + 1) * sw / w);
			unsigned a = 0, r = 0, g = 0, b = 0, c = (x1 - x0) * (y1 - y0);
			for (int j = y0; j < y1; j++)
				for (int i = x0; i < x1; i++) { uint32_t p = s[(size_t)j * sw + i]; a += p >> 24; r += p >> 16 & 255; g += p >> 8 & 255; b += p & 255; }
			out[(size_t)y * w + x] = (uint32_t)(a / c) << 24 | (r / c) << 16 | (g / c) << 8 | b / c;
		}
	}
}
static bool is_png(const char *p) { const char *d = strrchr(p, '.'); return d && !strcasecmp(d, ".png"); }
bool image_info(const char *p, int *w, int *h, int *o) { // dimensions seules
	struct stat st;
	*w = *h = *o = 0;
	if (!image_name(p) || stat(p, &st) || !S_ISREG(st.st_mode) || st.st_size > 200 << 20) return false;
	if (is_png(p)) {
		png_image i = {.version = PNG_IMAGE_VERSION};
		if (png_image_begin_read_from_file(&i, p)) *w = i.width, *h = i.height;
		png_image_free(&i);
	} else {
		size_t n;
		unsigned char *b = slurp(p, st.st_size < 16 << 20 ? st.st_size + 1 : 16 << 20, &n); // EXIF et profils precedent parfois les dimensions
		tjhandle t = tjInitDecompress();
		int sub, cs, x, y;
		if (b && t && !tjDecompressHeader3(t, b, n, &x, &y, &sub, &cs)) *w = x, *h = y, *o = exif_orientation(b, n);
		if (t) tjDestroy(t);
		free(b);
	}
	return *w > 0 && *h > 0 && (int64_t)*w * *h <= 100 * 1000 * 1000;
}
bool image_decode(const char *path_, uint32_t *out, int w, int h) { // dans un processus copie
	if (is_png(path_)) {
		png_image p = {.version = PNG_IMAGE_VERSION};
		if (!png_image_begin_read_from_file(&p, path_) || (int64_t)p.width * p.height > 100 * 1000 * 1000) return false;
		p.format = PNG_FORMAT_BGRA;
		uint32_t *s = malloc(PNG_IMAGE_SIZE(p));
		if (!s || !png_image_finish_read(&p, NULL, s, 0, NULL)) { free(s); return false; }
		shrink(out, w, h, s, p.width, p.height);
		free(s);
		return true;
	}
	struct stat st;
	if (stat(path_, &st) || st.st_size > 200 << 20) return false;
	size_t n;
	unsigned char *d = slurp(path_, st.st_size, &n);
	tjhandle t = tjInitDecompress();
	int ow, oh, sub, cs = 0, k, count;
	if (!d || !t || tjDecompressHeader3(t, d, n, &ow, &oh, &sub, &cs) || (int64_t)ow * oh > 100 * 1000 * 1000) return false;
	int sw = ow, sh = oh;
	tjscalingfactor *f = tjGetScalingFactors(&count);
	for (k = 0; f && k < count; k++) { // la plus petite echelle qui couvre la taille voulue
		int x = TJSCALED(ow, f[k]), y = TJSCALED(oh, f[k]);
		if (x >= w && y >= h && x < sw) sw = x, sh = y;
	}
	uint32_t *s = malloc((size_t)sw * sh * 4);
	if (!s) return false;
	bool cmyk = cs == TJCS_CMYK || cs == TJCS_YCCK; // images d'imprimeur : converties a la main
	if (tjDecompress2(t, d, n, (unsigned char *)s, sw, sw * 4, sh, cmyk ? TJPF_CMYK : TJPF_BGRA, 0) && tjGetErrorCode(t) == TJERR_FATAL) return false;
	for (size_t i = 0; cmyk && i < (size_t)sw * sh; i++) { // encres inversees (Adobe)
		uint32_t p = s[i], q = p >> 24;
		s[i] = 0xff000000u | (p & 255) * q / 255 << 16 | (p >> 8 & 255) * q / 255 << 8 | (p >> 16 & 255) * q / 255;
	}
	shrink(out, w, h, s, sw, sh);
	free(s); free(d); tjDestroy(t);
	return true;
}
static void decode(void) { if (!image_decode(path, img, iw, ih)) _exit(1); }
static void drop(void) {
	if (img) munmap(img, imgbytes);
	img = NULL; imgbytes = 0; loading = false; serial++;
}
static void done(char *out, int status, int arg);
static void start(void) { running = true; job_call(decode, done, serial); }
static void done(char *out, int status, int arg) {
	(void)out;
	running = false;
	if (arg != serial) { if (loading) start(); return; } // on a change d'image entre-temps
	loading = false;
	if (status) { drop(); failed = true; }
	wm_damage_app(&app_visionneuse);
}
static void load(void) {
	drop();
	failed = false; zoom = 0; orient = 0; ow = oh = 0;
	struct stat st;
	if (stat(path, &st) || !S_ISREG(st.st_mode)) { failed = true; return; }
	fsize = st.st_size;
	if (!image_info(path, &ow, &oh, &orient)) { failed = true; return; }
	rot = orient;
	float s = fminf(1, (float)BIG / imax(ow, oh));
	iw = imax(1, ow * s); ih = imax(1, oh * s);
	cx = iw / 2.f; cy = ih / 2.f;
	imgbytes = (size_t)iw * ih * 4;
	img = mmap(NULL, imgbytes, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	if (img == MAP_FAILED) { img = NULL; failed = true; return; }
	loading = true;
	if (!running) start(); // fleche maintenue : les images intermediaires sont sautees
}
static int by_name(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }
static void forget(void) { while (nlist) free(list[--nlist]); free(list); list = NULL; at = 0; }
static void scan(void) { // les images voisines, pour passer de l'une a l'autre
	forget();
	char dir[PATH_MAX];
	snprintf(dir, sizeof dir, "%.*s", imax(1, base(path) - path - 1), path);
	DIR *d = opendir(dir);
	struct dirent *e;
	int cap = 0;
	while (d && (e = readdir(d)) && nlist < 5000) {
		if (e->d_name[0] == '.' || !image_name(e->d_name)) continue;
		if (nlist == cap) { char **t = realloc(list, (cap + 64) * sizeof *t); if (!t) break; list = t; cap += 64; }
		list[nlist++] = strdup(e->d_name);
	}
	if (d) closedir(d);
	if (nlist) qsort(list, nlist, sizeof *list, by_name);
	for (int i = 0; i < nlist; i++) if (!strcmp(list[i], base(path))) at = i;
}
void viewer_open(const char *p) {
	char copy[PATH_MAX];
	snprintf(copy, sizeof copy, "%s", p);
	wm_launch(&app_visionneuse);
	strcpy(path, copy);
	scan();
	load();
	wm_damage_app(&app_visionneuse);
}
static void step(int d) {
	if (nlist < 2) return;
	at = (at + d + nlist) % nlist;
	char *s = path + (base(path) - path);
	snprintf(s, sizeof path - (s - path), "%s", list[at]);
	load();
}
static bool full_;
static bool strip(void) { return nlist > 1 && !full_; }
static Rect view(Rect r) { return full_ ? r : rect(r.x, r.y + TOP, r.w, r.h - TOP - (strip() ? STRIP : 0)); }
static float fit_zoom(Rect v) {
	int w = rot & 1 ? oh : ow, h = rot & 1 ? ow : oh;
	return fminf(1, fminf((v.w - 16.f) / imax(1, w), (v.h - 16.f) / imax(1, h)));
}
static float scale(Rect v) { return zoom > 0 ? zoom : fit_zoom(v); }
// Ecran vers image decodee, rotation comprise.
static void to_image(float k, float dx, float dy, float *x, float *y) {
	float a = dx / k, b = dy / k;
	*x = cx + (rot == 0 ? a : rot == 1 ? b : rot == 2 ? -a : -b);
	*y = cy + (rot == 0 ? b : rot == 1 ? -a : rot == 2 ? -b : a);
}
static uint32_t sample(float x, float y) {
	x -= 0.5f; y -= 0.5f;
	int x0 = floorf(x), y0 = floorf(y);
	unsigned fx = (x - x0) * 256, fy = (y - y0) * 256;
	int x1 = iclamp(x0 + 1, 0, iw - 1), y1 = iclamp(y0 + 1, 0, ih - 1);
	x0 = iclamp(x0, 0, iw - 1); y0 = iclamp(y0, 0, ih - 1);
	uint32_t p[4] = {img[(size_t)y0 * iw + x0], img[(size_t)y0 * iw + x1], img[(size_t)y1 * iw + x0], img[(size_t)y1 * iw + x1]}, o = 0;
	for (int s = 0; s < 32; s += 8) {
		unsigned a = (p[0] >> s & 255) * (256 - fx) + (p[1] >> s & 255) * fx, b = (p[2] >> s & 255) * (256 - fx) + (p[3] >> s & 255) * fx;
		o |= (uint32_t)((a * (256 - fy) + b * fy) >> 16) << s;
	}
	return o;
}
static uint32_t over(uint32_t c, uint32_t bg) {
	unsigned a = c >> 24;
	if (a == 255) return c;
	uint32_t o = 0xff000000u;
	for (int s = 0; s < 24; s += 8) o |= (((c >> s & 255) * a + (bg >> s & 255) * (255 - a)) / 255) << s;
	return o;
}
static void render(Rect v) {
	float k = scale(v) * ow / iw; // pixels d'ecran par pixel decode
	if (key_.serial == serial && key_.vw == v.w && key_.vh == v.h && key_.rot == rot && key_.k == k && key_.cx == cx && key_.cy == cy && key_.bg == back_ && cache) return;
	uint32_t *c = realloc(cache, (size_t)v.w * v.h * 4);
	if (!c) return;
	cache = c;
	key_.serial = serial; key_.vw = v.w; key_.vh = v.h; key_.rot = rot; key_.k = k; key_.cx = cx; key_.cy = cy; key_.bg = back_;
	float ex, ey, ux, uy, x0, y0; // pas d'un pixel a droite et en bas
	to_image(k, 0, 0, &x0, &y0);
	to_image(k, 1, 0, &ex, &ey); ex -= x0; ey -= y0;
	to_image(k, 0, 1, &ux, &uy); ux -= x0; uy -= y0;
	for (int j = 0; j < v.h; j++) {
		float x, y;
		to_image(k, 0.5f - v.w / 2.f, j + 0.5f - v.h / 2.f, &x, &y);
		uint32_t *o = cache + (size_t)j * v.w;
		for (int i = 0; i < v.w; i++, x += ex, y += ey) {
			if (x < 0 || y < 0 || x >= iw || y >= ih) { o[i] = back_; continue; }
			uint32_t p;
			if (k < 0.67f) { // forte reduction : quatre echantillons
				uint32_t s[4] = {sample(x - (ex + ux) / 4, y - (ey + uy) / 4), sample(x + (ex - ux) / 4, y + (ey - uy) / 4), sample(x - (ex - ux) / 4, y - (ey - uy) / 4), sample(x + (ex + ux) / 4, y + (ey + uy) / 4)};
				p = 0;
				for (int b = 0; b < 32; b += 8) p |= (((s[0] >> b & 255) + (s[1] >> b & 255) + (s[2] >> b & 255) + (s[3] >> b & 255)) / 4) << b;
			} else p = sample(x, y);
			o[i] = p >> 24 == 255 ? p : over(p, ((i >> 3 ^ j >> 3) & 1) ? T.surface : T.hover | 0xff000000u);
		}
	}
}
static void round_button(int cx, int cy, enum Icon i, int id) { // pose sur l'image
	Rect r = rect(cx - 20, cy - 20, 40, 40);
	bool h = ui_zone(r, id, 0);
	fill_round(r, 20, C_ALL, h ? 0xe0404040 : 0x90202020);
	icon(i, cx, cy, 20, 0xffffffff);
}
static void draw_strip(Rect r) {
	fill(rect(r.x, r.y, r.w, 1), T.line);
	int fit = imax(1, (r.w - 16) / (CELL + 6)), from = iclamp(at - fit / 2, 0, imax(0, nlist - fit));
	int x = r.x + (r.w - imin(fit, nlist) * (CELL + 6) + 6) / 2;
	for (int i = from; i < nlist && i < from + fit; i++, x += CELL + 6) {
		Rect c = rect(x, r.y + 8, CELL, CELL);
		bool h = ui_zone(c, Z_STRIP, i);
		fill_round(c, 6, C_ALL, h ? T.hover : T.raised);
		char p[PATH_MAX], dir[PATH_MAX];
		path_dir(dir, path);
		struct stat st;
		int tw, th;
		const uint32_t *t = path_join(p, dir, list[i]) && !stat(p, &st) ? thumb_get(p, st.st_mtime, st.st_size, &tw, &th) : NULL;
		if (t) { // recadree au centre
			Rect old = gfx_clip(inset(c, 2));
			blit(t, tw, th, c.x + (CELL - tw) / 2, c.y + (CELL - th) / 2, true);
			gfx_unclip(old);
		} else icon(I_IMAGE, c.x + CELL / 2, c.y + CELL / 2, 20, T.dim);
		if (i == at) { stroke_round(inset(c, -2), 8, T.accent); stroke_round(inset(c, -1), 7, T.accent); }
	}
	thumb_flush();
}
static void draw(Win *w, Rect r) {
	full_ = w->full;
	Rect v = view(r);
	back_ = full_ ? 0xff000000 : T.panel;
	if (full_) fill(r, back_); else fill_round(r, w->max ? 0 : 9, C_BL | C_BR, T.panel);
	bool ok = img && !loading;
	if (ok) {
		render(v);
		if (cache && key_.vw == v.w && key_.vh == v.h) blit(cache, v.w, v.h, v.x, v.y, false);
	} else {
		icon(I_IMAGE, v.x + v.w / 2, v.y + v.h / 2 - 40, 44, T.dim);
		text(rect(v.x, v.y + v.h / 2 - 8, v.w, 24), CENTER, F_REG, 14, failed ? T.danger : T.dim, failed ? "Image illisible ou trop grande" : loading ? "Ouverture…" : "Ouvrez une image PNG ou JPEG");
		if (!loading) { const char *l = "Parcourir les fichiers"; ui_button(v.x + (v.w - ui_button_w(l)) / 2, v.y + v.h / 2 + 28, l, B_NORMAL, true, Z_FILES, 0); }
	}
	if (nlist > 1) {
		round_button(v.x + 32, v.y + v.h / 2, I_LEFT, Z_PREV_I);
		round_button(v.x + v.w - 32, v.y + v.h / 2, I_RIGHT, Z_NEXT_I);
	}
	if (full_) { round_button(v.x + v.w - 32, v.y + 32, I_CLOSE, Z_FULL); return; }
	// barre du haut : nom a gauche, outils a droite
	int x = r.x + r.w - 8;
	static const struct { enum Icon i; int id; } tools[] = {{I_MAX, Z_FULL}, {I_LIST, Z_INFO}, {I_TRASH, Z_DEL}, {I_RESTART, Z_ROT}};
	for (int i = 0; i < 4; i++) { x -= 36; ui_icon_button(rect(x, r.y + 8, 34, 32), tools[i].i, path[0] && (ok || i == 2), tools[i].id, 0); }
	x -= 6; fill(rect(x + 2, r.y + 14, 1, 20), T.line); x -= 6;
	char pct[16]; // le bouton du milieu dit le zoom reel ; clic : 100 %
	snprintf(pct, sizeof pct, "%d %%", ok ? (int)lroundf(scale(view(wm_content(w))) * 100) : 100);
	const struct { const char *l; int id; } b[] = {{"+", Z_MORE}, {pct, Z_ONE}, {"-", Z_LESS}, {"Ajuster", Z_FIT}};
	for (int i = 0; i < 4; i++) { x -= ui_button_w(b[i].l); ui_button(x, r.y + 8, b[i].l, b[i].id == Z_FIT && zoom == 0 ? B_NORMAL : B_GHOST, ok, b[i].id, 0); x -= 2; }
	char t[NAME_MAX + 96] = "", sz[24];
	if (path[0]) {
		fmt_bytes(sz, sizeof sz, fsize);
		text(rect(r.x + 14, r.y + 4, x - r.x - 20, 22), LEFT, F_BOLD, 13, T.text, base(path));
		if (ok) snprintf(t, sizeof t, "%d × %d  ·  %s", rot & 1 ? oh : ow, rot & 1 ? ow : oh, sz);
		if (ok && nlist > 1) snprintf(t + strlen(t), sizeof t - strlen(t), "  ·  %d sur %d", at + 1, nlist);
		text(rect(r.x + 14, r.y + 24, x - r.x - 20, 20), LEFT, F_REG, 12, T.dim, t);
	}
	fill(rect(r.x, v.y - 1, r.w, 1), T.line);
	if (strip()) draw_strip(rect(r.x, v.y + v.h, r.w, STRIP));
}
static void zoom_by(Win *w, float f, int mx, int my) { // le point vise reste sous la souris
	if (!img) return;
	Rect v = view(wm_content(w));
	float old = scale(v), z = fminf(8, fmaxf(fminf(0.05f, fit_zoom(v)), old * f)), x, y, x2, y2;
	to_image(old * ow / iw, mx - (v.x + v.w / 2.f), my - (v.y + v.h / 2.f), &x, &y);
	zoom = z;
	to_image(z * ow / iw, mx - (v.x + v.w / 2.f), my - (v.y + v.h / 2.f), &x2, &y2);
	cx = fminf(iw, fmaxf(0, cx + x - x2)); cy = fminf(ih, fmaxf(0, cy + y - y2));
}
static void zoom_mid(Win *w, float f) { Rect v = view(wm_content(w)); zoom_by(w, f, v.x + v.w / 2, v.y + v.h / 2); }
static void full_screen(Win *w, bool on) {
	wm_ext_state(w, on ? X_FULL : X_UNFULL);
	full_ = w->full;
	zoom = 0; cx = iw / 2.f; cy = ih / 2.f;
	wm_damage_all();
}
static void bin(void) { // vers la Corbeille, puis l'image suivante
	char p[PATH_MAX], *one = p;
	snprintf(p, sizeof p, "%s", path);
	if (!path[0]) return;
	if (ops_guarded(p)) { toast(I_TRASH, "Image non supprimée", "BeretOS a besoin de ce fichier."); return; }
	ops_trash_dirs();
	if (!ops_start(OP_TRASH, &one, 1, NULL)) { toast(I_TRASH, "Image non supprimée", "Une opération est en cours."); return; }
	if (nlist > 1) {
		free(list[at]);
		memmove(list + at, list + at + 1, (nlist - at - 1) * sizeof *list);
		nlist--;
		if (at >= nlist) at = 0;
		char *s = path + (base(path) - path);
		snprintf(s, sizeof path - (s - path), "%s", list[at]);
		load();
	} else { drop(); forget(); path[0] = 0; failed = false; }
}
static void act_on(Win *w, int id) {
	if (id == Z_PREV_I) step(-1);
	if (id == Z_NEXT_I) step(1);
	if (id == Z_FIT) { zoom = 0; cx = iw / 2.f; cy = ih / 2.f; }
	if (id == Z_ONE) zoom = 1;
	if (id == Z_LESS) zoom_mid(w, 0.8f);
	if (id == Z_MORE) zoom_mid(w, 1.25f);
	if (id == Z_ROT) { rot = (rot + 1) & 3; if (!zoom) cx = iw / 2.f, cy = ih / 2.f; }
	if (id == Z_FILES) wm_launch(&app_fichiers);
	if (id == Z_DEL) bin();
	if (id == Z_FULL) full_screen(w, !w->full);
	if (id == Z_INFO && path[0]) { char *p = path; props_open(&p, 1); }
}
static void action(Win *w, int id, int arg) {
	if (id == Z_STRIP) { if (arg < nlist) step(arg - at); return; }
	act_on(w, id);
}
static bool key(Win *w, Key k) {
	uint32_t s = lower_sym(k.sym);
	if (s == XKB_KEY_Left || s == XKB_KEY_Page_Up) step(-1);
	else if (s == XKB_KEY_Right || s == XKB_KEY_Page_Down || s == XKB_KEY_space) step(1);
	else if (k.cp == '+' || k.cp == '=') zoom_mid(w, 1.25f);
	else if (k.cp == '-') zoom_mid(w, 0.8f);
	else if (k.cp == '0' || k.code == 11 || s == XKB_KEY_KP_0) act_on(w, Z_FIT); // 11 et 2 : touches 0 et 1 sans Maj en AZERTY
	else if (k.cp == '1' || k.code == 2) act_on(w, Z_ONE);
	else if (s == XKB_KEY_r) act_on(w, Z_ROT);
	else if (s == XKB_KEY_F11 || s == XKB_KEY_f) act_on(w, Z_FULL);
	else if (s == XKB_KEY_Delete) bin();
	else if ((k.mods & M_ALT) && (s == XKB_KEY_Return)) act_on(w, Z_INFO);
	else if (s == XKB_KEY_Home && nlist) step(-at);
	else if (s == XKB_KEY_End && nlist) step(nlist - 1 - at);
	else if (s == XKB_KEY_Escape) { if (w->full) full_screen(w, false); else { wm_close(w); return true; } }
	else if ((k.mods & M_CTRL) && s == XKB_KEY_c) clip_set(path, strlen(path));
	else return false;
	wm_damage(w->r);
	return true;
}
static void wheel(Win *w, int d) { zoom_by(w, powf(1.2f, d), mouse_x, mouse_y); }
static void mouse(Win *w, int x, int y, int what) { // tirer pour se deplacer, double-clic : ajuste ou 100 %
	static int lx, ly;
	static double last;
	if (!img || what == MS_RIGHT) return;
	if (what == MS_DOWN) {
		if (now() - last < 0.4) act_on(w, zoom ? Z_FIT : Z_ONE);
		last = now();
	} else if (what == MS_MOVE) {
		Rect v = view(wm_content(w));
		float k = scale(v) * ow / iw, a, b;
		zoom = scale(v);
		to_image(k, lx - x, ly - y, &a, &b);
		cx = fminf(iw, fmaxf(0, a)); cy = fminf(ih, fmaxf(0, b));
	}
	lx = x; ly = y;
	wm_damage(w->r);
}
static void closed(Win *w) {
	if (w->full) full_screen(w, false);
	if (!wm_win(&app_fichiers)->open) thumb_free();
	drop(); forget();
	free(cache); cache = NULL; key_.serial = -1; path[0] = 0; failed = false;
}
const App app_visionneuse = {.img = "visionneuse", .name = "Photos", .words = "images photos png jpeg captures visionneuse", .icon = I_IMAGE, .tile = 0xff2d7f8f,
	.w = 900, .h = 600, .min_w = 480, .min_h = 320, .draw = draw, .action = action, .key = key, .wheel = wheel, .mouse = mouse, .close = closed};
