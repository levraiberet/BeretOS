// beretos-flamme : ou part la memoire (ou le disque), en flame graph. Rien a installer, rien qui tourne en dehors de la mesure.
//   beretos-flamme memoire [f.svg]           toute la memoire de la machine : noyau, fichiers en memoire, chaque programme
//   beretos-flamme disque <dossier> [f.svg]  la place prise sur le disque, dossier par dossier
//   beretos-flamme cpu [-p PID|-a] [-t s] [f.svg]  ou passe le processeur (noyau et programmes) ; sans f.svg : texte plie
//   beretos-flamme reveils [-t s] [f.svg]    qui reveille le processeur, combien de fois par seconde, depuis ou
//   beretos-flamme plier                     lit "a;b;c valeur" sur l'entree (format habituel des flame graphs), ecrit le SVG
// Sans fichier : un resume en texte. Largeur = taille. Le cache que le noyau rend tout de suite n'est pas compte.
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/perf_event.h>
#include <poll.h>
#include <signal.h>
#include <ftw.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <math.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <time.h>
#include <sys/klog.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct N { char *nom; double ko; struct N *fils, *suivant; } N;
static N racine = {.nom = "total"};
static void *mem(void *p) { if (!p) { fputs("out of memory\n", stderr); exit(1); } return p; }
static void ajoute(const char *chemin, double ko) { // "a;b;c" : chaque niveau compte la somme de ce qu'il contient
	if (ko <= 0) return;
	char *c = mem(strdup(chemin)), *s = NULL;
	N *n = &racine;
	n->ko += ko;
	for (char *p = strtok_r(c, ";", &s); p; p = strtok_r(NULL, ";", &s)) {
		N *f = n->fils;
		while (f && strcmp(f->nom, p)) f = f->suivant;
		if (!f) { f = mem(calloc(1, sizeof *f)); f->nom = mem(strdup(p)); f->suivant = n->fils; n->fils = f; }
		n = f;
		n->ko += ko;
	}
	free(c);
}
static void range(N *n) { // le plus gros d'abord
	N *t = NULL;
	while (n->fils) {
		N *f = n->fils, **p = &t;
		n->fils = f->suivant;
		range(f);
		while (*p && (*p)->ko >= f->ko) p = &(*p)->suivant;
		f->suivant = *p; *p = f;
	}
	n->fils = t;
}

