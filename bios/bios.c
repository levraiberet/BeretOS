// beretos-bios : les reglages du BIOS depuis le systeme, sans ecran ni clavier au demarrage.
//   beretos-bios                     les reglages utiles, en clair, et ce qu'on conseille pour une machine autonome
//   beretos-bios liste [mot]         tous les reglages : position, menu, nom, valeur, choix
//   beretos-bios regler <reglage> <valeur> [--expert]    au prochain demarrage ; sauvegarde avant d'ecrire
//   beretos-bios restaurer <fichier>                     remet une sauvegarde
// Le firmware UEFI laisse en memoire reservee la description de ses menus (base HII, format IFR), et garde les valeurs dans
// des variables EFI. On lit les deux : rien n'est propre a un modele. Ecrire une valeur se fait dans la variable du menu.
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fs.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

typedef struct { uint32_t val; char *nom; bool defaut; } Choix;
typedef struct { char *nom, *menu, *var; int off, taille, type; uint32_t min, max; Choix *c; int nc; } Reglage; // type : 5 liste, 6 case, 7 nombre
typedef struct { char *nom; uint8_t *d; int n; } Var; // valeur avec ses 4 octets d'attributs
static Reglage *reg;
static int nreg, nvar;
static Var vars[64];
static const char *efi;

static void *mem(void *p) { if (!p) { fputs("memoire insuffisante\n", stderr); exit(1); } return p; }
static uint32_t lit(const uint8_t *p, int n) { uint32_t v = 0; while (n--) v = v << 8 | p[n]; return v; }
static uint8_t *fichier(const char *c, int *n) {
	int f = open(c, O_RDONLY | O_CLOEXEC);
	struct stat s;
	if (f < 0) return NULL;
	if (fstat(f, &s) || s.st_size <= 0 || s.st_size > 32 << 20) { close(f); return NULL; }
	uint8_t *b = mem(malloc(s.st_size));
	*n = read(f, b, s.st_size); // une variable EFI se lit en une fois
	close(f);
	if (*n <= 0) { free(b); return NULL; }
	return b;
}

// --- base des menus -----------------------------------------------------------------
static uint8_t *memoire(uint64_t ou, size_t n) { // copie d'une zone reservee par le firmware
	int f = open("/dev/mem", O_RDONLY | O_CLOEXEC);
	if (f < 0) return NULL;
	uint64_t page = ou & ~4095ull;
	size_t k = n + (ou - page);
	uint8_t *m = mmap(NULL, k, PROT_READ, MAP_SHARED, f, page), *b = NULL;
	close(f);
	if (m == MAP_FAILED) return NULL;
	b = mem(malloc(n));
	memcpy(b, m + (ou - page), n);
	munmap(m, k);
	return b;
}
static uint8_t *base_hii(size_t *n) {
	const char *f = getenv("BERETOS_BIOS_HII"); // essais : une base deja copiee
	int k;
	if (f) { uint8_t *b = fichier(f, &k); *n = b ? k : 0; return b; }
	char c[512];
	snprintf(c, sizeof c, "%s/HiiDB-1b838190-4625-4ead-abc9-cd5e6af18fe0", efi);
	uint8_t *v = fichier(c, &k);
	if (!v || k < 12) return NULL;
	uint32_t a = lit(v + 4, 4), b = lit(v + 8, 4);
	free(v);
	uint64_t ou = b ? b : a; // EDK2 : taille puis adresse ; AMI : adresse seule, sur 64 bits
	size_t t = b ? a : 0;
	if (!t) {
		uint8_t *h = memoire(ou, 20);
		if (!h) return NULL;
		t = (size_t)lit(h + 16, 4) + 20;
		free(h);
	}
	if (t < 24 || t > 16 << 20) return NULL;
	*n = t;
	return memoire(ou, t);
}

