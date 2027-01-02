// Les boucles SIMD contre leurs versions C, octet par octet : tailles 0 a 200, alignements 0 a 63, au hasard.
// essai-boucles [graine] : les deux voies (AVX2 si le processeur l'a, puis la voie du profil general).
#include "gfx_boucles.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define N 4096
static uint8_t zone[3][N + 128], mem[4][N + 64]; // destinations SIMD et C, sources
static uint32_t graine;
static uint32_t alea(void) { graine ^= graine << 13; graine ^= graine >> 17; graine ^= graine << 5; return graine; }
static void remplir(uint8_t *p, int n) { // beaucoup de 0 et de 255 : les cas particuliers
	for (int i = 0; i < n; i++) { uint32_t r = alea(); p[i] = r & 0x300 ? r : r & 0x400 ? 255 : 0; }
}
static void points(uint32_t *p, int n) { // premultiplies ou non, transparents, opaques
	for (int i = 0; i < n; i++) {
		uint32_t r = alea(), v = alea(), a = r % 5 == 0 ? 0 : r % 5 == 1 ? 255 : r >> 8 & 255;
		if (r & 0x10000) v = ((v & 255) * a / 255) | ((v >> 8 & 255) * a / 255) << 8 | ((v >> 16 & 255) * a / 255) << 16;
		p[i] = r % 7 == 0 ? 0 : (v & 0xffffff) | a << 24;
	}
}
static int rates;
static void compare(const char *nom, const void *a, const void *b, size_t n) {
	if (memcmp(a, b, n)) { if (rates++ < 20) printf("RATE %s\n", nom); }
}
static void tour(void) {
	int n = alea() % 201, al = alea() % 64 & ~3, al2 = alea() % 64 & ~3, al3 = alea() % 64;
	uint32_t *d = (uint32_t *)(zone[0] + al), *r = (uint32_t *)(zone[1] + al), *s = (uint32_t *)(mem[0] + al2);
	uint32_t c = alea() & 0xffffff, a = alea() % 4 == 0 ? 256 : alea() % 257;
	remplir(zone[0], sizeof zone[0]); points(s, n);
	memcpy(zone[1], zone[0], sizeof zone[0]);
#define VOIR(nom) compare(nom, zone[0], zone[1], sizeof zone[0])
	b_voile(d, n, c, a); b_voile_c(r, n, c, a); VOIR("voile");
	b_fondu(d, s, n, a); b_fondu_c(r, s, n, a); VOIR("fondu");
	b_pose(d, s, n); b_pose_c(r, s, n); VOIR("pose");
	uint8_t *m = mem[1] + al3;
	remplir(m, n);
	b_encre(d, m, n, c, a); b_encre_c(r, m, n, c, a); VOIR("encre");
	uint16_t w[200];
	for (int i = 0; i < n; i++) w[i] = alea() % 4 == 0 ? 0 : alea() % 257;
	b_ombre(d, w, n); b_ombre_c(r, w, n); VOIR("ombre");
	// recopie : un etat presque identique a la source, quelques points changes ; la zone annoncee les couvre tous
	memcpy(d, s, (size_t)n * 4);
	int premier = n, dernier = -1;
	for (int k = alea() % 4; k > 0 && n; k--) { int i = alea() % n; d[i] = s[i] ^ 1u << alea() % 32; }
	for (int i = 0; i < n; i++) if (d[i] != s[i]) { premier = premier < i ? premier : i; dernier = i; }
	memcpy(zone[1], zone[0], sizeof zone[0]);
	int a1, b1, a2, b2;
	b_recopie(d, s, n, &a1, &b1); b_recopie_c(r, s, n, &a2, &b2); VOIR("recopie"); compare("recopie : copie", d, s, (size_t)n * 4);
	if (a1 != a2 || b1 != b2 || (dernier < 0 ? b1 != 0 : a1 > premier || b1 <= dernier || b1 > n || premier - a1 > 15 || b1 - dernier > 16)) { if (rates++ < 20) printf("RATE recopie : zone %d %d, attendu %d %d\n", a1, b1, premier, dernier); }
	// empreinte : un seul bit change doit se voir
	int ne = n < 64 ? n : 64;
	if (ne) { uint64_t e = b_empreinte(d, ne); if (e != b_empreinte(s, ne)) rates++, puts("RATE empreinte instable"); d[alea() % ne] ^= 1u << alea() % 32; if (e == b_empreinte(d, ne)) rates++, puts("RATE empreinte aveugle"); memcpy(zone[1], zone[0], sizeof zone[0]); }
	uint32_t g = alea() & 0xffffff, dr = alea() & 0xffffff;
	b_verre(d, g, dr); b_verre_c(r, g, dr); VOIR("verre");
	// fond : sommes puis grain, avec les memes bornes que gfx_wall ; la source s'arrete juste ou il faut
	int x = alea() % 100, end = x + n, i1 = (end + 1) / 2, octets = i1 * 3 + 3;
	uint8_t *la = malloc(octets), *lb = malloc(octets); // taille exacte : ASan voit tout debordement
	remplir(la, octets); remplir(lb, octets);
	static uint16_t s1[(400 + 4) * 4], s2[(400 + 4) * 4];
	memset(s1, 7, sizeof s1); memset(s2, 7, sizeof s2);
	b_fond_somme(s1, la, lb, x / 2, i1); b_fond_somme_c(s2, la, lb, x / 2, i1); compare("fond_somme", s1, s2, sizeof s1);
	uint32_t hy = alea();
	b_fond(d, s2, x, end, hy); b_fond_c(r, s2, x, end, hy);
	// d et r commencent en x : le fond ecrit o[x..end[
	compare("fond", d + x, r + x, (size_t)n * 4);
	free(la); free(lb);
}
const char *__asan_default_options(void) { return "detect_leaks=0"; } // sans /proc a la compilation, la variable n'est pas lue
int main(int argc, char **argv) {
	graine = argc > 1 ? strtoul(argv[1], NULL, 10) | 1 : 1;
	for (int voie = 0; voie < 2; voie++) {
		for (int i = 0; i < 20000; i++) tour();
		printf("%s voie %s : 20000 tours\n", rates ? "RATE" : "OK  ", voie ? "sans AVX2" : "du processeur");
		b_sans_avx2();
	}
	return rates > 0;
}