// --- sorties --------------------------------------------------------------------------
enum { U_KO, U_ECH, U_PAR_S };
static int unite;
static const char *taille(double ko) {
	static char b[4][24];
	static int i;
	char *s = b[i++ & 3];
	if (unite) { snprintf(s, 24, unite == U_ECH ? "%.0f smp." : "%.1f /s", ko); return s; }
	if (ko >= 1 << 20) snprintf(s, 24, "%.2f GB", ko / (1 << 20));
	else if (ko >= 1024) snprintf(s, 24, "%.1f MB", ko / 1024);
	else snprintf(s, 24, "%.0f KB", ko);
	return s;
}
static void arbre(const N *n, int niv) {
	if (niv > 4 || (niv && n->ko < racine.ko * 0.004)) return;
	printf("%*s%-*s %10s  %5.1f %%\n", niv * 2, "", 56 - niv * 2, n->nom, taille(n->ko), 100 * n->ko / racine.ko);
	for (const N *f = n->fils; f; f = f->suivant) arbre(f, niv + 1);
}
static int prof(const N *n) { int m = 0; for (const N *f = n->fils; f; f = f->suivant) { int p = prof(f); if (p > m) m = p; } return m + 1; }
static void xml(FILE *o, const char *s, int max) {
	for (int i = 0; *s && i < max; s++) {
		i += ((uint8_t)*s & 0xc0) != 0x80;
		if (*s == '<') fputs("&lt;", o); else if (*s == '>') fputs("&gt;", o); else if (*s == '&') fputs("&amp;", o); else if (*s == '"') fputs("&quot;", o);
		else if ((uint8_t)*s >= 32) fputc(*s, o);
	}
}
#define LARGE 1400.
#define HAUT 22
static void boite(FILE *o, const N *n, double x, int y) {
	double w = LARGE * n->ko / racine.ko;
	if (w < 0.4) return;
	unsigned h = 5381;
	for (const char *s = n->nom; *s; s++) h = h * 33 ^ (uint8_t)*s;
	fprintf(o, "<g><title>"); xml(o, n->nom, 300);
	fprintf(o, ": %s (%.1f %%)</title><rect x='%.1f' y='%d' width='%.1f' height='%d' fill='hsl(%u %u%% 62%%)'/>", taille(n->ko), 100 * n->ko / racine.ko, x, y, w > 1 ? w - 0.6 : w, HAUT - 1, 12 + h % 38, 62 + h / 64 % 25);
	if (w > 40) {
		fprintf(o, "<text x='%.1f' y='%d'>", x + 4, y + 15);
		xml(o, n->nom, (int)((w - 8) / 6.7));
		if ((w - 8) / 6.7 > strlen(n->nom) + 10) fprintf(o, " %s", taille(n->ko));
		fputs("</text>", o);
	}
	fputs("</g>\n", o);
	for (const N *f = n->fils; f; f = f->suivant) { boite(o, f, x, y + HAUT); x += LARGE * f->ko / racine.ko; }
}
// --- dessin dans le terminal : une ligne par niveau, la largeur d'un bloc est sa part du total ----------------------
static bool ecran(void) { // quelqu'un regarde ; jamais de couleurs dans un tube ou un fichier (NO_COLOR=1 les coupe aussi)
	const char *t = getenv("TERM"), *n = getenv("NO_COLOR");
	return isatty(1) && !(n && *n) && t && strcmp(t, "dumb");
}
static int colonnes(void) { struct winsize w; return ioctl(1, TIOCGWINSZ, &w) || w.ws_col < 40 ? 80 : w.ws_col > 200 ? 200 : w.ws_col; }
static int lettres(const char *s) { int n = 0; for (; *s; s++) n += ((uint8_t)*s & 0xc0) != 0x80; return n; }
static void mot(const char *s, int max) { // au plus max lettres, sans couper un caractere ni laisser passer de sequence
	for (int i = 0; *s && (i < max || ((uint8_t)*s & 0xc0) == 0x80); s++) { i += ((uint8_t)*s & 0xc0) != 0x80; putchar((uint8_t)*s < 32 || *s == 127 ? '?' : *s); }
}
// Une teinte par grande part ; ses morceaux la gardent, un peu plus clairs a chaque niveau.
static const uint8_t TEINTE[][3] = {{240, 138, 75}, {98, 160, 234}, {120, 190, 120}, {226, 184, 84}, {190, 140, 222}, {92, 188, 190}, {226, 122, 142}, {160, 168, 180}};
#define NTEINTE ((int)(sizeof TEINTE / sizeof *TEINTE))
#define RESTE (-2)
static void nuance(int t, int niv, int rang, int *c) {
	double blanc = fmin(0.5, (niv > 1 ? niv - 1 : 0) * 0.11) + (rang & 1) * 0.12;
	for (int i = 0; i < 3; i++) c[i] = t == RESTE ? 70 : t < 0 ? 205 : TEINTE[t % NTEINTE][i] + (255 - TEINTE[t % NTEINTE][i]) * blanc;
}
typedef struct { const N *n; int x0, x1, teinte, niv, rang; } Bloc;
static N restes[256]; // ce qui est trop etroit pour se voir seul
static void niveau(const N *n, int voulu, int niv, double debut, int larg, int teinte, int rang, Bloc *b, int *nb) {
	int x0 = lround(debut * larg / racine.ko), x1 = lround((debut + n->ko) * larg / racine.ko);
	if (x1 <= x0) return;
	if (niv == voulu) { b[(*nb)++] = (Bloc){n, x0, x1, teinte, niv, rang}; return; }
	int i = 0;
	for (const N *f = n->fils; f; f = f->suivant, i++) {
		if (f->ko * larg < racine.ko * 1.5) { // trie : les suivants sont plus petits encore
			N *r = &restes[*nb];
			double ko = 0;
			for (; f; f = f->suivant) ko += f->ko;
			*r = (N){.nom = "others", .ko = ko};
			x0 = lround(debut * larg / racine.ko); x1 = lround((debut + ko) * larg / racine.ko);
			if (niv + 1 == voulu && x1 > x0) b[(*nb)++] = (Bloc){r, x0, x1, RESTE, voulu, 0};
			return;
		}
		niveau(f, voulu, niv + 1, debut, larg, niv ? teinte : i, i, b, nb); debut += f->ko;
	}
}
static void flammes(int larg, int haut) {
	static Bloc b[256];
	for (int v = 0; v < haut; v++) {
		int nb = 0, x = 0;
		niveau(&racine, v, 0, 0, larg, -1, 0, b, &nb);
		if (!nb) break;
		putchar(' ');
		for (int i = 0; i < nb; i++) {
			int w = b[i].x1 - b[i].x0, c[3], l = lettres(b[i].n->nom);
			nuance(b[i].teinte, v, b[i].rang, c);
			printf("\033[0m%*s\033[48;2;%d;%d;%dm\033[38;2;%sm", b[i].x0 - x, "", c[0], c[1], c[2], b[i].teinte == RESTE ? "215;215;215" : "24;24;28");
			x = b[i].x1;
			if (w < (b[i].teinte == RESTE ? 8 : 5)) { printf("%*s", w, ""); continue; }
			const char *t = taille(b[i].n->ko);
			bool valeur = l + (int)strlen(t) + 3 <= w;
			int m = l <= w - 2 ? l : w - 2;
			putchar(' '); mot(b[i].n->nom, m);
			if (valeur) printf(" %s%*s", t, w - 2 - m - (int)strlen(t), ""); else printf("%*s", w - 1 - m, "");
		}
		puts("\033[0m");
	}
}
static int lignes_max;
static void table(const N *n, int niv, int teinte, int rang, const char *traits, int larg) {
	int noms = larg - 42 < 24 ? 24 : larg - 42 > 44 ? 44 : larg - 42, barre = larg - noms - 24 > 60 ? 60 : larg - noms - 24 < 10 ? 10 : larg - noms - 24, i = 0, vus = 0;
	for (const N *f = n->fils; f; f = f->suivant) vus += f->ko >= racine.ko * 0.01;
	if (niv) {
		int c[3], plein = lround(barre * n->ko / racine.ko * 8), pleines = plein < 8 ? 0 : (plein + 4) / 8, place = noms - 2 * (niv - 1), l = lettres(n->nom);
		nuance(teinte, niv, rang, c);
		printf(" \033[90m%s\033[0m%s", traits, niv == 1 ? "\033[1m" : "");
		mot(n->nom, place);
		printf("\033[0m%*s %9s \033[90m%5.1f %%\033[0m  \033[48;2;%d;%d;%dm%*s\033[0m\033[38;2;%d;%d;%dm", place > l ? place - l : 0, "", taille(n->ko), 100 * n->ko / racine.ko, c[0], c[1], c[2], pleines, "", c[0], c[1], c[2]);
		if (!pleines && plein) printf("%.3s", "▏▎▍▌▋▊▉" + 3 * (plein % 8 - 1));
		puts("\033[0m");
		lignes_max--;
	}
	if (niv >= 3) return;
	for (const N *f = n->fils; f && i < vus && lignes_max > 0; f = f->suivant, i++) {
		char t[64];
		snprintf(t, sizeof t, "%*s%s", niv > 1 ? 2 * (niv - 1) : 0, "", niv ? i == vus - 1 ? "└ " : "├ " : "");
		table(f, niv + 1, niv ? teinte : i, i, t, larg);
	}
}
static int dessin(void) {
	int larg = colonnes();
	putchar('\n');
	flammes(larg - 2, 12);
	printf("\n \033[90m%s: %s. Each block is as wide as its share; what is inside sits below it.\033[0m\n\n", racine.nom, taille(racine.ko));
	lignes_max = 28;
	table(&racine, 0, -1, 0, "", larg);
	printf("\n \033[90mFull picture: add \033[36m--output flame.svg\033[90m and open it in Firefox.\033[0m\n");
	return 0;
}
static int sortir(const char *f) {
	range(&racine);
	if (!f && ecran()) return dessin();
	if (!f) { arbre(&racine, 0); return 0; }
	FILE *o = strcmp(f, "-") ? fopen(f, "w") : stdout;
	if (!o) { perror(f); return 1; }
	fprintf(o, "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 %d %d' font-family='monospace' font-size='11'><rect width='100%%' height='100%%' fill='#fff'/>\n", (int)LARGE, prof(&racine) * HAUT + 4);
	boite(o, &racine, 0, 2);
	fputs("</svg>\n", o);
	return o == stdout ? 0 : fclose(o) ? 1 : 0;
}

