// decode <session.flux> <attendu.ppm> : rejoue le flux d'ecran et compare l'image finale, pixel par pixel.
#include "../flux.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
int main(int c, char **v) {
	if (c < 3) return 2;
	FILE *f = fopen(v[1], "rb"), *g = fopen(v[2], "rb");
	uint8_t h[5], *b = malloc(64 << 20);
	Flux x = {.tj = tjInitDecompress()};
	int n[128] = {0}; long o[128] = {0}; double cpu[128] = {0};
	if (!f || !g || !b) return 2;
	while (fread(h, 1, 5, f) == 5) {
		uint32_t l = h[1] | h[2] << 8 | h[3] << 16 | (uint32_t)h[4] << 24;
		if (l > 64u << 20 || fread(b, 1, l, f) != l) break;
		int t = h[0] & 127;
		n[t]++; o[t] += l;
		clock_t a = clock();
		bool ok = true;
		if (t == 'S') { x.w = fl16(b); x.h = fl16(b + 2); free(x.px); x.px = calloc((size_t)x.w * x.h, 4); }
		else if (t == 'R') ok = flux_rect(&x, b, l); else if (t == 'J') ok = flux_jpeg(&x, b, l); else if (t == 'M') ok = flux_move(&x, b, l);
		cpu[t] += (double)(clock() - a) / CLOCKS_PER_SEC;
		if (!ok) { printf("RATE message %c refuse\n", t); return 1; }
	}
	for (int t = 0; t < 128; t++) if (n[t]) printf("  %c : %d messages, %ld Ko, %.1f ms de decodage\n", t, n[t], o[t] / 1000, cpu[t] * 1000);
	int w, hh, bad = 0;
	if (fscanf(g, "P6 %d %d 255", &w, &hh) != 2 || w != x.w || hh != x.h) { printf("RATE taille\n"); return 1; }
	fgetc(g);
	for (int i = 0; i < w * hh; i++) { uint8_t p[3]; if (fread(p, 1, 3, g) != 3) break; bad += (x.px[i] & 0xffffff) != (uint32_t)(p[0] << 16 | p[1] << 8 | p[2]); }
	printf("%s image recue : %d pixels differents\n", bad ? "RATE" : "OK  ", bad);
	return bad != 0;
}
