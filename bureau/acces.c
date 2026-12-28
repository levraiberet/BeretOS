// Images PNG et choix d'un fichier, communs aux accessoires.
#include "acces.h"
#include <dirent.h>
#include <fcntl.h>
#include <png.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <turbojpeg.h>
#include <xkbcommon/xkbcommon-keysyms.h>
#include <zlib.h>

static void put32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static size_t chunk(uint8_t *o, const char *type, const uint8_t *d, uint32_t n) {
	put32(o, n); memcpy(o + 4, type, 4);
	if (n) memmove(o + 8, d, n);
	put32(o + 8 + n, crc32(0, o + 4, n + 4));
	return n + 12;
}
unsigned char *img_png(const uint32_t *px, int w, int h, int level, size_t *n) {
	size_t row = (size_t)w * 3 + 1;
	uint8_t *raw = malloc(row * h), head[13] = {0};
	uLongf zn = compressBound(row * h);
	uint8_t *z = malloc(zn), *out = NULL;
	if (!raw || !z) goto end;
	for (int y = 0; y < h; y++) { // filtre 2 : difference avec la ligne du dessus
		uint8_t *o = raw + y * row;
		*o++ = 2;
		for (int x = 0; x < w; x++) {
			uint32_t c = px[y * w + x], u = y ? px[(y - 1) * w + x] : 0;
			*o++ = (c >> 16) - (u >> 16); *o++ = (c >> 8) - (u >> 8); *o++ = c - u;
		}
	}
	if (compress2(z, &zn, raw, row * h, level) != Z_OK || !(out = malloc(zn + 64))) goto end;
	put32(head, w); put32(head + 4, h); head[8] = 8; head[9] = 2;
	memcpy(out, "\x89PNG\r\n\x1a\n", 8);
	size_t k = 8;
	k += chunk(out + k, "IHDR", head, 13);
	k += chunk(out + k, "IDAT", z, zn);
	k += chunk(out + k, "IEND", NULL, 0);
	*n = k;
end:
	free(raw); free(z);
	return out;
}
bool write_atomic(const char *path, const void *data, size_t n) {
	char tmp[PATH_MAX], real[PATH_MAX];
	struct stat s;
	if (!realpath(path, real)) snprintf(real, sizeof real, "%s", path); // un lien garde sa cible
	bool old = !stat(real, &s);
	if ((old && !S_ISREG(s.st_mode)) || snprintf(tmp, sizeof tmp, "%s.XXXXXX", real) >= (int)sizeof tmp) return false;
	int fd = mkstemp(tmp);
	if (fd < 0) return false;
	bool ok = true;
	for (size_t o = 0; ok && o < n;) { ssize_t k = write(fd, (const char *)data + o, n - o); if (k <= 0) ok = false; else o += k; }
	ok = ok && !fchmod(fd, old ? s.st_mode & 07777 : 0644) && (!old || !fchown(fd, s.st_uid, s.st_gid)) && !fsync(fd);
	ok = !close(fd) && ok;
	ok = ok && !rename(tmp, real);
	if (!ok) unlink(tmp);
	return ok;
}
bool img_save(const char *path, const uint32_t *px, int w, int h, int level) {
	size_t n;
	unsigned char *d = img_png(px, w, h, level, &n);
	bool ok = d && write_atomic(path, d, n);
	free(d);
	return ok;
}
// Le decodage d'un fichier inconnu se fait dans un processus copie : s'il tombe, le bureau reste.
uint32_t *img_load(const char *path, int *w, int *h) {
	uint32_t *map = NULL, *out = NULL;
	size_t size = 0;
	int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	struct stat s;
	uint8_t *data = NULL;
	if (fd < 0 || fstat(fd, &s) || !S_ISREG(s.st_mode) || s.st_size < 12 || s.st_size > 64 << 20 || !(data = malloc(s.st_size))) goto end;
	for (size_t o = 0; o < (size_t)s.st_size;) { ssize_t k = read(fd, data + o, s.st_size - o); if (k <= 0) goto end; o += k; }
	bool png = !memcmp(data, "\x89PNG", 4);
	int sw = 0, sh = 0, sub, cs;
	if (png) {
		if (s.st_size < 24) goto end;
		sw = data[16] << 24 | data[17] << 16 | data[18] << 8 | data[19]; sh = data[20] << 24 | data[21] << 16 | data[22] << 8 | data[23];
	} else {
		tjhandle t = tjInitDecompress();
		if (t && tjDecompressHeader3(t, data, s.st_size, &sw, &sh, &sub, &cs)) sw = 0;
		if (t) tjDestroy(t);
	}
	if (sw < 1 || sh < 1 || sw > 8192 || sh > 8192 || (size_t)sw * sh > 12u << 20) goto end; // 48 Mo de pixels au plus
	size = (size_t)sw * sh * 4;
	map = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	if (map == MAP_FAILED) { map = NULL; goto end; }
	pid_t k = fork();
	if (k < 0) goto end;
	if (!k) {
		if (png) {
			png_image p = {.version = PNG_IMAGE_VERSION};
			if (!png_image_begin_read_from_memory(&p, data, s.st_size) || (int)p.width != sw || (int)p.height != sh) _exit(1);
			p.format = PNG_FORMAT_BGRA;
			memset(map, 0xff, size);
			if (!png_image_finish_read(&p, NULL, map, 0, NULL)) _exit(1);
			for (size_t i = 0; i < size / 4; i++) { // la transparence devient du blanc
				uint32_t c = map[i], a = c >> 24;
				if (a != 255) {
					uint32_t r = ((c >> 16 & 255) * a + 255 * (255 - a)) / 255, g = ((c >> 8 & 255) * a + 255 * (255 - a)) / 255, b = ((c & 255) * a + 255 * (255 - a)) / 255;
					map[i] = 0xff000000u | r << 16 | g << 8 | b;
				}
			}
		} else {
			tjhandle t = tjInitDecompress();
			if (!t || (tjDecompress2(t, data, s.st_size, (unsigned char *)map, sw, sw * 4, sh, TJPF_BGRA, 0) && tjGetErrorCode(t) == TJERR_FATAL)) _exit(1);
		}
		_exit(0);
	}
	int status = 1;
	if (waitpid(k, &status, 0) != k || status) goto end;
	if ((out = malloc(size))) { memcpy(out, map, size); *w = sw; *h = sh; }
end:
	if (map) munmap(map, size);
	free(data);
	if (fd >= 0) close(fd);
	return out;
}
const char *doc_dir(const char *sous) {
	static char d[96];
	struct stat s;
	snprintf(d, sizeof d, "/data/%s", sous);
	if (!stat(d, &s) && S_ISDIR(s.st_mode)) return d;
	if (!access("/data", W_OK)) { if (!mkdir(d, 0755)) return d; return "/data"; }
	return "/tmp";
}