// --- memoire ---------------------------------------------------------------------------
static char *lire(const char *c) { // un fichier de /proc en entier
	FILE *f = fopen(c, "r");
	size_t n = 0, max = 1 << 16;
	if (!f) return mem(strdup(""));
	char *b = mem(malloc(max));
	for (size_t r; (r = fread(b + n, 1, max - n - 1, f)) > 0;) if ((n += r) + 1 == max) b = mem(realloc(b, max *= 2));
	b[n] = 0;
	fclose(f);
	return b;
}
static double champ(const char *s, const char *nom) { // en debut de ligne
	size_t k = strlen(nom);
	for (const char *l = s; l && *l; l = strchr(l, '\n'), l = l ? l + 1 : NULL) if (!strncmp(l, nom, k)) return strtod(l + k, NULL);
	return 0;
}
static double fichiers; // somme des fichiers en memoire
static const char *base;
static int un_fichier(const char *c, const struct stat *s, int t, struct FTW *w) {
	(void)w;
	if (t != FTW_F || !s->st_blocks) return 0;
	char b[1200];
	size_t n = snprintf(b, sizeof b, "files in memory;%s", base);
	const char *p = c + (strcmp(base, "/") ? strlen(base) : 0);
	for (; *p && n + 2 < sizeof b; p++) b[n++] = *p == '/' ? ';' : *p == ';' ? ',' : *p;
	b[n] = 0;
	double ko = s->st_blocks / 2. / (s->st_nlink ? s->st_nlink : 1);
	ajoute(b, ko);
	fichiers += ko;
	return 0;
}
static double programmes(void) {
	double somme = 0;
	DIR *d = opendir("/proc");
	for (struct dirent *e; d && (e = readdir(d));) {
		if (!isdigit((uint8_t)e->d_name[0]) || atoi(e->d_name) == getpid()) continue;
		char c[300], nom[64] = "", b[600];
		snprintf(c, sizeof c, "/proc/%s/comm", e->d_name);
		char *n = lire(c);
		snprintf(nom, sizeof nom, "%.*s", (int)strcspn(n, ";\n"), n);
		free(n);
		snprintf(c, sizeof c, "/proc/%s/smaps", e->d_name);
		char *s = lire(c), zone[300] = "";
		for (char *l = s, *f; *l; l = f) {
			f = l + strcspn(l, "\n");
			if (*f) *f++ = 0;
			unsigned long a, z;
			int k = 0;
			double v;
			if (sscanf(l, "%lx-%lx %*s %*s %*s %*s %n", &a, &z, &k) >= 2 && k) {
				char *p = l + k, *q = strrchr(p, '/');
				snprintf(zone, sizeof zone, "%s", !*p ? "data" : !strcmp(p, "[heap]") ? "heap" : !strncmp(p, "[stack", 6) ? "stack" : q && q[1] ? q + 1 : p);
				for (char *x = zone; *x; x++) if (*x == ';') *x = ',';
			} else if (sscanf(l, "Pss: %lf", &v) == 1 && v > 0) {
				snprintf(b, sizeof b, "programs;%s;%s", nom, zone);
				ajoute(b, v);
				somme += v;
			}
		}
		free(s);
	}
	if (d) closedir(d);
	return somme;
}
static int memoire(const char *svg) {
	char *mi = lire("/proc/meminfo"), *io = lire("/proc/iomem"), *vm = lire("/proc/vmstat"), *l, *s;
	double total = champ(mi, "MemTotal:"), ram = 0, noyau = 0;
	// Avant MemTotal : ce que le noyau prend au demarrage, et que free ne montre jamais
	for (l = strtok_r(io, "\n", &s); l; l = strtok_r(NULL, "\n", &s)) {
		unsigned long long a, b;
		char nom[64];
		if (sscanf(l, " %llx-%llx : %63[^\n]", &a, &b, nom) != 3 || b <= a) continue;
		double ko = (b - a + 1) / 1024.;
		if (!strcmp(nom, "System RAM") && l[0] != ' ') ram += ko;
		else if (!strncmp(nom, "Kernel ", 7)) { char c[100]; snprintf(c, sizeof c, "kernel;kernel image;%s", nom + 7); ajoute(c, ko); noyau += ko; }
		else if (!strcmp(nom, "Graphics Stolen Memory")) ajoute("hardware;graphics chip (firmware)", ko);
	}
	double connu = noyau, pages = champ(vm, "nr_memmap_boot_pages ") * (sysconf(_SC_PAGESIZE) / 1024);
	ajoute("kernel;page descriptors (1.6 %)", pages);
	connu += pages;
	int n = klogctl(10, NULL, 0);
	char *j = mem(calloc(1, n > 0 ? n + 1 : 1));
	if (n > 0) klogctl(3, j, n);
	for (l = strtok_r(j, "\n", &s); l; l = strtok_r(NULL, "\n", &s)) {
		char *p = strstr(l, " hash table entries: "), *q = p ? strstr(p, "bytes, linear") : NULL, c[160];
		double v;
		if (p && q) {
			char *o = strrchr(l, ','), *m = strstr(p, "order: ");
			(void)o;
			m = m ? strchr(m, ',') : NULL;
			v = m ? strtod(m + 1, NULL) / 1024 : 0;
			while (p > l && p[-1] != ']') p--;
			snprintf(c, sizeof c, "kernel;fixed tables;%.*s", (int)(strstr(p, " hash") - p - (*p == ' ')), p + (*p == ' '));
			ajoute(c, v); connu += v;
		} else if ((p = strstr(l, "software IO TLB: mapped")) && (q = strrchr(p, '('))) { v = strtod(q + 1, NULL) * 1024; ajoute("kernel;fallback DMA buffer (swiotlb)", v); connu += v; }
	}
	free(j);
	if (ram < total) ram = total; // adresses cachees (sans les droits) : la RAM vue par le noyau
	if (ram > total) ajoute("kernel;reserved at boot, other", ram - total - connu);
	// Dans MemTotal
	double vu = 0, v;
	char *t = lire("/proc/slabinfo"), c[300];
	for (l = strtok_r(t, "\n", &s); l; l = strtok_r(NULL, "\n", &s)) {
		char nom[64];
		double nb, ts, par, pp, a, sl;
		if (sscanf(l, "%63s %*f %lf %lf %lf %lf : tunables %*f %*f %*f : slabdata %lf %lf", nom, &nb, &ts, &par, &pp, &a, &sl) != 7) continue;
		v = sl * pp * (sysconf(_SC_PAGESIZE) / 1024);
		snprintf(c, sizeof c, "kernel;small objects (slab);%s", nom);
		ajoute(c, v); vu += v;
	}
	free(t);
	t = lire("/proc/vmallocinfo");
	for (l = strtok_r(t, "\n", &s); l; l = strtok_r(NULL, "\n", &s)) {
		char qui[120], *p = strstr(l, " pages=");
		if (!p || sscanf(l, "%*s %*s %119[^+ ]", qui) != 1) continue;
		v = strtod(p + 7, NULL) * (sysconf(_SC_PAGESIZE) / 1024);
		snprintf(c, sizeof c, "kernel;large blocks (vmalloc);%s", qui);
		ajoute(c, v); vu += v;
	}
	free(t);
	ajoute("kernel;page tables", v = champ(mi, "PageTables:")); vu += v;
	ajoute("kernel;per processor", v = champ(mi, "Percpu:")); vu += v;
	FILE *f = fopen("/proc/self/mounts", "r");
	char pt[512], ty[64];
	dev_t deja[64];
	int nd = 0;
	while (f && fscanf(f, "%*s %511s %63s %*[^\n]", pt, ty) == 2) {
		struct stat st;
		bool double_ = false;
		if ((strcmp(ty, "tmpfs") && strcmp(ty, "rootfs") && strcmp(ty, "ramfs")) || stat(pt, &st)) continue;
		for (int i = 0; i < nd; i++) double_ |= deja[i] == st.st_dev;
		if (double_ || nd == 64) continue;
		deja[nd++] = st.st_dev;
		base = pt;
		nftw(pt, un_fichier, 32, FTW_PHYS | FTW_MOUNT);
	}
	if (f) fclose(f);
	double shm = champ(mi, "Shmem:");
	if (shm > fichiers) ajoute("files in memory;other (screen, shared)", shm - fichiers);
	double prog = programmes();
	// Cache non reprenable tout de suite : rien. Le reste de ce que free appelle "used" et que personne ne reclame :
	double pris = total - champ(mi, "MemFree:") - champ(mi, "Buffers:") - champ(mi, "Cached:") - champ(mi, "AnonPages:");
	ajoute("kernel;other (pages taken by drivers)", pris - vu);
	if (!svg) printf("Free or reclaimable right away: %s of %s of RAM; programs: %s\n\n", taille(champ(mi, "MemAvailable:")), taille(ram), taille(prog));
	free(mi); free(io); free(vm);
	return sortir(svg);
}