// --- textes ---------------------------------------------------------------------------
static char **txt;
static int ntxt;
static void texte(int id, char *s) {
	if (id >= ntxt) { int n = id + 256; txt = mem(realloc(txt, n * sizeof *txt)); memset(txt + ntxt, 0, (n - ntxt) * sizeof *txt); ntxt = n; }
	txt[id] = s;
}
static char *dit(int id) { return id > 0 && id < ntxt && txt[id] ? txt[id] : ""; }
static char *propre(char *s) { // espaces et symboles de marque en trop
	char *o = s, *d = s;
	while (isspace((unsigned char)*s)) s++;
	while (*s) {
		if ((uint8_t)*s == 0xc2 && (uint8_t)s[1] == 0xae) { s += 2; continue; }
		*d++ = (unsigned char)*s < 32 ? ' ' : *s;
		s++;
	}
	while (d > o && d[-1] == ' ') d--;
	*d = 0;
	return o;
}
static void textes(const uint8_t *p, int l) {
	if (l < 47) return;
	int hs = lit(p + 4, 4), i = lit(p + 8, 4), id = 1;
	bool en = hs > 48 && hs <= l && !strncmp((const char *)p + 46, "en", 2);
	if (i < 47 || i >= l) return;
	if (ntxt && !en) return; // l'anglais d'abord, sinon la premiere langue
	while (i < l && p[i]) {
		if (p[i] == 0x14) { // UCS-2
			int e = i + 1;
			while (e + 1 < l && (p[e] || p[e + 1])) e += 2;
			if (e + 1 >= l) return;
			char *s = mem(malloc((e - i) * 3 / 2 + 4)), *d = s;
			for (int k = i + 1; k < e; k += 2) {
				unsigned c = p[k] | p[k + 1] << 8;
				if (c < 0x80) *d++ = c;
				else if (c < 0x800) { *d++ = 0xc0 | c >> 6; *d++ = 0x80 | (c & 63); }
				else { *d++ = 0xe0 | c >> 12; *d++ = 0x80 | (c >> 6 & 63); *d++ = 0x80 | (c & 63); }
			}
			*d = 0;
			texte(id++, propre(s));
			i = e + 2;
		} else if (p[i] == 0x10) {
			const uint8_t *e = memchr(p + i + 1, 0, l - i - 1);
			if (!e) return;
			texte(id++, propre(mem(strdup((const char *)p + i + 1))));
			i = e - p + 1;
		} else if (p[i] == 0x20 && i + 3 <= l) { texte(id, dit(lit(p + i + 1, 2))); id++; i += 3; }
		else if (p[i] == 0x21 && i + 3 <= l) { id += lit(p + i + 1, 2); i += 3; }
		else if (p[i] == 0x22 && i + 2 <= l) { id += p[i + 1]; i += 2; }
		else return;
	}
}

// --- menus ----------------------------------------------------------------------------
static char *nom_var(const uint8_t *nom, int l, const uint8_t *g) { // "Setup-ec87d643-..." comme dans efivarfs
	char s[200];
	int k = strnlen((const char *)nom, l);
	if (!k || k > 120) return NULL;
	snprintf(s, sizeof s, "%.*s-%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x", k, nom, lit(g, 4), lit(g + 4, 2), lit(g + 6, 2),
		g[8], g[9], g[10], g[11], g[12], g[13], g[14], g[15]);
	return mem(strdup(s));
}
static void menus(const uint8_t *p, int l) {
	struct { int id; char *nom; } vs[64];
	int nvs = 0, cur = -1;
	char *menu = "";
	for (int i = 4; i + 2 <= l;) {
		const uint8_t *o = p + i;
		int k = o[1] & 0x7f;
		if (k < 2 || i + k > l) return;
		i += k;
		if (o[0] == 0x24 && k > 22 && nvs < 64) { vs[nvs].id = lit(o + 18, 2); vs[nvs++].nom = nom_var(o + 22, k - 22, o + 2); }
		else if (o[0] == 0x26 && k > 26 && nvs < 64) { vs[nvs].id = lit(o + 2, 2); vs[nvs++].nom = nom_var(o + 26, k - 26, o + 4); }
		else if (o[0] == 1 && k >= 6) { menu = dit(lit(o + 4, 2)); cur = -1; }
		else if (o[0] >= 5 && o[0] <= 7 && k >= 14) {
			Reglage r = {.nom = dit(lit(o + 2, 2)), .menu = menu, .off = lit(o + 10, 2), .type = o[0], .taille = o[0] == 6 ? 1 : 1 << (o[13] & 3)};
			for (int v = 0; v < nvs; v++) if (vs[v].id == (int)lit(o + 8, 2)) r.var = vs[v].nom;
			cur = -1;
			if (!r.var || !*r.nom || r.taille > 4) continue;
			if (o[0] == 6) r.max = 1;
			else if (k >= 14 + 3 * r.taille) { r.min = lit(o + 14, r.taille); r.max = lit(o + 14 + r.taille, r.taille); }
			if (!(nreg & 255)) reg = mem(realloc(reg, (nreg + 256) * sizeof *reg));
			cur = nreg;
			reg[nreg++] = r;
		} else if (o[0] == 8 || o[0] == 0x0c || o[0] == 0x0f || (o[0] >= 0x1a && o[0] <= 0x1c) || o[0] == 0x23) cur = -1; // autre question
		else if (o[0] == 9 && cur >= 0 && reg[cur].type == 5 && k >= 7) {
			static const int t[] = {1, 2, 4, 8, 1};
			int n = o[5] < 5 ? t[o[5]] : 0;
			if (!n || k < 6 + n) continue;
			Reglage *r = &reg[cur];
			r->c = mem(realloc(r->c, (r->nc + 1) * sizeof *r->c));
			r->c[r->nc++] = (Choix){lit(o + 6, n > 4 ? 4 : n), dit(lit(o + 2, 2)), o[4] & 0x10};
		}
	}
}
static void liste(const uint8_t *b, size_t n) { // listes de paquets a la suite ; les textes d'abord, les menus s'y referent
	for (size_t p = 0; p + 24 <= n;) {
		size_t l = lit(b + p + 16, 4);
		if (l < 24 || l > n - p) return;
		txt = NULL; ntxt = 0; // les textes deja lus restent : les reglages pointent dessus
		for (int passe = 0; passe < 2; passe++)
			for (size_t q = p + 20; q + 4 <= p + l;) {
				uint32_t h = lit(b + q, 4), k = h & 0xffffff, t = h >> 24;
				if (t == 0xdf || k < 4 || k > p + l - q) break;
				if (passe == 0 && t == 4) textes(b + q, k);
				if (passe == 1 && t == 2) menus(b + q, k);
				q += k;
			}
		p += l;
	}
}
static bool charger(void) {
	size_t n;
	uint8_t *b = base_hii(&n);
	if (!b || n < 64) { fputs("Ce BIOS ne publie pas la description de ses menus : reglages illisibles depuis le systeme.\n", stderr); return false; }
	// AMI met un en-tete de plus autour de toutes les listes : le premier paquet n'en serait pas un
	uint32_t h = lit(b + 20, 4);
	size_t k = h & 0xffffff, dedans = lit(b + 36, 4);
	bool paquet = (h >> 24) >= 1 && (h >> 24) <= 9 && k >= 4 && k <= lit(b + 16, 4);
	if (!paquet && dedans >= 24 && dedans <= n - 20) liste(b + 20, n - 20);
	else liste(b, n);
	free(b);
	if (!nreg) fputs("Aucun reglage trouve dans ce BIOS.\n", stderr);
	return nreg > 0;
}