// --- choisir un fichier -----------------------------------------------------------------
enum { P_OK = 0, P_CANCEL, P_UP, P_FIELD, P_BACK, P_ROW = 16 };
#define ROW 28
static int by_name(const void *a, const void *b) {
	const char *x = *(char *const *)a, *y = *(char *const *)b;
	return x[0] != y[0] ? x[0] - y[0] : strcasecmp(x + 1, y + 1);
}
static bool wanted(const Pick *p, const char *n) {
	if (!p->exts) return true;
	const char *d = strrchr(n, '.');
	if (!d) return false;
	for (const char *e = p->exts; *e;) {
		size_t k = strcspn(e, " ");
		if (strlen(d) == k && !strncasecmp(d, e, k)) return true;
		e += k + (e[k] == ' ');
	}
	return false;
}
static void forget(Pick *p) { while (p->n) free(p->list[--p->n]); }
static void scan(Pick *p) {
	forget(p);
	p->sel = -1; p->scroll = 0; p->asked = false;
	DIR *d = opendir(p->dir);
	if (!d) return;
	for (struct dirent *e; p->n < PICK_MAX && (e = readdir(d));) {
		if (e->d_name[0] == '.') continue;
		bool dir = e->d_type == DT_DIR;
		if (e->d_type == DT_LNK || e->d_type == DT_UNKNOWN) {
			struct stat s;
			dir = !fstatat(dirfd(d), e->d_name, &s, 0) && S_ISDIR(s.st_mode);
		}
		if (!dir && !wanted(p, e->d_name)) continue;
		if (asprintf(&p->list[p->n], "%c%s", dir ? 'd' : 'f', e->d_name) < 0) break;
		p->n++;
	}
	closedir(d);
	qsort(p->list, p->n, sizeof *p->list, by_name);
}
void pick_open(Pick *p, bool save, const char *start, const char *exts) {
	forget(p);
	*p = (Pick){.on = true, .save = save, .exts = exts};
	struct stat s;
	if (start && start[0] == '/' && !stat(start, &s) && S_ISDIR(s.st_mode)) snprintf(p->dir, sizeof p->dir, "%s", start);
	else if (start && start[0] == '/') {
		snprintf(p->dir, sizeof p->dir, "%s", start);
		char *b = strrchr(p->dir, '/');
		if (save) { snprintf(p->name, sizeof p->name, "%s", b + 1); snprintf(p->same, sizeof p->same, "%s", start); }
		b[b == p->dir] = 0;
	} else {
		snprintf(p->dir, sizeof p->dir, "%s", doc_dir("Documents"));
		if (start && save) snprintf(p->name, sizeof p->name, "%s", start);
	}
	scan(p);
}
void pick_close(Pick *p) { forget(p); p->on = false; }
static void up(Pick *p) {
	char *b = strrchr(p->dir, '/');
	if (b) b[b == p->dir] = 0;
	scan(p);
}
static int accept(Pick *p) {
	if (!p->name[0]) {
		if (p->sel >= 0 && p->list[p->sel][0] == 'd') goto enter;
		return 0;
	}
	if (p->name[0] == '/') snprintf(p->path, sizeof p->path, "%s", p->name);
	else snprintf(p->path, sizeof p->path, "%s/%s", strcmp(p->dir, "/") ? p->dir : "", p->name);
	struct stat s;
	bool there = !stat(p->path, &s);
	if (there && S_ISDIR(s.st_mode)) { snprintf(p->dir, sizeof p->dir, "%s", p->path); p->name[0] = 0; scan(p); return 0; }
	if (!p->save) { if (!there) return 0; pick_close(p); return 1; }
	if (p->exts && !strchr(strrchr(p->path, '/'), '.')) { // l'extension du type est ajoutee
		size_t n = strlen(p->path);
		snprintf(p->path + n, sizeof p->path - n, "%.*s", (int)strcspn(p->exts, " "), p->exts);
		there = !stat(p->path, &s);
	}
	if (there && strcmp(p->path, p->same) && !p->asked) { p->asked = true; return 0; }
	pick_close(p);
	return 1;
enter:;
	char t[PATH_MAX];
	snprintf(t, sizeof t, "%s/%s", strcmp(p->dir, "/") ? p->dir : "", p->list[p->sel] + 1);
	snprintf(p->dir, sizeof p->dir, "%s", t);
	scan(p);
	return 0;
}
void pick_draw(Pick *p, Rect b, int zone) {
	if (!p->on) return;
	ui_zone(b, zone, P_BACK);
	fill(b, (T.wall & 0xffffff) | 0x99000000);
	int w = imin(520, b.w - 16), h = imin(460, b.h - 16);
	Rect r = rect(b.x + (b.w - w) / 2, b.y + (b.h - h) / 2, w, h);
	shadow(r, 8, 20, T.shadow);
	fill_round(r, 8, C_ALL, T.surface);
	stroke_round(r, 8, T.line);
	text(rect(r.x + 16, r.y + 8, r.w - 32, 28), LEFT, F_BOLD, 16, T.text, p->save ? "Enregistrer sous" : "Ouvrir");
	ui_icon_button(rect(r.x + 12, r.y + 42, 30, 30), I_UP, strcmp(p->dir, "/"), zone, P_UP);
	text(rect(r.x + 50, r.y + 42, r.w - 66, 30), LEFT, F_REG, 13, T.dim, p->dir);
	Rect v = rect(r.x + 12, r.y + 78, r.w - 24, r.h - 78 - 100);
	fill_round(v, 6, C_ALL, T.panel);
	p->rows = imax(1, (v.h - 8) / ROW);
	p->scroll = iclamp(p->scroll, 0, imax(0, p->n - p->rows));
	for (int i = 0; i < p->rows && i + p->scroll < p->n; i++) {
		int k = i + p->scroll;
		Rect l = rect(v.x + 4, v.y + 4 + i * ROW, v.w - 16, ROW);
		bool hv = ui_zone(l, zone, P_ROW + k);
		if (k == p->sel) fill_round(l, 4, C_ALL, T.soft); else if (hv) fill_round(l, 4, C_ALL, T.hover);
		if (!picture(p->list[k][0] == 'd' ? "f-dossier" : fichiers_pic(p->list[k] + 1, false), l.x + 16, l.y + ROW / 2, 20))
			icon(p->list[k][0] == 'd' ? I_FOLDER : I_FILE, l.x + 16, l.y + ROW / 2, 16, T.text);
		text(rect(l.x + 34, l.y, l.w - 40, ROW), LEFT, F_REG, 14, T.text, p->list[k] + 1);
	}
	if (!p->n) text(v, CENTER, F_REG, 14, T.dim, "Ce dossier est vide.");
	if (p->n > p->rows) {
		int th = imax(24, (v.h - 8) * p->rows / p->n);
		fill_round(rect(v.x + v.w - 8, v.y + 4 + (v.h - 8 - th) * p->scroll / (p->n - p->rows), 4, th), 2, C_ALL, T.dim);
	}
	ui_field(rect(r.x + 12, v.y + v.h + 10, r.w - 24, BTN_H), "Nom du fichier", p->name, true, zone, P_FIELD);
	int by = r.y + r.h - BTN_H - 12, x = r.x + r.w - 12;
	const char *ok = p->save ? p->asked ? "Remplacer" : "Enregistrer" : "Ouvrir";
	x -= ui_button_w("Annuler");
	ui_button(x, by, "Annuler", B_NORMAL, true, zone, P_CANCEL);
	x -= ui_button_w(ok) + 8;
	ui_button(x, by, ok, p->asked ? B_DANGER : B_PRIMARY, p->name[0] || p->sel >= 0, zone, P_OK);
	if (p->asked) text(rect(r.x + 12, by, x - r.x - 20, BTN_H), LEFT, F_REG, 13, T.danger, "Ce fichier existe déjà.");
}
int pick_action(Pick *p, int arg) {
	static double last;
	static int last_k;
	if (!p->on) return 0;
	if (arg == P_CANCEL) { pick_close(p); return -1; }
	if (arg == P_UP) up(p);
	else if (arg == P_OK) return accept(p);
	else if (arg >= P_ROW && arg - P_ROW < p->n) {
		int k = arg - P_ROW;
		bool twice = k == last_k && k == p->sel && now() - last < 0.5;
		last = now(); last_k = k; p->sel = k; p->asked = false;
		if (p->list[k][0] == 'f') { snprintf(p->name, sizeof p->name, "%s", p->list[k] + 1); if (twice) return accept(p); }
		else { if (!p->save) p->name[0] = 0; if (twice) { if (!p->save) return accept(p); char t[PATH_MAX]; snprintf(t, sizeof t, "%s/%s", strcmp(p->dir, "/") ? p->dir : "", p->list[k] + 1); snprintf(p->dir, sizeof p->dir, "%s", t); scan(p); } }
	}
	return 0;
}
int pick_key(Pick *p, Key k) {
	if (k.sym == XKB_KEY_Escape) return pick_action(p, P_CANCEL);
	if (k.sym == XKB_KEY_Return || k.sym == XKB_KEY_KP_Enter) return accept(p);
	if (k.sym == XKB_KEY_Up || k.sym == XKB_KEY_Down) {
		if (!p->n) return 0;
		p->sel = iclamp(p->sel + (k.sym == XKB_KEY_Up ? -1 : 1), 0, p->n - 1);
		if (p->list[p->sel][0] == 'f') snprintf(p->name, sizeof p->name, "%s", p->list[p->sel] + 1); else p->name[0] = 0;
		p->scroll = iclamp(p->scroll, p->sel - p->rows + 1, p->sel);
		p->asked = false;
	} else if (k.sym == XKB_KEY_BackSpace && !p->name[0]) up(p);
	else if (field_key(p->name, sizeof p->name, k)) { p->asked = false; p->sel = -1; }
	return 0;
}
void pick_wheel(Pick *p, int d) { p->scroll = iclamp(p->scroll - d * 3, 0, imax(0, p->n - p->rows)); }