// --- disque -------------------------------------------------------------------------------
static int un_disque(const char *c, const struct stat *s, int t, struct FTW *w) {
	(void)w;
	if (t == FTW_DNR || !s->st_blocks) return 0;
	char b[4200];
	size_t n = 0;
	int niv = 0;
	for (const char *p = c + strlen(base); *p && n + 1 < sizeof b; p++) { if (*p == '/' && ++niv > 9) break; b[n++] = *p == '/' ? ';' : *p == ';' ? ',' : *p; }
	b[n] = 0;
	ajoute(n ? b : "(folder)", s->st_blocks / 2. / (s->st_nlink && t == FTW_F ? s->st_nlink : 1));
	return 0;
}

// --- processeur et reveils (perf_event_open, rien a installer) ---------------------------
#define PAGES 128u
typedef struct { unsigned long long a, n; char *nom; } Sym; // n : taille, 0 si inconnue
typedef struct { Sym *s; int n, max; } Syms;
static void sym_plus(Syms *t, unsigned long long a, unsigned long long taille_s, const char *nom) {
	if (t->n == t->max) t->s = mem(realloc(t->s, (t->max = t->max * 2 + 256) * sizeof *t->s));
	t->s[t->n++] = (Sym){a, taille_s, mem(strdup(nom))};
}
static int par_adresse(const void *a, const void *b) { unsigned long long x = ((const Sym *)a)->a, y = ((const Sym *)b)->a; return x < y ? -1 : x > y; }
static const Sym *cherche(const Syms *t, unsigned long long a) {
	int g = 0, d = t->n;
	while (g < d) { int m = (g + d) / 2; if (t->s[m].a <= a) g = m + 1; else d = m; }
	return g ? &t->s[g - 1] : NULL;
}
static Syms noyau_syms;
static void lire_kallsyms(void) {
	FILE *f = fopen("/proc/kallsyms", "r");
	char l[512], ty, nom[256];
	unsigned long long a;
	while (f && fgets(l, sizeof l, f))
		if (sscanf(l, "%llx %c %255s", &a, &ty, nom) == 3 && a && strchr("tTwW", ty)) sym_plus(&noyau_syms, a, 0, nom);
	if (f) fclose(f);
	if (noyau_syms.n) qsort(noyau_syms.s, noyau_syms.n, sizeof(Sym), par_adresse);
}

