// beretos-flamme : ou part la memoire (ou le disque), en flame graph. Rien a installer, rien qui tourne en dehors de la mesure.
//   beretos-flamme memoire [f.svg]           toute la memoire de la machine : noyau, fichiers en memoire, chaque programme
//   beretos-flamme disque <dossier> [f.svg]  la place prise sur le disque, dossier par dossier
//   beretos-flamme plier                     lit "a;b;c valeur" sur l'entree (format habituel des flame graphs), ecrit le SVG
// Sans fichier : un resume en texte. Largeur = taille. Le cache que le noyau rend tout de suite n'est pas compte.
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <ftw.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/klog.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct N { char *nom; double ko; struct N *fils, *suivant; } N;
static N racine = {.nom = "total"};
static void *mem(void *p) { if (!p) { fputs("memoire insuffisante\n", stderr); exit(1); } return p; }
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
static const char *taille(double ko) {
	static char b[4][24];
	static int i;
	char *s = b[i++ & 3];
	if (ko >= 1 << 20) snprintf(s, 24, "%.2f Go", ko / (1 << 20));
	else if (ko >= 1024) snprintf(s, 24, "%.1f Mo", ko / 1024);
	else snprintf(s, 24, "%.0f Ko", ko);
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
	fprintf(o, " : %s (%.1f %%)</title><rect x='%.1f' y='%d' width='%.1f' height='%d' fill='hsl(%u %u%% 62%%)'/>", taille(n->ko), 100 * n->ko / racine.ko, x, y, w > 1 ? w - 0.6 : w, HAUT - 1, 12 + h % 38, 62 + h / 64 % 25);
	if (w > 40) {
		fprintf(o, "<text x='%.1f' y='%d'>", x + 4, y + 15);
		xml(o, n->nom, (int)((w - 8) / 6.7));
		if ((w - 8) / 6.7 > strlen(n->nom) + 10) fprintf(o, " %s", taille(n->ko));
		fputs("</text>", o);
	}
	fputs("</g>\n", o);
	for (const N *f = n->fils; f; f = f->suivant) { boite(o, f, x, y + HAUT); x += LARGE * f->ko / racine.ko; }
}
static int sortir(const char *f) {
	range(&racine);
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
	size_t n = snprintf(b, sizeof b, "fichiers en memoire;%s", base);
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
				snprintf(zone, sizeof zone, "%s", !*p ? "donnees" : !strcmp(p, "[heap]") ? "tas" : !strncmp(p, "[stack", 6) ? "pile" : q && q[1] ? q + 1 : p);
				for (char *x = zone; *x; x++) if (*x == ';') *x = ',';
			} else if (sscanf(l, "Pss: %lf", &v) == 1 && v > 0) {
				snprintf(b, sizeof b, "programmes;%s;%s", nom, zone);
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
		else if (!strncmp(nom, "Kernel ", 7)) { char c[100]; snprintf(c, sizeof c, "noyau;programme du noyau;%s", nom + 7); ajoute(c, ko); noyau += ko; }
		else if (!strcmp(nom, "Graphics Stolen Memory")) ajoute("materiel;puce graphique (BIOS)", ko);
	}
	double connu = noyau, pages = champ(vm, "nr_memmap_boot_pages ") * (sysconf(_SC_PAGESIZE) / 1024);
	ajoute("noyau;description des pages (1,6 %)", pages);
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
			snprintf(c, sizeof c, "noyau;tables fixes;%.*s", (int)(strstr(p, " hash") - p - (*p == ' ')), p + (*p == ' '));
			ajoute(c, v); connu += v;
		} else if ((p = strstr(l, "software IO TLB: mapped")) && (q = strrchr(p, '('))) { v = strtod(q + 1, NULL) * 1024; ajoute("noyau;tampon DMA de secours (swiotlb)", v); connu += v; }
	}
	free(j);
	if (ram < total) ram = total; // adresses cachees (sans les droits) : la RAM vue par le noyau
	if (ram > total) ajoute("noyau;reserve au demarrage, autre", ram - total - connu);
	// Dans MemTotal
	double vu = 0, v;
	char *t = lire("/proc/slabinfo"), c[300];
	for (l = strtok_r(t, "\n", &s); l; l = strtok_r(NULL, "\n", &s)) {
		char nom[64];
		double nb, ts, par, pp, a, sl;
		if (sscanf(l, "%63s %*f %lf %lf %lf %lf : tunables %*f %*f %*f : slabdata %lf %lf", nom, &nb, &ts, &par, &pp, &a, &sl) != 7) continue;
		v = sl * pp * (sysconf(_SC_PAGESIZE) / 1024);
		snprintf(c, sizeof c, "noyau;petits objets (slab);%s", nom);
		ajoute(c, v); vu += v;
	}
	free(t);
	t = lire("/proc/vmallocinfo");
	for (l = strtok_r(t, "\n", &s); l; l = strtok_r(NULL, "\n", &s)) {
		char qui[120], *p = strstr(l, " pages=");
		if (!p || sscanf(l, "%*s %*s %119[^+ ]", qui) != 1) continue;
		v = strtod(p + 7, NULL) * (sysconf(_SC_PAGESIZE) / 1024);
		snprintf(c, sizeof c, "noyau;grands blocs (vmalloc);%s", qui);
		ajoute(c, v); vu += v;
	}
	free(t);
	ajoute("noyau;tables de pages", v = champ(mi, "PageTables:")); vu += v;
	ajoute("noyau;par processeur", v = champ(mi, "Percpu:")); vu += v;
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
	if (shm > fichiers) ajoute("fichiers en memoire;autre (ecran, partage)", shm - fichiers);
	double prog = programmes();
	// Cache non reprenable tout de suite : rien. Le reste de ce que free appelle "used" et que personne ne reclame :
	double pris = total - champ(mi, "MemFree:") - champ(mi, "Buffers:") - champ(mi, "Cached:") - champ(mi, "AnonPages:");
	ajoute("noyau;autre (pages prises par les pilotes)", pris - vu);
	if (!svg) printf("Libre ou reprenable tout de suite : %s sur %s de RAM ; programmes : %s\n\n", taille(champ(mi, "MemAvailable:")), taille(ram), taille(prog));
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
	ajoute(n ? b : "(dossier)", s->st_blocks / 2. / (s->st_nlink && t == FTW_F ? s->st_nlink : 1));
	return 0;
}

int main(int argc, char **argv) {
	const char *a = argc > 1 ? argv[1] : "";
	if (!strcmp(a, "memoire") && argc <= 3) { racine.nom = "memoire prise"; return memoire(argc == 3 ? argv[2] : NULL); }
	if (!strcmp(a, "disque") && (argc == 3 || argc == 4)) {
		racine.nom = argv[2]; base = argv[2];
		if (nftw(argv[2], un_disque, 64, FTW_PHYS | FTW_MOUNT)) { perror(argv[2]); return 1; }
		if (!racine.ko) { fputs("Dossier vide.\n", stderr); return 1; }
		return sortir(argc == 4 ? argv[3] : NULL);
	}
	if (!strcmp(a, "plier") && argc == 2) {
		char *l = NULL;
		size_t m = 0;
		while (getline(&l, &m, stdin) > 0) { char *e = strrchr(l, ' '); if (!e) continue; *e = 0; ajoute(l, strtod(e + 1, NULL)); }
		free(l);
		return racine.ko ? sortir("-") : 1;
	}
	fputs("usage : beretos-flamme memoire [f.svg] | disque <dossier> [f.svg] | plier < piles.txt > f.svg\n", stderr);
	return 2;
}