// --- valeurs --------------------------------------------------------------------------
static Var *var(const char *nom) {
	for (int i = 0; i < nvar; i++) if (!strcmp(vars[i].nom, nom)) return vars[i].d ? &vars[i] : NULL;
	if (nvar == 64) return NULL;
	Var *v = &vars[nvar++];
	char c[512];
	v->nom = mem(strdup(nom));
	snprintf(c, sizeof c, "%s/%s", efi, nom);
	v->d = fichier(c, &v->n);
	return v->d ? v : NULL;
}
static bool valeur(const Reglage *r, uint32_t *v) {
	Var *x = var(r->var);
	if (!x || r->off + r->taille + 4 > x->n) return false;
	*v = lit(x->d + 4 + r->off, r->taille);
	return true;
}
static const char *clair(const Reglage *r, uint32_t v) {
	static char s[24];
	for (int i = 0; i < r->nc; i++) if (r->c[i].val == v) return r->c[i].nom;
	if (r->type == 6 && v < 2) return v ? "Oui" : "Non";
	snprintf(s, sizeof s, "%u", v);
	return s;
}
static void ligne(const Reglage *r, uint32_t v) {
	printf("%#06x  %s > %s = %s", r->off, r->menu, r->nom, clair(r, v));
	if (r->nc) { printf("  ["); for (int i = 0; i < r->nc; i++) printf("%s%s%s", i ? " | " : "", r->c[i].nom, r->c[i].defaut ? " (defaut)" : ""); printf("]"); }
	else if (r->type == 7 && r->max) printf("  [%u a %u]", r->min, r->max);
	else if (r->type == 6) printf("  [Non | Oui]");
	putchar('\n');
}
static bool meme(const Reglage *a, const Reglage *b) { return a->off == b->off && !strcmp(a->var, b->var); } // un reglage peut etre dans deux menus