// symboles d'un programme ou d'une bibliotheque (ELF 64 bits)
typedef struct Elf { char *chemin; Syms syms; Elf64_Phdr *ph; int nph; struct Elf *suivant; } Elf;
static Elf *elfs;
static Elf *ouvrir_elf(int pid, const char *chemin) {
	for (Elf *e = elfs; e; e = e->suivant) if (!strcmp(e->chemin, chemin)) return e;
	Elf *e = mem(calloc(1, sizeof *e));
	e->chemin = mem(strdup(chemin));
	e->suivant = elfs; elfs = e;
	char c[4200];
	snprintf(c, sizeof c, "/proc/%d/root%s", pid, chemin); // le fichier vu par le programme (conteneur compris)
	int fd = open(c, O_RDONLY | O_CLOEXEC);
	if (fd < 0) fd = open(chemin, O_RDONLY | O_CLOEXEC);
	struct stat st;
	if (fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size < (off_t)sizeof(Elf64_Ehdr)) { if (fd >= 0) close(fd); return e; }
	size_t n = st.st_size;
	const uint8_t *m = mmap(NULL, n, PROT_READ, MAP_PRIVATE, fd, 0);
	close(fd);
	if (m == MAP_FAILED) return e;
	const Elf64_Ehdr *h = (const void *)m;
	if (!memcmp(h->e_ident, ELFMAG, SELFMAG) && h->e_ident[EI_CLASS] == ELFCLASS64 && h->e_phoff + (size_t)h->e_phnum * sizeof(Elf64_Phdr) <= n && h->e_shoff + (size_t)h->e_shnum * sizeof(Elf64_Shdr) <= n) {
		e->ph = mem(malloc(h->e_phnum * sizeof *e->ph + 1));
		memcpy(e->ph, m + h->e_phoff, h->e_phnum * sizeof *e->ph);
		e->nph = h->e_phnum;
		const Elf64_Shdr *s = (const void *)(m + h->e_shoff), *table = NULL;
		for (int i = 0; i < h->e_shnum; i++) // .symtab s'il reste, sinon .dynsym
			if (s[i].sh_type == SHT_SYMTAB || (s[i].sh_type == SHT_DYNSYM && !table)) table = &s[i];
		if (table && table->sh_link < h->e_shnum && table->sh_offset + table->sh_size <= n && s[table->sh_link].sh_offset + s[table->sh_link].sh_size <= n) {
			const Elf64_Sym *y = (const void *)(m + table->sh_offset);
			const char *noms = (const char *)m + s[table->sh_link].sh_offset;
			for (size_t i = 0; i < table->sh_size / sizeof *y; i++)
				if (ELF64_ST_TYPE(y[i].st_info) == STT_FUNC && y[i].st_value && y[i].st_name < s[table->sh_link].sh_size) sym_plus(&e->syms, y[i].st_value, y[i].st_size, noms + y[i].st_name);
			if (e->syms.n) qsort(e->syms.s, e->syms.n, sizeof(Sym), par_adresse);
		}
	}
	munmap((void *)m, n);
	return e;
}

typedef struct Zone { unsigned long long debut, fin, off; char *chemin; } Zone;
typedef struct Proc { int pid; char comm[32]; Zone *z; int nz, maxz; struct Proc *suivant; } Proc;
static Proc *procs[256];
static void zone_plus(Proc *p, unsigned long long a, unsigned long long b, unsigned long long off, const char *chemin) {
	if (p->nz == p->maxz) p->z = mem(realloc(p->z, (p->maxz = p->maxz * 2 + 16) * sizeof *p->z));
	p->z[p->nz++] = (Zone){a, b, off, mem(strdup(chemin))};
}
static void lire_comm(int id, char *c, size_t n) {
	char f[64];
	snprintf(f, sizeof f, "/proc/%d/comm", id);
	int fd = open(f, O_RDONLY | O_CLOEXEC);
	ssize_t k = fd < 0 ? 0 : read(fd, f, sizeof f - 1);
	if (fd >= 0) close(fd);
	if (k <= 0) return;
	f[k] = 0;
	snprintf(c, n, "%.*s", (int)strcspn(f, "\n;"), f);
}
static Proc *proc(int pid, bool cartes) {
	Proc *p = procs[pid & 255];
	while (p && p->pid != pid) p = p->suivant;
	if (p) return p;
	p = mem(calloc(1, sizeof *p));
	p->pid = pid;
	p->suivant = procs[pid & 255]; procs[pid & 255] = p;
	snprintf(p->comm, sizeof p->comm, "pid %d", pid);
	lire_comm(pid, p->comm, sizeof p->comm);
	if (!cartes) return p;
	char c[64], l[4400], droits[8], chemin[4096];
	snprintf(c, sizeof c, "/proc/%d/maps", pid);
	FILE *f = fopen(c, "r");
	unsigned long long a, b, off;
	while (f && fgets(l, sizeof l, f))
		if (sscanf(l, "%llx-%llx %7s %llx %*s %*s %4095[^\n]", &a, &b, droits, &off, chemin) == 5 && droits[2] == 'x') zone_plus(p, a, b, off, chemin);
	if (f) fclose(f);
	return p;
}
static void nom_noyau(char *b, size_t n, unsigned long long a) {
	const Sym *s = cherche(&noyau_syms, a);
	if (s) snprintf(b, n, "%s_[k]", s->nom); else snprintf(b, n, "0x%llx_[k]", a);
}
static void nom_programme(char *b, size_t n, Proc *p, unsigned long long a) {
	for (int i = p->nz - 1; i >= 0; i--) { // la plus recente d'abord
		const Zone *z = &p->z[i];
		if (a < z->debut || a >= z->fin) continue;
		const char *court = strrchr(z->chemin, '/');
		court = court ? court + 1 : z->chemin;
		unsigned long long off = a - z->debut + z->off;
		if (z->chemin[0] == '/') {
			Elf *e = ouvrir_elf(p->pid, z->chemin);
			for (int k = 0; k < e->nph; k++)
				if (e->ph[k].p_type == PT_LOAD && off >= e->ph[k].p_offset && off < e->ph[k].p_offset + e->ph[k].p_filesz) {
					unsigned long long v = off - e->ph[k].p_offset + e->ph[k].p_vaddr;
					const Sym *s = cherche(&e->syms, v);
					if (s && (!s->n || v < s->a + s->n)) { // pas au-dela : un programme epluche ne garde que quelques noms
						snprintf(b, n, "%s", s->nom); return; }
				}
		}
		snprintf(b, n, "%s+0x%llx", court, off & ~0xfffULL); // sans symbole : par page
		return;
	}
	snprintf(b, n, "[?]");
}

