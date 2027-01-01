// essai <dossier> [graine] : se sert du bureau comme le ferait un jeu, verifie l'image et mesure.
#define _GNU_SOURCE
#include "beretos.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>
static int W = 1280, H = 720, mal, commandes;
static const char *dos;
static double reel(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void ok(const char *n, int v) { printf("%s %s\n", v ? "OK  " : "RATE", n); mal += !v; }
static void photo(const char *n) {
	char p[300]; snprintf(p, sizeof p, "%s/%s.ppm", dos, n);
	FILE *f = fopen(p, "w"); const uint32_t *x = beretos_pixels();
	fprintf(f, "P6\n%d %d\n255\n", W, H);
	for (int i = 0; i < W * H; i++) { unsigned char c[3] = {x[i] >> 16, x[i] >> 8, x[i]}; fwrite(c, 3, 1, f); }
	fclose(f);
}
static int tours(double s) { int n = 0; for (double t = 0; t < s; t += 1 / 60.) n += beretos_tick(1 / 60.); return n; }
static void clic(int x, int y) { beretos_mouse(x, y); beretos_button(0, 1); beretos_tick(0.02); beretos_button(0, 0); tours(0.1); }
static uint64_t empreinte(void) { uint64_t h = 1469598103934665603u; const uint32_t *x = beretos_pixels(); for (int i = 0; i < W * H; i++) h = (h ^ x[i]) * 1099511628211u; return h; }
static void touche(int c) { beretos_key(c, 1); beretos_tick(0.02); beretos_key(c, 0); beretos_tick(0.02); }
static const char *repond(const char *c, void *u) { (void)u; commandes++; fprintf(stderr, "commande : %s\n", c); return NULL; }
static double memoire(void) { struct rusage r; getrusage(RUSAGE_SELF, &r); return r.ru_maxrss / 1024.; }
static void n_alpha(void) { const uint32_t *x = beretos_pixels(); int n = 0; for (int i = 0; i < W * H; i++) n += x[i] >> 24 != 255; ok("image opaque", n == 0); if (n) printf("     %d pixels\n", n); }
int main(int argc, char **argv) {
	dos = argc > 1 ? argv[1] : "/tmp";
	int graine = argc > 2 ? atoi(argv[2]) : 1;
	beretos_on_command(repond, NULL);
	ok("taille refusee", !beretos_open(10, 10));
	double a = reel();
	ok("ouverture", beretos_open(W, H));
	ok("premiere image", beretos_tick(0) == 1);
	printf("     ouverture et premiere image : %.1f ms\n", (reel() - a) * 1000);
	ok("deuxieme ouverture refusee", !beretos_open(W, H));
	tours(3); photo("bureau");
	n_alpha();
	printf("     memoire, bureau ouvert : %.1f Mo\n", memoire());
	uint64_t h = empreinte(); int n = 0;
	for (int i = 0; i < 600; i++) n += beretos_tick(0);
	ok("jeu en pause : aucune image", n == 0 && empreinte() == h);
	a = reel(); for (int i = 0; i < 100000; i++) beretos_tick(0);
	printf("     tour sans rien a faire : %.2f us\n", (reel() - a) * 10);
	beretos_launch("calculatrice"); tours(1); photo("calculatrice");
	ok("application ouverte", empreinte() != h); h = empreinte();
	beretos_layout(1); touche(8); touche(9); tours(0.5); ok("chiffres tapes", empreinte() != h); photo("calcul");
	beretos_launch("editeur"); tours(1); beretos_layout(0); h = empreinte();
	for (const char *s = "Bonjour depuis un jeu"; *s; s++) { beretos_text(*s); beretos_tick(0.02); }
	touche(26); touche(18); beretos_key(100, 1); touche(18); beretos_key(100, 0); tours(0.5); // ^ puis e, AltGr + e
	ok("texte tape", empreinte() != h); photo("editeur");
	touche(125); tours(1); photo("demarrer"); touche(1); tours(0.5);
	clic(W / 2, H / 2);
	a = reel(); n = 0; for (int i = 0; i < 600; i++) { beretos_mouse(200 + i, 200 + i / 2); n += beretos_tick(1 / 60.); }
	printf("     souris en mouvement : %.3f ms par tour, %d images sur 600\n", (reel() - a) * 1000 / 600, n);
	ok("nouvelle taille", beretos_resize(1920, 1080)); W = 1920; H = 1080; ok("image a la nouvelle taille", beretos_tick(0.02)); tours(1); photo("grand"); n_alpha();
	srand(graine); a = reel();
	for (int i = 0; i < 5000; i++) { int r = rand() % 10; if (r < 5) beretos_mouse(rand() % 2000 - 40, rand() % 1200 - 40); else if (r < 8) beretos_button(rand() % 3, rand() % 2); else if (r == 8) beretos_key(rand() % 256, rand() % 2); else beretos_wheel(rand() % 3 - 1); if (!(i % 3)) beretos_tick(0.01); }
	ok("5000 gestes au hasard", 1); printf("     en %.1f s ; memoire au plus %.1f Mo ; %d commandes\n", reel() - a, memoire(), commandes);
	beretos_close(); ok("fermeture : tour sans effet", beretos_tick(1) == 0);
	return mal > 0;
}