// Les reglages utiles, en francais. voulu : conseil pour une machine autonome, parmi les choix du BIOS ; NULL : au gout.
// Ceux-la se changent sans --expert : aucun n'empeche la machine de demarrer.
static const struct { const char *nom, *quoi, *voulu; } utiles[] = {
	{"After Power Failure", "Apres une coupure de courant", "Power On"}, {"Restore AC Power Loss", "Apres une coupure de courant", "Power On"},
	{"Wake on LAN from S4/S5", "Allumage par le cable reseau", "Power On - Normal Boot"},
	{"Failsafe Watchdog", "Retour aux reglages d'origine si le demarrage echoue", "Oui"},
	{"Ring LED", "Anneau lumineux commande par", "SW control"}, {"Button LED", "Bouton lumineux commande par", NULL},
	{"Fan Control Mode", "Ventilateur", NULL}, {"HDD Activity LED", "Voyant du disque", NULL},
	{"Intel Virtualization Technology", "Virtualisation (machines virtuelles)", NULL}, {"Num Lock", "Verrouillage numerique", NULL},
};
#define NU (int)(sizeof utiles / sizeof *utiles)
static int utile(const Reglage *r) { for (int i = 0; i < NU; i++) if (!strcasecmp(r->nom, utiles[i].nom)) return i; return -1; }

static int resume(void) {
	for (int u = 0; u < NU; u++) for (int i = 0; i < nreg; i++) {
		uint32_t v;
		if (utile(&reg[i]) != u || !valeur(&reg[i], &v)) continue;
		const char *a = clair(&reg[i], v), *c = utiles[u].voulu;
		printf("%-52s %-26s", utiles[u].quoi, a);
		if (c && strcasecmp(a, c)) printf(" conseil : beretos-bios regler \"%s\" \"%s\"", reg[i].nom, c);
		putchar('\n');
		break;
	}
	return 0;
}
static int tout(const char *mot) {
	int n = 0;
	for (int i = 0; i < nreg; i++) {
		uint32_t v;
		bool deja = false;
		for (int k = 0; k < i && !deja; k++) deja = meme(&reg[k], &reg[i]);
		if (deja || !valeur(&reg[i], &v) || (mot && !strcasestr(reg[i].nom, mot) && !strcasestr(reg[i].menu, mot))) continue;
		ligne(&reg[i], v);
		n++;
	}
	if (!n) fputs("Aucun reglage ne correspond.\n", stderr);
	return !n;
}