// une file d'echantillons du noyau par evenement et par coeur
enum { E_CYCLES, E_CHANGE };
typedef struct { int fd, sorte; struct perf_event_mmap_page *m; } File;
static File *files;
static int nfiles;
static unsigned long long perdus;
static int ouvrir_evt(struct perf_event_attr *a, int sorte) {
	int n = sysconf(_SC_NPROCESSORS_CONF), ok = 0;
	size_t page = sysconf(_SC_PAGESIZE);
	a->size = sizeof *a;
	a->disabled = 1;
	a->sample_id_all = 0;
	for (int c = 0; c < n; c++) {
		int fd = syscall(SYS_perf_event_open, a, -1, c, -1, PERF_FLAG_FD_CLOEXEC);
		if (fd < 0) continue;
		void *m = mmap(NULL, (PAGES + 1) * page, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
		if (m == MAP_FAILED) { close(fd); continue; }
		files = mem(realloc(files, (nfiles + 1) * sizeof *files));
		files[nfiles++] = (File){fd, sorte, m};
		ok++;
	}
	return ok;
}

static int cible, moi;
static double nb_ech, nb_change;
static bool dans_ordonnanceur(const char *s) {
	static const char *const d[] = {"__schedule_[", "schedule_[", "__cond_resched", "preempt_schedule", "__preempt_schedule", "perf_", "__perf_", "__traceiter", "schedule_idle", "schedule_preempt"};
	for (unsigned i = 0; i < sizeof d / sizeof *d; i++) if (!strncmp(s, d[i], strlen(d[i]))) return true;
	return false;
}
static void nom_tache(char *b, size_t n, const char *comm) { // "kworker/1:2-events" -> "kworker (events)"
	const char *t = strchr(comm, '-');
	if (!t) t = strchr(comm, '+');
	if (!strncmp(comm, "kworker/", 8)) snprintf(b, n, "kworker (%s)", t ? t + 1 : "-"); else snprintf(b, n, "%s", comm);
}
static void echantillon(int sorte, const uint8_t *d) {
	uint32_t pid, tid;
	memcpy(&pid, d, 4); memcpy(&tid, d + 4, 4);
	d += 8;
	if ((int)pid == moi || (cible && (int)pid != cible)) return;
	unsigned long long nr, ip[128], contexte = 0;
	memcpy(&nr, d, 8);
	if (nr > 128) nr = 128;
	memcpy(ip, d + 8, nr * 8);
	char comm[48] = "", cadre[128][200];
	int n = 0;
	bool ordo = sorte == E_CHANGE;
	Proc *p = pid ? proc(pid, true) : NULL;
	for (unsigned long long i = 0; i < nr; i++) {
		if (ip[i] >= (unsigned long long)PERF_CONTEXT_MAX) { contexte = ip[i]; continue; }
		if (contexte == (unsigned long long)PERF_CONTEXT_KERNEL) {
			nom_noyau(cadre[n], sizeof *cadre, ip[i] - (i > 1));
			if (ordo && dans_ordonnanceur(cadre[n])) continue;
			ordo = false;
		} else if (contexte == (unsigned long long)PERF_CONTEXT_USER && p) nom_programme(cadre[n], sizeof *cadre, p, ip[i]);
		else continue;
		for (char *x = cadre[n]; *x; x++) if (*x == ';') *x = ',';
		n++;
	}
	if (!pid) snprintf(comm, sizeof comm, "kernel idle");
	else {
		snprintf(comm, sizeof comm, "%s", p->comm);
		if (tid != pid) { Proc *t = proc(tid, false); snprintf(comm, sizeof comm, "%s", t->comm); }
	}
	static char pile[128 * 200 + 400];
	if (sorte == E_CHANGE) {
		if (!pid && !tid) return;
		char t[64];
		nom_tache(t, sizeof t, comm);
		// le travail en cours (kworker), puis ou la tache s'endort : les premieres fonctions hors ordonnanceur
		int k = snprintf(pile, sizeof pile, "tasks (switches);%s;", t);
		for (int i = 1; i < n; i++)
			if (!strncmp(cadre[i], "process_one_work", 16)) { k += snprintf(pile + k, sizeof pile - k, "[%.*s] ", (int)strcspn(cadre[i - 1], "_") ? (int)(strstr(cadre[i - 1], "_[k]") - cadre[i - 1]) : 0, cadre[i - 1]); break; }
		for (int i = 0, vus = 0; i < n && vus < 3; i++, vus++) k += snprintf(pile + k, sizeof pile - k, "%s%.*s", vus ? " < " : "sleeps in ", (int)(strstr(cadre[i], "_[k]") ? strstr(cadre[i], "_[k]") - cadre[i] : (int)strlen(cadre[i])), cadre[i]);
		ajoute(pile, 1);
		nb_change++;
		return;
	}
	if (!pid) for (int i = 0; i < n; i++) if (!strncmp(cadre[i], "intel_idle", 10) || !strncmp(cadre[i], "pv_native_safe_halt", 19) || !strncmp(cadre[i], "mwait_idle", 10)) { if (!i) return; }
	int k = snprintf(pile, sizeof pile, "%s", comm);
	for (int i = n - 1; i >= 0; i--) k += snprintf(pile + k, sizeof pile - k, ";%s", cadre[i]);
	ajoute(pile, 1);
	nb_ech++;
}
// pendant "reveils" : ce qui s'execute hors veille, range par la fonction que le noyau appelle (minuteurs, travaux)
static void appels(const uint8_t *d) {
	static const char *const racines[][2] = {{"__hrtimer_run_queues", "precise timers"}, {"call_timer_fn", "kernel timers"}, {"process_one_work", "deferred work"}};
	unsigned long long nr, ip[128];
	memcpy(&nr, d + 8, 8);
	if (nr > 128) nr = 128;
	memcpy(ip, d + 16, nr * 8);
	for (unsigned long long i = 1; i < nr; i++) {
		const Sym *s = ip[i] < (unsigned long long)PERF_CONTEXT_MAX ? cherche(&noyau_syms, ip[i]) : NULL;
		for (unsigned r = 0; s && r < 3; r++) {
			if (strncmp(s->nom, racines[r][0], strlen(racines[r][0]))) continue;
			const Sym *f = cherche(&noyau_syms, ip[i - 1]);
			char c[300];
			snprintf(c, sizeof c, "%s (share of time awake);%s", racines[r][1], f ? f->nom : "?");
			ajoute(c, 1);
			return;
		}
	}
	ajoute("other (share of time awake);other", 1);
}
static bool reveils_mode;
static void vider(void) {
	static uint8_t r[65536];
	size_t page = sysconf(_SC_PAGESIZE), taille_ = PAGES * page;
	for (int i = 0; i < nfiles; i++) {
		struct perf_event_mmap_page *m = files[i].m;
		uint8_t *base_ = (uint8_t *)m + page;
		unsigned long long tete = __atomic_load_n(&m->data_head, __ATOMIC_ACQUIRE), q = m->data_tail;
		while (q < tete) {
			struct perf_event_header h;
			for (size_t k = 0; k < sizeof h; k++) ((uint8_t *)&h)[k] = base_[(q + k) % taille_];
			if (!h.size) break;
			for (size_t k = 0; k < h.size; k++) r[k] = base_[(q + k) % taille_];
			r[h.size < sizeof r - 1 ? h.size : sizeof r - 1] = 0;
			const uint8_t *d = r + sizeof h;
			if (h.type == PERF_RECORD_SAMPLE) {
				if (reveils_mode && files[i].sorte == E_CYCLES) appels(d);
				else echantillon(files[i].sorte, d);
			} else if (h.type == PERF_RECORD_COMM) {
				uint32_t pid, tid;
				memcpy(&pid, d, 4); memcpy(&tid, d + 4, 4);
				Proc *p = proc(tid, false);
				snprintf(p->comm, sizeof p->comm, "%s", (const char *)d + 8);
				if (h.misc & PERF_RECORD_MISC_COMM_EXEC) proc(pid, false)->nz = 0;
			} else if (h.type == PERF_RECORD_MMAP && !(h.misc & PERF_RECORD_MISC_MMAP_DATA)) {
				uint32_t pid;
				unsigned long long v[3];
				memcpy(&pid, d, 4); memcpy(v, d + 8, 24);
				if ((int)pid > 0) zone_plus(proc(pid, false), v[0], v[0] + v[1], v[2], (const char *)d + 32);
			} else if (h.type == PERF_RECORD_LOST) { unsigned long long v; memcpy(&v, d + 8, 8); perdus += v; }
			q += h.size;
		}
		__atomic_store_n(&m->data_tail, q, __ATOMIC_RELEASE);
	}
}
static double maintenant(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static volatile sig_atomic_t arret;
static void arreter(int s) { (void)s; arret = 1; }
static double mesurer(double duree, int pas_ms) {
	signal(SIGINT, arreter);
	for (int i = 0; i < nfiles; i++) ioctl(files[i].fd, PERF_EVENT_IOC_ENABLE, 0);
	double t0 = maintenant(), t;
	while (!arret && (t = maintenant() - t0) < duree) {
		double reste = (duree - t) * 1000;
		poll(NULL, 0, reste < pas_ms ? (int)reste + 1 : pas_ms);
		vider();
	}
	for (int i = 0; i < nfiles; i++) ioctl(files[i].fd, PERF_EVENT_IOC_DISABLE, 0);
	t = maintenant() - t0;
	vider();
	return t;
}
static int ouvrir_cycles(unsigned long long frequence, unsigned long long periode, bool suivre) {
	struct perf_event_attr a = {.type = PERF_TYPE_HARDWARE, .config = PERF_COUNT_HW_CPU_CYCLES, .sample_type = PERF_SAMPLE_TID | PERF_SAMPLE_CALLCHAIN, .comm = suivre, .comm_exec = suivre, .mmap = suivre};
	if (periode) a.sample_period = periode; else { a.freq = 1; a.sample_freq = frequence; }
	int n = ouvrir_evt(&a, E_CYCLES);
	if (n) return n;
	a.type = PERF_TYPE_SOFTWARE; a.config = PERF_COUNT_SW_CPU_CLOCK; // machine sans compteurs (emulateur)
	if (periode) { a.sample_period = 100000; }
	return ouvrir_evt(&a, E_CYCLES);
}
static void plie(FILE *o, const N *n, char *pile, size_t k, size_t max) {
	double reste = n->ko;
	for (const N *f = n->fils; f; f = f->suivant) {
		size_t l = snprintf(pile + k, max - k, "%s%s", k ? ";" : "", f->nom);
		plie(o, f, pile, k + l < max ? k + l : max - 1, max);
		reste -= f->ko;
		pile[k] = 0;
	}
	if (k && reste > 0) fprintf(o, "%.*s %.0f\n", (int)k, pile, reste);
}

static int cpu(double duree, const char *svg) {
	lire_kallsyms();
	if (!ouvrir_cycles(997, 0, true)) { perror("perf_event_open (root is required)"); return 1; }
	racine.nom = "processor"; unite = U_ECH;
	double t = mesurer(duree, 100);
	fprintf(stderr, "%.0f samples in %.1f s (997 per second and per busy core)%s\n", nb_ech, t, perdus ? ", some samples lost" : "");
	if (!racine.ko) { fputs("Nothing: the processor is idle (or the program sleeps).\n", stderr); return 1; }
	if (svg || ecran()) return sortir(svg);
	static char pile[1 << 15];
	range(&racine);
	plie(stdout, &racine, pile, 0, sizeof pile);
	return 0;
}

// --- reveils --------------------------------------------------------------------------------
static unsigned long long sorties_veille(void) { // entrees en veille des coeurs : autant de reveils
	unsigned long long s = 0;
	for (int c = 0; c < sysconf(_SC_NPROCESSORS_CONF); c++)
		for (int e = 0;; e++) {
			char f[128];
			snprintf(f, sizeof f, "/sys/devices/system/cpu/cpu%d/cpuidle/state%d/usage", c, e);
			if (access(f, R_OK)) break;
			char *v = lire(f);
			s += strtoull(v, NULL, 10);
			free(v);
		}
	return s;
}
typedef struct { char nom[80]; double avant; } Irq;
static int interruptions(Irq *q, int max) {
	char *t = lire("/proc/interrupts"), *s = NULL;
	int n = 0;
	for (char *l = strtok_r(t, "\n", &s); l && n < max; l = strtok_r(NULL, "\n", &s)) {
		char *p = strchr(l, ':');
		if (!p) continue;
		*p++ = 0;
		double v = 0;
		for (;;) { char *f; double x = strtod(p, &f); if (f == p || (*f && *f != ' ')) break; v += x; p = f; }
		while (*p == ' ') p++;
		while (*l == ' ') l++;
		snprintf(q[n].nom, sizeof q[n].nom, "%s %.60s", l, p);
		for (char *x = q[n].nom, *y = x;; x++) { if (*x != ' ' || y[-1] != ' ') *y++ = *x == ';' ? ',' : *x; if (!*x) break; }
		q[n++].avant = v;
	}
	free(t);
	return n;
}
static void par_seconde(N *n, double t) { n->ko /= t; for (N *f = n->fils; f; f = f->suivant) par_seconde(f, t); }
static bool est_part(const char *s) { return strstr(s, "(share of time"); }
static void liste(const N *n) { // les 25 premiers de chaque rubrique
	double parts = 0;
	for (const N *r = n->fils; r; r = r->suivant) if (est_part(r->nom)) parts += r->ko;
	for (const N *r = n->fils; r; r = r->suivant) {
		bool part = est_part(r->nom);
		printf("\n%s\n", r->nom);
		int i = 0;
		for (const N *f = r->fils; f && i < 25; f = f->suivant) {
			if (!f->fils) { printf("  %8.1f%s  %s\n", part ? 100 * f->ko / parts : f->ko, part ? " %" : "/s", f->nom); i++; continue; }
			for (const N *g = f->fils; g && i < 25; g = g->suivant, i++) printf("  %8.1f/s  %-28s %s\n", g->ko, f->nom, g->nom);
		}
	}
}
static int reveils(double duree, const char *svg) {
	static Irq av[200], ap[200];
	lire_kallsyms();
	struct perf_event_attr a = {.type = PERF_TYPE_SOFTWARE, .config = PERF_COUNT_SW_CONTEXT_SWITCHES, .sample_period = 1, .sample_type = PERF_SAMPLE_TID | PERF_SAMPLE_CALLCHAIN, .comm = 1};
	if (!ouvrir_evt(&a, E_CHANGE)) { perror("perf_event_open (root is required)"); return 1; }
	// ni points de trace ni kprobes dans ce noyau : les fonctions appelees sont vues par echantillonnage
	ouvrir_cycles(0, 20000, false);
	racine.nom = "wakeups per second"; unite = U_PAR_S;
	reveils_mode = true;
	int n = interruptions(av, 200);
	unsigned long long v0 = sorties_veille();
	double t = mesurer(duree, 500);
	double veille = (sorties_veille() - v0) / t;
	interruptions(ap, 200);
	for (int i = 0; i < n; i++)
		if (ap[i].avant > av[i].avant && strncmp(av[i].nom, "PMI ", 4) && strncmp(av[i].nom, "NMI ", 4)) { char c[120]; snprintf(c, sizeof c, "interrupts;%s", av[i].nom); ajoute(c, ap[i].avant - av[i].avant); }
	printf("Over %.1f s: %.0f wakeups per second (all cores, this measurement included), %.0f task switches per second%s\n", t, veille, nb_change / t, perdus ? " (samples lost)" : "");
	par_seconde(&racine, t);
	range(&racine);
	if (svg || ecran()) { // les parts sont des echantillons, pas des reveils : hors du dessin
		for (N **p = &racine.fils; *p;) if (est_part((*p)->nom)) { racine.ko -= (*p)->ko; *p = (*p)->suivant; } else p = &(*p)->suivant;
		return sortir(svg);
	}
	liste(&racine);
	return 0;
}

int main(int argc, char **argv) {
	const char *a = argc > 1 ? argv[1] : "";
	if (!strcmp(a, "memoire") && argc <= 3) { racine.nom = "memory used"; return memoire(argc == 3 ? argv[2] : NULL); }
	if (!strcmp(a, "disque") && (argc == 3 || argc == 4)) {
		racine.nom = argv[2]; base = argv[2];
		if (nftw(argv[2], un_disque, 64, FTW_PHYS | FTW_MOUNT)) { perror(argv[2]); return 1; }
		if (!racine.ko) { fputs("Empty folder.\n", stderr); return 1; }
		return sortir(argc == 4 ? argv[3] : NULL);
	}
	if (!strcmp(a, "cpu") || !strcmp(a, "reveils")) {
		double duree = 5;
		const char *svg = NULL;
		moi = getpid();
		for (int i = 2; i < argc; i++)
			if (!strcmp(argv[i], "-p") && i + 1 < argc && *a == 'c') cible = atoi(argv[++i]);
			else if (!strcmp(argv[i], "-t") && i + 1 < argc) duree = atof(argv[++i]);
			else if (!strcmp(argv[i], "-a")) cible = 0;
			else if (argv[i][0] != '-' || !argv[i][1]) svg = argv[i];
			else goto usage;
		if (duree <= 0) goto usage;
		return *a == 'c' ? cpu(duree, svg) : reveils(duree, svg);
	}
	if (!strcmp(a, "plier") && argc == 2) {
		char *l = NULL;
		size_t m = 0;
		while (getline(&l, &m, stdin) > 0) { char *e = strrchr(l, ' '); if (!e) continue; *e = 0; ajoute(l, strtod(e + 1, NULL)); }
		free(l);
		return racine.ko ? sortir("-") : 1;
	}
usage:
	fputs("usage : beretos-flamme memoire [f.svg] | disque <dossier> [f.svg] | cpu [-p PID|-a] [-t s] [f.svg] | reveils [-t s] [f.svg] | plier < piles.txt > f.svg\n", stderr);
	return 2;
}
