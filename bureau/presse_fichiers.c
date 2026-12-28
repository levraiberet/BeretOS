// Presse-papiers de fichiers : la liste, ses formats (text/uri-list, GNOME, KDE) et le collage.
// Les chemins recus d'une application ne sont gardes que dans les dossiers qu'elle partage avec nous.
#include "presse_fichiers.h"
#include "app_fichiers.h"

extern int clip_serial;
static char **list;
static int nlist, serial = -1;
static bool cut_;

const char *const presse_mimes[] = {"text/uri-list", "x-special/gnome-copied-files", "application/x-kde-cutselection",
	"text/plain;charset=utf-8", "UTF8_STRING", "text/plain", NULL};

static void drop_list(void) { while (nlist) free(list[--nlist]); free(list); list = NULL; }
static int by_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

typedef struct { char *p; size_t n, cap; } Buf;
static void add(Buf *b, const char *s, size_t k) {
	if (b->n + k + 1 > b->cap) {
		size_t c = (b->n + k + 1) * 2;
		char *p = realloc(b->p, c);
		if (!p) return;
		b->p = p; b->cap = c;
	}
	memcpy(b->p + b->n, s, k);
	b->p[b->n += k] = 0;
}
#define ADDS(b, s) add(b, s, strlen(s))

static void keep(char **v, int n, bool cut) { // prend les chemins ; le texte du presse-papiers les suit
	drop_list();
	list = v; nlist = n; cut_ = cut;
	if (!n) return;
	qsort(list, nlist, sizeof *list, by_str);
	Buf t = {0};
	for (int i = 0; i < nlist; i++) { if (i) ADDS(&t, "\n"); ADDS(&t, list[i]); }
	if (t.p) { clip_secret = true; clip_set(t.p, t.n); } // pas dans l'historique, comme Windows
	free(t.p);
	serial = clip_serial;
}
void presse_poser(char *const *paths, int n, bool cut) {
	char **v = calloc(n + 1, sizeof *v);
	int k = 0;
	for (int i = 0; v && i < n; i++) if ((v[k] = strdup(paths[i]))) k++;
	if (v) keep(v, k, cut);
}
int presse_liste(char *const **paths, bool *cut) {
	if (serial != clip_serial || !nlist) return 0;
	if (paths) *paths = list;
	if (cut) *cut = cut_;
	return nlist;
}
void presse_vider(void) {
	if (serial == clip_serial && nlist) clip_set("", 0);
	drop_list();
}
bool presse_coupe(const char *path) {
	return cut_ && serial == clip_serial && nlist && bsearch(&path, list, nlist, sizeof *list, by_str);
}
bool presse_coller(const char *dest) {
	char *const *v;
	bool cut;
	int n = presse_liste(&v, &cut);
	if (!n || ops_busy()) return false;
	for (int i = 0; cut && i < n; i++) if (ops_guarded(v[i])) cut = false; // le systeme le garde : on copie
	if (!ops_start(cut ? OP_MOVE : OP_COPY, (char **)v, n, dest)) return false;
	if (cut) presse_vider();
	return true;
}

// --- formats ---------------------------------------------------------------------------------
static void uri(Buf *b, const char *path) {
	static const char hex[] = "0123456789ABCDEF";
	ADDS(b, "file://");
	for (const unsigned char *s = (const unsigned char *)path; *s; s++) {
		if ((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || strchr("/-_.~", *s)) add(b, (const char *)s, 1);
		else { char e[3] = {'%', hex[*s >> 4], hex[*s & 15]}; add(b, e, 3); }
	}
}
char *presse_donnee(const char *mime, size_t *n) {
	char *const *v;
	bool cut;
	int k = presse_liste(&v, &cut);
	if (!k) return NULL;
	Buf b = {0};
	struct stat s; // l'interieur d'un ZIP n'est pas un fichier pour les autres applications
	if (!lstat(v[0], &s) || errno != ENOTDIR) {} else return NULL;
	if (!strcmp(mime, "text/uri-list")) for (int i = 0; i < k; i++) { uri(&b, v[i]); ADDS(&b, "\r\n"); }
	else if (!strcmp(mime, "x-special/gnome-copied-files")) {
		ADDS(&b, cut ? "cut" : "copy");
		for (int i = 0; i < k; i++) { ADDS(&b, "\n"); uri(&b, v[i]); }
	} else if (!strcmp(mime, "application/x-kde-cutselection")) ADDS(&b, cut ? "1" : "0");
	else return NULL;
	if (b.p) *n = b.n;
	return b.p;
}
const char *presse_choix(char *const *offered, int n) {
	static const char *const want[] = {"x-special/gnome-copied-files", "text/uri-list"}; // le premier dit aussi « coupe »
	for (int w = 0; w < 2; w++) for (int i = 0; i < n; i++) if (!strcmp(offered[i], want[w])) return want[w];
	return NULL;
}
static int hexa(char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
static char *path_of(const char *s, size_t n) { // « file:///data/a%20b » ; NULL si ce n'est pas un fichier d'ici
	if (n < 8 || strncmp(s, "file://", 7)) return NULL;
	s += 7; n -= 7;
	if (n > 9 && !strncmp(s, "localhost/", 10)) s += 9, n -= 9;
	char p[PATH_MAX];
	size_t k = 0;
	for (size_t i = 0; i < n; i++) {
		int c = (unsigned char)s[i];
		if (c == '%') {
			int h = i + 2 < n ? hexa(s[i + 1]) : -1, l = h >= 0 ? hexa(s[i + 2]) : -1;
			if (l < 0) return NULL;
			c = h * 16 + l; i += 2;
		}
		if (!c || c == '\n' || k + 1 >= sizeof p) return NULL;
		p[k++] = c;
	}
	while (k > 1 && p[k - 1] == '/') k--;
	p[k] = 0;
	static const char *const roots[] = {"/data/", "/tmp/", "/root/", "/mnt/"};
	bool ok = false;
	for (int i = 0; i < 4; i++) ok |= !strncmp(p, roots[i], strlen(roots[i]));
	for (const char *q = p; ok && (q = strchr(q, '/')); q++) // ni « . » ni « .. »
		if (q[1] == '.' && (!q[2] || q[2] == '/' || (q[2] == '.' && (!q[3] || q[3] == '/')))) ok = false;
	return ok ? strdup(p) : NULL;
}
void presse_recevoir(const char *mime, const char *data, size_t n) {
	bool gnome = !strcmp(mime, "x-special/gnome-copied-files"), cut = false;
	char **v = NULL;
	int k = 0;
	for (size_t i = 0, line = 0; i < n && k < 100000; line++) {
		size_t j = i;
		while (j < n && data[j] != '\n' && data[j]) j++;
		size_t l = j - i;
		while (l && data[i + l - 1] == '\r') l--;
		if (gnome && !line) cut = l == 3 && !memcmp(data + i, "cut", 3);
		else if (l && data[i] != '#') {
			char *p = path_of(data + i, l), **t = p ? realloc(v, (k + 1) * sizeof *v) : NULL;
			if (t) { v = t; v[k++] = p; } else free(p);
		}
		i = j + 1;
	}
	if (k) keep(v, k, cut);
	else { free(v); clip_secret = false; clip_set(data, n); } // une adresse du web, par exemple : du texte
}