void img_show(const uint32_t *s, int w, int h, Rect dst, Rect view) {
	static uint32_t line_[4096];
	Rect v = intersect(dst, intersect(view, rect(0, 0, 4096, 1 << 15)));
	if (empty(v) || dst.w <= 0 || dst.h <= 0) return;
	bool smooth = dst.w < w; // reduite : moyenne de quatre points, les traits fins restent visibles
	for (int y = v.y; y < v.y + v.h; y++) {
		int64_t fy = y - dst.y;
		int sy = fy * h / dst.h, sy2 = smooth ? (2 * fy + 1) * h / (2 * dst.h) : sy;
		for (int i = 0; i < v.w && i < 4096; i++) {
			int64_t fx = v.x - dst.x + i;
			int sx = fx * w / dst.w;
			if (!smooth) { line_[i] = s[(size_t)sy * w + sx]; continue; }
			int sx2 = (2 * fx + 1) * w / (2 * dst.w);
			uint32_t a = s[(size_t)sy * w + sx], b = s[(size_t)sy * w + sx2], c = s[(size_t)sy2 * w + sx], d = s[(size_t)sy2 * w + sx2];
			line_[i] = (((a >> 2) & 0x3f3f3f) + ((b >> 2) & 0x3f3f3f) + ((c >> 2) & 0x3f3f3f) + ((d >> 2) & 0x3f3f3f));
		}
		blit(line_, imin(v.w, 4096), 1, v.x, y, false);
	}
}