// --- ecriture -------------------------------------------------------------------------
static bool ecrire(const char *nom, const uint8_t *d, int n) { // efivarfs : attributs et valeur d'un seul coup
	char c[512];
	snprintf(c, sizeof c, "%s/%s", efi, nom);
	int f = open(c, O_RDONLY | O_CLOEXEC), drap = 0;
	if (f < 0) return false;
	bool fige = !ioctl(f, FS_IOC_GETFLAGS, &drap) && (drap & FS_IMMUTABLE_FL);
	if (fige) { int libre = drap & ~FS_IMMUTABLE_FL; if (ioctl(f, FS_IOC_SETFLAGS, &libre)) { close(f); return false; } }
	int w = open(c, O_WRONLY | O_CLOEXEC);
	bool ok = w >= 0 && write(w, d, n) == n;
	int e = errno;
	if (w >= 0) close(w);
	if (fige) ioctl(f, FS_IOC_SETFLAGS, &drap);
	close(f);
	errno = e;
	return ok;
}
static bool sauver(const Var *v) {
	const char *dos = getenv("BERETOS_BIOS_SAUVE") ?: "/data/beretos/bios";
	char c[512], h[32];
	time_t t = time(NULL);
	mkdir(dos, 0700);
	strftime(h, sizeof h, "%Y%m%d-%H%M%S", localtime(&t));
	for (int i = 0; i < 100; i++) { // le nom commence par celui de la variable : restaurer sait ou la remettre
		snprintf(c, sizeof c, "%s/%s.%s%02d", dos, v->nom, h, i);
		int f = open(c, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
		if (f < 0 && errno == EEXIST) continue;
		if (f < 0) return false;
		bool ok = write(f, v->d, v->n) == v->n && !fsync(f);
		close(f);
		if (ok) printf("Sauvegarde : %s\n", c);
		return ok;
	}
	return false;
}
static bool remplacer(Var *v, const uint8_t *neuf) { // sauvegarde, ecrit, relit
	if (!sauver(v)) { fputs("Sauvegarde impossible : rien n'a ete change.\n", stderr); return false; }
	bool ok = ecrire(v->nom, neuf, v->n);
	int e = errno, n = 0;
	char c[512];
	snprintf(c, sizeof c, "%s/%s", efi, v->nom);
	uint8_t *lu = fichier(c, &n);
	bool bon = lu && n == v->n && !memcmp(lu, neuf, n), intact = lu && n == v->n && !memcmp(lu, v->d, n);
	free(lu);
	if (ok && bon) return true;
	if (intact) fprintf(stderr, "Le BIOS a refuse (%s) : rien n'a change.\n", ok ? "sans erreur" : strerror(e));
	else fprintf(stderr, "Relecture differente : %s\n", ecrire(v->nom, v->d, v->n) ? "ancienne valeur remise." : "REMETTRE la sauvegarde avant de redemarrer.");
	return false;
}
static int regler(const char *quoi, const char *val, bool expert) {
	Reglage *r = NULL;
	char *fin;
	long off = strtol(quoi, &fin, 16);
	bool pos = !strncmp(quoi, "0x", 2) && !*fin;
	uint32_t avant, v = 0;
	for (int i = 0; i < nreg; i++) {
		if (!valeur(&reg[i], &avant) || (pos ? reg[i].off != off : strcasecmp(reg[i].nom, quoi))) continue;
		if (r && !meme(r, &reg[i])) { fputs("Plusieurs reglages portent ce nom : donner sa position (beretos-bios liste).\n", stderr); return 1; }
		if (!r) r = &reg[i];
	}
	if (!r) { fprintf(stderr, "Reglage inconnu : %s (beretos-bios liste [mot])\n", quoi); return 1; }
	bool ok = false;
	for (int i = 0; i < r->nc && !ok; i++) if (!strcasecmp(r->c[i].nom, val)) { v = r->c[i].val; ok = true; }
	if (r->type == 6) { v = !strcasecmp(val, "oui") || !strcasecmp(val, "enable"); ok = v || !strcasecmp(val, "non") || !strcasecmp(val, "disable"); }
	if (r->type == 7 && isdigit((unsigned char)*val)) { unsigned long x = strtoul(val, &fin, 10); v = x; ok = !*fin && r->max && x >= r->min && x <= r->max; }
	valeur(r, &avant);
	if (!ok) { fputs("Valeur refusee. ", stderr); ligne(r, avant); return 1; }
	if (v == avant) { printf("Deja regle : %s = %s\n", r->nom, clair(r, v)); return 0; }
	if (utile(r) < 0 && !expert) { fprintf(stderr, "%s n'est pas dans les reglages sans danger : un mauvais choix peut empecher de demarrer. Ajouter --expert pour continuer.\n", r->nom); return 1; }
	Var *x = var(r->var);
	uint8_t *neuf = mem(malloc(x->n));
	memcpy(neuf, x->d, x->n);
	for (int i = 0; i < r->taille; i++) neuf[4 + r->off + i] = v >> 8 * i;
	ok = remplacer(x, neuf);
	free(neuf);
	if (!ok) return 1;
	printf("%s : %s", r->nom, clair(r, avant));
	printf(" -> %s, au prochain demarrage.\n", clair(r, v));
	return 0;
}
static int restaurer(const char *f) {
	int n;
	uint8_t *d = fichier(f, &n);
	char nom[256];
	const char *b = strrchr(f, '/');
	snprintf(nom, sizeof nom, "%s", b ? b + 1 : f);
	char *p = strrchr(nom, '.');
	if (p) *p = 0;
	Var *v = d && p ? var(nom) : NULL;
	if (!v || v->n != n || memcmp(v->d, d, 4)) { fputs("Cette sauvegarde ne correspond pas a ce BIOS.\n", stderr); return 1; }
	if (!memcmp(v->d, d, n)) { puts("Deja identique."); return 0; }
	if (!remplacer(v, d)) return 1;
	puts("Sauvegarde remise, au prochain demarrage.");
	return 0;
}

int main(int argc, char **argv) {
	efi = getenv("BERETOS_BIOS_EFI") ?: "/sys/firmware/efi/efivars";
	const char *a = argc > 1 ? argv[1] : "";
	bool expert = argc == 5 && !strcmp(argv[4], "--expert");
	if (!strcmp(a, "restaurer") && argc == 3) return restaurer(argv[2]);
	if (argc == 1) return charger() ? resume() : 1;
	if (!strcmp(a, "liste") && argc <= 3) return charger() ? tout(argc == 3 ? argv[2] : NULL) : 1;
	if (!strcmp(a, "regler") && (argc == 4 || expert)) return charger() ? regler(argv[2], argv[3], expert) : 1;
	fputs("usage : beretos-bios [liste [mot] | regler <reglage> <valeur> [--expert] | restaurer <fichier>]\n", stderr);
	return 2;
}
