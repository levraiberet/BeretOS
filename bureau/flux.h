// Lecture du flux d'ecran, commune a l'appli Windows et aux essais. Protocole : voir distant.c.
// Toutes les fonctions refusent (faux) un message incoherent au lieu d'ecrire hors de l'image.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <turbojpeg.h>

typedef struct { uint32_t *px; int w, h; tjhandle tj; int x0, y0, x1, y1; } Flux; // x0..y1 : zone touchee
static inline int fl16(const uint8_t *p) { return p[0] | p[1] << 8; }
static inline void fl_dirty(Flux *f, int x, int y, int w, int h) {
	if (f->x1 <= f->x0) { f->x0 = x; f->y0 = y; f->x1 = x + w; f->y1 = y + h; return; }
	if (x < f->x0) f->x0 = x;
	if (y < f->y0) f->y0 = y;
	if (x + w > f->x1) f->x1 = x + w;
	if (y + h > f->y1) f->y1 = y + h;
}
static bool flux_rect(Flux *f, const uint8_t *s, uint32_t n) { // zone exacte, par suites
	if (n < 8) return false;
	const uint8_t *e = s + n;
	int x0 = fl16(s), y0 = fl16(s + 2), w = fl16(s + 4), h = fl16(s + 6), x = 0, y = 0;
	if (!w || !h || x0 + w > f->w || y0 + h > f->h) return false;
	s += 8;
	uint32_t left = 0, *d = f->px + (size_t)y0 * f->w + x0;
	while (s < e) {
		int op = *s++, k;
		if (op < 128) k = op + 1;
		else {
			k = (op & 63) + 1;
			if (k == 64) { if (e - s < 2) return false; k += fl16(s); s += 2; }
		}
		if (op < 128 && e - s < k * 3) return false;
		for (; k; k--) {
			if (y == h || (op >= 192 && !y)) return false;
			if (op < 128) { left = s[0] | s[1] << 8 | (uint32_t)s[2] << 16; s += 3; }
			else if (op >= 192) left = d[x - f->w];
			d[x] = left;
			if (++x == w) { x = 0; y++; d += f->w; }
		}
	}
	fl_dirty(f, x0, y0, w, h);
	return y == h;
}
static bool flux_jpeg(Flux *f, const uint8_t *s, uint32_t n) { // photo ou video
	if (n < 9) return false;
	int x = fl16(s), y = fl16(s + 2), w = fl16(s + 4), h = fl16(s + 6), jw, jh, sub, cs;
	if (!w || !h || x + w > f->w || y + h > f->h) return false;
	if (tjDecompressHeader3(f->tj, s + 8, n - 8, &jw, &jh, &sub, &cs) || jw != w || jh != h) return false;
	if (tjDecompress2(f->tj, s + 8, n - 8, (uint8_t *)(f->px + (size_t)y * f->w + x), w, f->w * 4, h, TJPF_BGRX, TJFLAG_FASTUPSAMPLE)) return false;
	fl_dirty(f, x, y, w, h);
	return true;
}
static bool flux_move(Flux *f, const uint8_t *s, uint32_t n) { // defilement : la ligne y vient de la ligne y + dy
	if (n != 10) return false;
	int x = fl16(s), y = fl16(s + 2), w = fl16(s + 4), h = fl16(s + 6), dy = (int16_t)fl16(s + 8);
	if (!w || !h || x + w > f->w || y + h > f->h || y + dy < 0 || y + h + dy > f->h) return false;
	for (int i = 0; i < h; i++) {
		int l = dy > 0 ? y + i : y + h - 1 - i;
		memcpy(f->px + (size_t)l * f->w + x, f->px + (size_t)(l + dy) * f->w + x, (size_t)w * 4);
	}
	fl_dirty(f, x, y, w, h);
	return true;
}
