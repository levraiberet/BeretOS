// Bloc-notes : onglets, menus, rechercher et remplacer, atteindre, zoom, retour a la ligne, encodages.
// Comme sous Windows 11, fermer la fenetre ne demande rien : les textes non enregistres sont gardes et revus.
#include "acces.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <time.h>
#include <xkbcommon/xkbcommon-keysyms.h>

enum { Z_TAB = 1, Z_SHUT, Z_NEW, Z_MBAR, Z_MENU, Z_ASK, Z_PICK, Z_FIELD, Z_FNEXT, Z_FPREV, Z_REPL, Z_REPLALL, Z_BARCLOSE, Z_CASE, Z_EXPAND, Z_STATUS };
enum { E_UNDO = 1, E_REDO, E_CUT, E_COPY, E_PASTE, E_DEL, E_ALL, E_FIND, E_NEXT, E_PREV, E_REPLACE, E_GOTO, E_DATE,
	F_NEW, F_OPEN, F_SAVE, F_SAVEAS, F_SAVEALL, F_CLOSE, F_QUIT, V_IN, V_OUT, V_RESET, V_STATUS, V_WRAP, S_ENC, S_CRLF = S_ENC + 8, S_LF };
enum { ASK_CLOSE = 1, ASK_CHANGED, ASK_EXISTS };
enum { L_TEXT, L_C, L_PY, L_SH };
enum { B_NONE, B_FIND, B_REPLACE, B_GOTO };
#define MAX (8 << 20)
#define HMEM (8 << 20)
#define TABS 16
#define STRIP 36
#define MBAR 32
#define STAT 26
#define PAD 10

typedef struct { size_t pos, nd, ni, cur, anchor; char *d, *i; int group; } Op;
typedef struct { size_t a, z; int line; } Row; // une ligne a l'ecran
typedef struct {
	char *buf;
	size_t len, cap, cur, anchor; // cur == anchor : pas de selection
	size_t *ls;                   // debut de chaque ligne
	unsigned char *lst;           // etat de coloration au debut de la ligne
	Row *rows;
	int nl, lcap, nr, rcap, wrapped; // wrapped : largeur en colonnes des lignes a l'ecran, 0 : sans retour
	char path[PATH_MAX], loaded[PATH_MAX]; // loaded : fichier lu ou ecrit en dernier, et son etat d'alors
	struct stat disk;
	bool ondisk, stale, crlf, follow, fmt; // fmt : encodage ou fins de ligne changes a la main
	int enc, lang, scroll, left;
	Op *hist;
	int nh, hcap, hpos, saved; // saved : position dans l'historique du texte enregistre
	size_t hmem;
	int sid;                   // numero de sa copie de reprise
	unsigned ver, kept;        // versions du texte : courante, et celle de la copie de reprise
} Doc;

static Doc *tab[TABS], *d;
static int ntab, act, next_sid = 1;
static Menu menu;
static Ask ask;
static Pick pick;
static int bar, barf; // barre de recherche ouverte, et son champ actif
static bool mcase, wrap = true, status = true, pick_saving;
static int zoom = 100, shut_after = -1; // onglet a fermer une fois enregistre
static char find[200], repl[200], num[12], note[160];
static bool note_bad, lost; // lost : la copie de reprise n'a pas pu etre ecrite
static double kept_at;
static bool pending_keep;

static int fs(void) { return imax(7, (14 * zoom + 50) / 100); }
static float cw(void) { return fs() * 0.6f; }
static int lh(void) { return (fs() * 10 + 4) / 7; }
static const char *base(const char *p) { const char *b = strrchr(p, '/'); return b ? b + 1 : p; }
// Encodage du fichier, garde a l'enregistrement : le Bloc-notes de Windows doit le relire tel quel.
enum { T_UTF8, T_BOM, T_16LE, T_16BE, T_1252 };
static const uint16_t hi1252[32] = {0x20ac, 0x81, 0x201a, 0x192, 0x201e, 0x2026, 0x2020, 0x2021, 0x2c6, 0x2030, 0x160, 0x2039, 0x152, 0x8d, 0x17d, 0x8f,
	0x90, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x2dc, 0x2122, 0x161, 0x203a, 0x153, 0x9d, 0x17e, 0x178};
static bool is_utf8(const unsigned char *s, size_t n) {
	for (size_t i = 0; i < n;) {
		int k = s[i] < 0x80 ? 0 : s[i] >= 0xc2 && s[i] < 0xe0 ? 1 : (s[i] & 0xf0) == 0xe0 ? 2 : s[i] >= 0xf0 && s[i] < 0xf5 ? 3 : -1;
		if (k < 0 || i + k >= n + (k == 0)) return false;
		for (int j = 1; j <= k; j++) if ((s[i + j] & 0xc0) != 0x80) return false;
		i += k + 1;
	}
	return true;
}
static char *to_utf8(const unsigned char *s, size_t n, size_t *out) { // vers notre forme : UTF-8, fins de ligne simples
	d->enc = n > 1 && s[0] == 0xff && s[1] == 0xfe ? T_16LE : n > 1 && s[0] == 0xfe && s[1] == 0xff ? T_16BE : n > 2 && !memcmp(s, "\xef\xbb\xbf", 3) ? T_BOM : is_utf8(s, n) ? T_UTF8 : T_1252;
	char *o = malloc(n * 3 + 4);
	size_t k = 0, i = d->enc == T_BOM ? 3 : d->enc == T_16LE || d->enc == T_16BE ? 2 : 0;
	if (!o) return NULL;
	while (i < n) {
		uint32_t c;
		if (d->enc == T_16LE || d->enc == T_16BE) {
			if (i + 1 >= n) break;
			int l = d->enc == T_16BE;
#define U16(p) ((uint32_t)s[(p) + l] | (uint32_t)s[(p) + !l] << 8)
			c = U16(i); i += 2;
			if (c >= 0xd800 && c < 0xdc00 && i + 1 < n && (U16(i) & 0xfc00) == 0xdc00) { c = 0x10000 + ((c - 0xd800) << 10) + (U16(i) - 0xdc00); i += 2; }
			else if (c >= 0xd800 && c < 0xe000) c = 0xfffd;
			k += utf8_put(o + k, c);
		} else if (d->enc == T_1252 && s[i] >= 0x80) { c = s[i] < 0xa0 ? hi1252[s[i] - 0x80] : s[i]; i++; k += utf8_put(o + k, c); }
		else o[k++] = s[i++];
	}
	size_t lf = 0, both = 0;
	for (size_t j = 0; j < k; j++) if (o[j] == '\n') { lf++; both += j && o[j - 1] == '\r'; }
	d->crlf = lf ? lf == both : d->crlf; // melange : laisse tel quel
	if (d->crlf && lf) { size_t q = 0; for (size_t j = 0; j < k; j++) if (!(o[j] == '\r' && j + 1 < k && o[j + 1] == '\n')) o[q++] = o[j]; k = q; }
	*out = k;
	return o;
}
static char *from_utf8(const char *s, size_t n, size_t *out) {
	char *o = malloc(n * 4 + 8);
	if (!o) return NULL;
	size_t k = 0;
	if (d->enc == T_BOM) { memcpy(o, "\xef\xbb\xbf", 3); k = 3; }
	if (d->enc == T_16LE) { memcpy(o, "\xff\xfe", 2); k = 2; }
	if (d->enc == T_16BE) { memcpy(o, "\xfe\xff", 2); k = 2; }
	for (const char *p = s, *e = s + n; p < e;) {
		uint32_t c = (unsigned char)*p < 0x80 ? (unsigned char)*p++ : utf8_next(&p), u[3];
		int m = 0;
		if (c == '\n' && d->crlf) u[m++] = '\r';
		if (c >= 0x10000 && (d->enc == T_16LE || d->enc == T_16BE)) { u[m++] = 0xd800 + ((c - 0x10000) >> 10); u[m++] = 0xdc00 + ((c - 0x10000) & 0x3ff); } else u[m++] = c;
		for (int j = 0; j < m; j++) {
			if (d->enc == T_16LE) { o[k++] = u[j]; o[k++] = u[j] >> 8; }
			else if (d->enc == T_16BE) { o[k++] = u[j] >> 8; o[k++] = u[j]; }
			else if (d->enc == T_1252 && u[j] >= 0x80) {
				int h = u[j] >= 0xa0 && u[j] < 0x100 ? (int)u[j] : -1;
				for (int q = 0; q < 32 && h < 0; q++) if (hi1252[q] == u[j]) h = 0x80 + q;
				if (h < 0) { free(o); d->enc = T_UTF8; return from_utf8(s, n, out); } // lettre inconnue de cet encodage
				o[k++] = h;
			} else if (u[j] < 0x80) o[k++] = u[j]; else k += utf8_put(o + k, u[j]);
		}
	}
	*out = k;
	return o;
}
static bool dirty(const Doc *t) { return t->hpos != t->saved || t->fmt; }
static void say(bool bad, const char *fmt, const char *a) { note_bad = bad; snprintf(note, sizeof note, fmt, a); }
static bool room(size_t n) {
	if (n <= d->cap) return true;
	size_t c = n * 3 / 2 + 4096;
	char *b = realloc(d->buf, c);
	if (!b) return false;
	d->buf = b; d->cap = c;
	return true;
}
// --- coloration : etat 0 code, 1 commentaire /* */, 2 et 3 chaines Python triples -------------
static const char *const kw[] = {
	[L_C] = " auto break case char const continue default do double else enum extern float for goto if inline int long register return short signed sizeof static struct switch typedef union unsigned void volatile while bool true false NULL size_t ssize_t uint8_t uint16_t uint32_t uint64_t int8_t int16_t int32_t int64_t class public private protected template namespace new delete this fn let mut pub use impl func var package import function ",
	[L_PY] = " and as assert async await break class continue def del elif else except finally for from global if import in is lambda nonlocal not or pass raise return try while with yield True False None self print range len ",
	[L_SH] = " if then else elif fi for while do done case esac in function return local export readonly shift break continue exit echo printf read cd test set unset trap source "};
// Lit un element a partir de i ; rend sa longueur et sa couleur (0 texte, 1 mot-cle, 2 commentaire, 3 chaine, 4 directive).
static size_t token(const char *s, size_t i, size_t e, int *state, int *color) {
	size_t j = i;
	*color = 0;
	if (*state == 1) {
		*color = 2;
		while (j < e && !(s[j] == '*' && j + 1 < e && s[j + 1] == '/')) j++;
		if (j < e) { j += 2; *state = 0; }
		return j - i;
	}
	if (*state >= 2) {
		char q = *state == 2 ? '"' : '\'';
		*color = 3;
		while (j < e && !(j + 2 < e && s[j] == q && s[j + 1] == q && s[j + 2] == q)) j++;
		if (j < e) { j += 3; *state = 0; }
		return j - i;
	}
	char c = s[i], c2 = i + 1 < e ? s[i + 1] : 0;
	if (d->lang == L_C && c == '/' && c2 == '*') { *state = 1; *color = 2; return 2; }
	if ((d->lang == L_C && c == '/' && c2 == '/') || (d->lang >= L_PY && c == '#' && (!i || isspace((unsigned char)s[i - 1])))) { *color = 2; return e - i; }
	if (d->lang == L_PY && (c == '"' || c == '\'') && c2 == c && i + 2 < e && s[i + 2] == c) { *state = c == '"' ? 2 : 3; *color = 3; return 3; }
	if (d->lang && (c == '"' || c == '\'')) {
		for (j = i + 1; j < e && s[j] != c; j++) if (s[j] == '\\') j++;
		*color = 3;
		return (j < e ? j + 1 : e) - i;
	}
	if (d->lang == L_C && c == '#') { while (++j < e && (isalpha((unsigned char)s[j]) || s[j] == ' ') && !(s[j] == ' ' && j > i + 2)); *color = 4; return j - i; }
	if (isalpha((unsigned char)c) || c == '_') {
		while (j < e && (isalnum((unsigned char)s[j]) || s[j] == '_')) j++;
		if (d->lang && j - i < 16) {
			char w[20];
			snprintf(w, sizeof w, " %.*s ", (int)(j - i), s + i);
			if (strstr(kw[d->lang], w)) *color = 1;
		}
		return j - i;
	}
	return 1;
}
// --- lignes du texte et lignes a l'ecran ---------------------------------------------
// On avance par caractere affiche (emoji compose, lettre et accents). Le texte n'est pas termine par un zero :
// les suites sont lues dans une petite copie.
static size_t window(char t[64], size_t a) {
	size_t n = a < d->len ? d->len - a : 0;
	n = n < 63 ? n : 63;
	if (n) memcpy(t, d->buf + a, n);
	t[n] = 0;
	return n;
}
static size_t next(size_t p) {
	size_t q = p;
	if (q < d->len) q++;
	while (q < d->len && (d->buf[q] & 0xc0) == 0x80) q++;
	if (q < d->len && (unsigned char)d->buf[q] >= 0xcc && d->buf[p] != '\n') {
		char t[64];
		window(t, p);
		size_t c = cluster_next(t) - t;
		if (c) return p + c;
	}
	return q;
}
static size_t prev(size_t p) {
	size_t q = p;
	if (q) q--;
	while (q && (d->buf[q] & 0xc0) == 0x80) q--;
	if (q && (unsigned char)d->buf[q] >= 0x80) {
		char t[64];
		size_t a = p > 63 ? p - 63 : 0;
		while (a < q && (d->buf[a] & 0xc0) == 0x80) a++;
		window(t, a);
		return a + cluster_prev(t, p - a);
	}
	return q;
}
static int width(size_t p) { // colonnes du caractere en p
	if ((unsigned char)d->buf[p] < 0x80 && (p + 1 >= d->len || (unsigned char)d->buf[p + 1] < 0xc0)) return 1;
	char t[64];
	window(t, p);
	return cluster_cols(t);
}
static bool add_row(size_t a, size_t z, int line) {
	if (d->nr == d->rcap) {
		int c = d->rcap ? d->rcap * 2 : 1024;
		Row *r = realloc(d->rows, c * sizeof *r);
		if (!r) return false;
		d->rows = r; d->rcap = c;
	}
	d->rows[d->nr++] = (Row){a, z, line};
	return true;
}
static void rewrap(void) { // coupe aux espaces, sinon dans le mot
	int w = d->wrapped;
	d->nr = 0;
	for (int l = 0; l < d->nl; l++) {
		size_t a = d->ls[l], e = l + 1 < d->nl ? d->ls[l + 1] - 1 : d->len;
		if (w) {
			size_t p = a, cut = 0;
			for (int c = 0; p < e;) {
				int step = d->buf[p] == '\t' ? 4 - c % 4 : width(p);
				if (c + step > w && c && d->buf[p] != ' ') {
					size_t z = cut > a ? cut : p;
					if (!add_row(a, z, l)) return;
					a = p = z; cut = 0; c = 0;
					continue;
				}
				c += step;
				bool sp = d->buf[p] == ' ' || d->buf[p] == '\t';
				p = next(p);
				if (sp) cut = p;
			}
		}
		if (!add_row(a, e, l)) return;
	}
}
static void reindex(void) {
	int state = 0, color;
	size_t p = 0;
	for (d->nl = 0;; d->nl++) {
		if (d->nl == d->lcap) {
			int c = d->lcap ? d->lcap * 2 : 256;
			size_t *a = realloc(d->ls, c * sizeof *a);
			if (a) d->ls = a;
			unsigned char *b = realloc(d->lst, c);
			if (b) d->lst = b;
			if (!a || !b) return;
			d->lcap = c;
		}
		d->ls[d->nl] = p; d->lst[d->nl] = state;
		const char *e = d->buf ? memchr(d->buf + p, '\n', d->len - p) : NULL;
		size_t end = e ? (size_t)(e - d->buf) : d->len;
		if (d->len < 1 << 20 && (d->lang == L_C || d->lang == L_PY)) // commentaires sur plusieurs lignes
			for (size_t i = p; i < end;) i += token(d->buf, i, end, &state, &color);
		if (!e) break;
		p = end + 1;
	}
	d->nl++;
	rewrap();
}
static void detect(void) {
	const char *x = strrchr(d->path, '.');
	static const struct { const char *e; int l; } t[] = {{".c", L_C}, {".h", L_C}, {".cpp", L_C}, {".hpp", L_C}, {".cc", L_C}, {".js", L_C}, {".ts", L_C}, {".java", L_C}, {".rs", L_C}, {".go", L_C},
		{".py", L_PY}, {".sh", L_SH}, {".bash", L_SH}, {".conf", L_SH}, {".toml", L_SH}, {".yml", L_SH}, {".yaml", L_SH}};
	d->lang = L_TEXT;
	for (size_t i = 0; x && i < sizeof t / sizeof *t; i++) if (!strcasecmp(x, t[i].e)) d->lang = t[i].l;
	const char *b = base(d->path);
	if (!strcmp(b, "Makefile") || !strcmp(b, "Containerfile") || !strcmp(b, "Dockerfile")) d->lang = L_SH;
	if (d->len > 2 && !memcmp(d->buf, "#!", 2)) {
		char first[80];
		snprintf(first, sizeof first, "%.*s", (int)imin(d->len, 79), d->buf);
		first[strcspn(first, "\n")] = 0;
		d->lang = strstr(first, "python") ? L_PY : strstr(first, "sh") ? L_SH : d->lang;
	}
}

// --- onglets ----------------------------------------------------------------------------
static void op_free(Op *o) { d->hmem -= o->nd + o->ni; free(o->d); free(o->i); }
static void clear_text(void) { // vide l'onglet courant, sans le fermer
	while (d->nh) op_free(&d->hist[--d->nh]);
	d->len = d->cur = d->anchor = 0; d->hpos = d->saved = d->left = d->scroll = 0;
	d->path[0] = d->loaded[0] = 0; d->lang = L_TEXT;
	d->ondisk = d->stale = d->fmt = false; d->enc = T_UTF8; d->crlf = true;
	d->ver++;
	if (room(1)) reindex();
}
static void session_path(char *p, size_t n, const char *name) {
	const char *dir = getenv("BUREAU_NOTES");
	if (!dir) dir = access("/data", W_OK) ? "/tmp/beretos-bloc-notes" : "/data/beretos/bloc-notes";
	if (!name) snprintf(p, n, "%s", dir); else snprintf(p, n, "%s/%s", dir, name);
}
static void drop_copy(int sid) {
	char name[16], p[PATH_MAX];
	snprintf(name, sizeof name, "t%d", sid);
	session_path(p, sizeof p, name);
	unlink(p);
}
static bool tab_add(void) {
	if (ntab == TABS) { toast(I_EDIT, "Trop d'onglets", "Fermez-en un d'abord."); return false; }
	Doc *t = calloc(1, sizeof *t);
	if (!t) return false;
	t->sid = next_sid++;
	t->wrapped = ntab && wrap ? d->wrapped : 0;
	tab[ntab] = t; act = ntab++; d = t;
	clear_text();
	d->ver = d->kept = 0;
	bar = B_NONE; note[0] = 0; d->follow = true;
	return true;
}
static void tab_free(int i) {
	Doc *keep = d;
	d = tab[i];
	while (d->nh) op_free(&d->hist[--d->nh]);
	free(d->buf); free(d->ls); free(d->lst); free(d->rows); free(d->hist); free(d);
	memmove(tab + i, tab + i + 1, (--ntab - i) * sizeof *tab);
	d = keep;
}
static void show(int i) {
	act = iclamp(i, 0, ntab - 1); d = tab[act];
	note[0] = 0; d->follow = true;
}

// --- reprise : les textes non enregistres survivent a la fermeture et a l'arret -------------------
static bool keep_now(void) {
	char p[PATH_MAX], name[16];
	session_path(p, sizeof p, NULL);
	if (!strncmp(p, "/data/beretos/", 14)) mkdir("/data/beretos", 0755); // premier lancement
	mkdir(p, 0700);
	bool ok = true;
	size_t cap = 4096 + (size_t)ntab * (PATH_MAX + 200), n = 0;
	char *index = malloc(cap);
	if (!index) return false;
	n += snprintf(index, cap, "bloc-notes 1 %d %d %d %d %d\n", zoom, wrap, status, act, next_sid);
	for (int i = 0; i < ntab; i++) {
		Doc *t = tab[i];
		bool edited = dirty(t);
		if (!edited && !t->path[0]) continue;
		snprintf(name, sizeof name, "t%d", t->sid);
		if (edited && t->ver != t->kept) {
			session_path(p, sizeof p, name);
			if (write_atomic(p, t->buf, t->len)) t->kept = t->ver; else ok = false;
		} else if (!edited) { drop_copy(t->sid); t->kept = t->ver - 1; }
		n += snprintf(index + n, cap - n, "%d %d %d %d %zu %d %d %llu %llu %lld %lld %ld\t%s\n", t->sid, edited, t->enc, t->crlf, t->cur, t->scroll, t->ondisk && !strcmp(t->path, t->loaded),
			(unsigned long long)t->disk.st_dev, (unsigned long long)t->disk.st_ino, (long long)t->disk.st_size, (long long)t->disk.st_mtim.tv_sec, (long)t->disk.st_mtim.tv_nsec, t->path);
	}
	session_path(p, sizeof p, "session");
	if (!write_atomic(p, index, n)) ok = false;
	free(index);
	kept_at = now(); pending_keep = false; lost = !ok;
	return ok;
}
// Apres chaque modification : tout de suite si c'est petit, au plus une fois par seconde sinon.
static void keep_soon(void) {
	size_t total = 0;
	for (int i = 0; i < ntab; i++) total += dirty(tab[i]) ? tab[i]->len : 0;
	if (total < 256 << 10 || now() - kept_at > 2) keep_now(); else pending_keep = true;
}
void editor_flush(void) { if (ntab) keep_now(); }
static bool load_into(const char *p);
static void restore(void) {
	char p[PATH_MAX], line[PATH_MAX + 256];
	session_path(p, sizeof p, "session");
	FILE *f = fopen(p, "re");
	if (!f) return;
	int z = 100, w = 1, s = 1, a = 0, ns = 1;
	if (!fgets(line, sizeof line, f) || sscanf(line, "bloc-notes 1 %d %d %d %d %d", &z, &w, &s, &a, &ns) != 5) { fclose(f); return; }
	zoom = iclamp(z, 10, 500); wrap = w; status = s;
	int want = 0;
	while (ntab < TABS && fgets(line, sizeof line, f)) {
		int sid, edited, enc, crlf, scroll, ondisk;
		size_t cur;
		unsigned long long dev, ino;
		long long size, sec;
		long nsec;
		char *path = strchr(line, '\t');
		if (!path || sscanf(line, "%d %d %d %d %zu %d %d %llu %llu %lld %lld %ld", &sid, &edited, &enc, &crlf, &cur, &scroll, &ondisk, &dev, &ino, &size, &sec, &nsec) != 12) continue;
		*path++ = 0;
		path[strcspn(path, "\n")] = 0;
		if (!tab_add()) break;
		d->sid = sid;
		if (sid >= ns) ns = sid + 1;
		if (edited) {
			char name[16];
			snprintf(name, sizeof name, "t%d", sid);
			session_path(p, sizeof p, name);
			int fd = open(p, O_RDONLY | O_CLOEXEC);
			ssize_t k = 0;
			while (fd >= 0 && d->len < MAX && room(d->len + 65536) && (k = read(fd, d->buf + d->len, imin(d->cap - d->len, MAX - d->len))) > 0) d->len += k;
			if (fd >= 0) close(fd);
			if (fd < 0 || k < 0) { tab_free(act); d = ntab ? tab[act = ntab - 1] : NULL; continue; }
			d->enc = enc; d->crlf = crlf; d->saved = -1; d->kept = d->ver;
			snprintf(d->path, sizeof d->path, "%s", path);
			if (ondisk) {
				d->ondisk = true; strcpy(d->loaded, d->path);
				d->disk.st_dev = dev; d->disk.st_ino = ino; d->disk.st_size = size; d->disk.st_mtim.tv_sec = sec; d->disk.st_mtim.tv_nsec = nsec;
			}
			detect();
		} else {
			struct stat st;
			if (stat(path, &st) || !S_ISREG(st.st_mode)) { tab_free(act); d = ntab ? tab[act = ntab - 1] : NULL; continue; }
			if (!load_into(path)) { tab_free(act); d = ntab ? tab[act = ntab - 1] : NULL; continue; }
		}
		d->cur = d->anchor = cur < d->len ? cur : d->len;
		d->scroll = scroll; d->follow = false;
		reindex();
		if (ntab - 1 == a) want = a;
	}
	next_sid = ns;
	fclose(f);
	if (ntab) { show(want); d->follow = false; }
}

// --- modifications ------------------------------------------------------------------
static void patch_buf(size_t pos, size_t nd, const char *s, size_t ni) {
	memmove(d->buf + pos + ni, d->buf + pos + nd, d->len - pos - nd);
	if (ni) memcpy(d->buf + pos, s, ni);
	d->len += ni - nd;
}
static char *dup_n(const char *s, size_t n) { char *c = malloc(n + 1); if (c && n) memcpy(c, s, n); return c; }
// Toute modification passe ici. group : 1 frappe, 2 effacement ; les suites sont annulees d'un coup.
static bool edit(size_t pos, size_t nd, const char *s, size_t ni, int group) {
	if (!nd && !ni) return true;
	if (d->len - nd + ni > MAX || !room(d->len - nd + ni + 1)) { say(true, "%s", "Limite de 8 Mo atteinte."); return false; }
	while (d->nh > d->hpos) op_free(&d->hist[--d->nh]);
	if (d->saved > d->hpos) d->saved = -1;
	Op *p = d->nh && d->saved != d->hpos ? &d->hist[d->nh - 1] : NULL;
	if (p && group == 1 && p->group == 1 && !nd && pos == p->pos + p->ni && *s != '\n' && *s != ' ') {
		char *t = realloc(p->i, p->ni + ni);
		if (!t) return false;
		memcpy(t + p->ni, s, ni); p->i = t; p->ni += ni; d->hmem += ni;
	} else if (p && group == 2 && p->group == 2 && !ni && !p->ni && (pos + nd == p->pos || pos == p->pos)) {
		char *t = malloc(p->nd + nd);
		if (!t) return false;
		bool before = pos != p->pos;
		memcpy(t, before ? d->buf + pos : p->d, before ? nd : p->nd);
		memcpy(t + (before ? nd : p->nd), before ? p->d : d->buf + pos, before ? p->nd : nd);
		free(p->d); p->d = t; p->nd += nd; p->pos = pos; d->hmem += nd;
	} else {
		if (d->nh == d->hcap) { Op *t = realloc(d->hist, (d->hcap + 128) * sizeof *t); if (!t) return false; d->hist = t; d->hcap += 128; }
		d->hist[d->nh] = (Op){pos, nd, ni, d->cur, d->anchor, dup_n(d->buf + pos, nd), dup_n(s, ni), group};
		if (!d->hist[d->nh].d || !d->hist[d->nh].i) { free(d->hist[d->nh].d); free(d->hist[d->nh].i); return false; }
		d->hmem += nd + ni;
		d->nh++; d->hpos++;
	}
	while (d->hmem > HMEM && d->nh > 1) { op_free(&d->hist[0]); memmove(d->hist, d->hist + 1, --d->nh * sizeof *d->hist); d->hpos--; d->saved = d->saved > 0 ? d->saved - 1 : -1; }
	patch_buf(pos, nd, s, ni);
	d->cur = d->anchor = pos + ni;
	d->follow = true; note[0] = 0; d->ver++;
	reindex();
	return true;
}
static void seal(void) { if (d->hpos && d->hpos == d->nh) d->hist[d->hpos - 1].group = 0; } // la frappe suivante est a part
static void history(int way) {
	if (way < 0 ? !d->hpos : d->hpos == d->nh) return;
	Op *o = &d->hist[way < 0 ? --d->hpos : d->hpos++];
	if (!room(d->len + o->nd + o->ni + 1)) return;
	if (way < 0) { patch_buf(o->pos, o->ni, o->d, o->nd); d->cur = o->cur; d->anchor = o->anchor; }
	else { patch_buf(o->pos, o->nd, o->i, o->ni); d->cur = d->anchor = o->pos + o->ni; }
	o->group = 0;
	d->follow = true; note[0] = 0; d->ver++;
	reindex();
}
static size_t sel_a(void) { return d->cur < d->anchor ? d->cur : d->anchor; }
static size_t sel_z(void) { return d->cur < d->anchor ? d->anchor : d->cur; }
static void insert(const char *s, size_t n, int group) { edit(sel_a(), sel_z() - sel_a(), s, n, group); }
static void paste(void) { // les fins de ligne de Windows deviennent les notres
	const char *s = clip_get();
	char *c = malloc(strlen(s) + 1);
	size_t n = 0;
	if (!c) return;
	for (; *s; s++) if (!(s[0] == '\r' && s[1] == '\n')) c[n++] = *s;
	insert(c, n, 0);
	free(c);
}

// --- fichier ----------------------------------------------------------------------------
static bool changed(const struct stat *s) { // un autre programme est passe par la
	return s->st_ino != d->disk.st_ino || s->st_dev != d->disk.st_dev || s->st_size != d->disk.st_size || s->st_mtim.tv_sec != d->disk.st_mtim.tv_sec || s->st_mtim.tv_nsec != d->disk.st_mtim.tv_nsec;
}
// Lit un fichier dans l'onglet courant. En cas d'echec, l'onglet n'est pas touche : jamais de texte tronque.
static bool load_into(const char *p) {
	char copy[PATH_MAX];
	snprintf(copy, sizeof copy, "%s", p);
	int fd = open(copy, O_RDONLY | O_NONBLOCK | O_CLOEXEC); // un tube nomme ne bloque pas l'interface
	struct stat s;
	const char *why = fd < 0 && errno != ENOENT ? "La lecture a échoué." : NULL; // illisible : surtout pas un texte vide
	if (fd >= 0 && (fstat(fd, &s) || !S_ISREG(s.st_mode) || s.st_size > MAX)) why = "Le Bloc-notes ouvre les fichiers jusqu'à 8 Mo.";
	char *raw = NULL;
	size_t n = 0, cap = 0;
	if (fd >= 0 && !why) {
		ssize_t k = 1;
		while (k > 0 && n <= MAX) { // jusqu'a la fin : /proc annonce une taille nulle
			if (n + 65536 > cap) { char *r = realloc(raw, cap = (n + 65536) * 2); if (!r) { why = "Mémoire insuffisante."; break; } raw = r; }
			k = read(fd, raw + n, imin(cap - n, MAX + 1 - n));
			if (k > 0) n += k;
		}
		if (!why && (k < 0 || n > MAX)) why = n > MAX ? "Le Bloc-notes ouvre les fichiers jusqu'à 8 Mo." : "La lecture a échoué.";
	}
	if (fd >= 0) close(fd);
	char *t = NULL;
	size_t k2 = 0;
	int enc = d->enc;
	bool crlf = d->crlf;
	if (!why && n) {
		if (!(t = to_utf8((const unsigned char *)raw, n, &k2))) why = "Mémoire insuffisante.";
	}
	if (!why && !room(k2 + 1)) why = "Mémoire insuffisante.";
	free(raw);
	if (why) { free(t); d->enc = enc; d->crlf = crlf; toast(I_EDIT, "Fichier non ouvert", why); return false; }
	int new_enc = n ? d->enc : T_UTF8;
	bool new_crlf = n ? d->crlf : true;
	clear_text();
	d->enc = new_enc; d->crlf = new_crlf;
	if (k2) memcpy(d->buf, t, k2);
	d->len = k2;
	free(t);
	if (fd >= 0) { d->disk = s; d->ondisk = true; }
	strcpy(d->path, copy);
	strcpy(d->loaded, copy);
	detect();
	reindex();
	d->follow = true;
	return true;
}
static void open_path(const char *p) { // dans son onglet s'il y est deja, sinon dans un nouveau
	for (int i = 0; i < ntab; i++) if (!strcmp(tab[i]->path, p)) { show(i); return; }
	bool blank = d && !d->path[0] && !d->len && !d->nh && !dirty(d);
	if (!blank && !tab_add()) return;
	if (!load_into(p) && !blank && ntab > 1) { tab_free(act); show(ntab - 1); }
}
void editor_open(const char *p) {
	wm_launch(&app_editeur);
	if (!ntab) return;
	ask.on = false; pick_close(&pick); menu.on = false; shut_after = -1;
	open_path(p);
	keep_soon();
	wm_damage_app(&app_editeur);
}
static void close_tab(Win *w, int i) { // sans question : elle est deja posee
	drop_copy(tab[i]->sid);
	tab_free(i);
	shut_after = -1;
	if (!ntab) { // le dernier onglet ferme la fenetre, comme sous Windows
		keep_now();
		d = NULL;
		wm_close(w);
		return;
	}
	show(act > i || act >= ntab ? imax(0, act - 1) : act);
	keep_now();
}
static void ask_save_as(void) {
	char name[PATH_MAX];
	if (d->path[0]) snprintf(name, sizeof name, "%s", d->path);
	else { // le debut du texte sert de nom propose
		size_t n = 0;
		for (size_t i = 0; i < d->len && d->buf[i] != '\n' && n < 40; i++) if (!strchr("/\\:*?\"<>|\t\r", d->buf[i])) name[n++] = d->buf[i];
		while (n && (name[n - 1] == ' ' || name[n - 1] == '.' || (name[n - 1] & 0xc0) == 0x80)) n--;
		while (n && (name[n - 1] & 0x80)) n--;
		snprintf(name + n, sizeof name - n, "%s", n ? ".txt" : "sans-titre.txt");
	}
	pick_saving = true;
	pick_open(&pick, true, name, NULL);
}
static void save(Win *w, bool force) {
	struct stat s;
	if (d->path[0] != '/') { ask_save_as(); return; }
	bool old = !stat(d->path, &s), same = !strcmp(d->path, d->loaded);
	if (old && S_ISREG(s.st_mode) && !force && (!same || !d->ondisk || changed(&s))) { // ne rien ecraser sans le dire
		if (same && d->ondisk) {
			ask_open(&ask, ASK_CHANGED, "Le fichier a changé sur le disque", "Un autre programme l'a modifié depuis son ouverture.", "Remplacer", true);
			ask.alt = "Recharger";
		} else ask_open(&ask, ASK_EXISTS, "Remplacer le fichier ?", "Un fichier porte déjà ce nom.", "Remplacer", true);
		return;
	}
	size_t size;
	char *data = from_utf8(d->buf, d->len, &size);
	errno = 0;
	bool ok = data && write_atomic(d->path, data, size);
	int e = errno;
	free(data);
	if (!ok || stat(d->path, &d->disk)) {
		say(true, "Enregistrement impossible : %s", e == ENOSPC ? "disque plein" : e ? strerror(e) : "choisissez un autre nom");
		toast(I_EDIT, "Enregistrement impossible", "Le texte reste dans l'onglet.");
		shut_after = -1;
		return;
	}
	d->ondisk = true; d->stale = d->fmt = false; strcpy(d->loaded, d->path);
	d->saved = d->hpos;
	seal();
	say(false, "%s", "Enregistré");
	detect(); reindex();
	drop_copy(d->sid);
	if (shut_after >= 0) close_tab(w, shut_after); else keep_now();
}
static void ask_close(Win *w, int i) {
	if (!dirty(tab[i])) { close_tab(w, i); return; }
	show(i);
	char b[400];
	snprintf(b, sizeof b, "Voulez-vous enregistrer les modifications de\n« %.200s » ?", d->path[0] ? base(d->path) : "Sans titre");
	shut_after = i;
	ask_open(&ask, ASK_CLOSE, "Bloc-notes", b, "Enregistrer", false);
	ask.alt = "Ne pas enregistrer";
}
static void answer(Win *w, int code, int kind) {
	if (code == A_NONE) return;
	if (kind == ASK_CHANGED || kind == ASK_EXISTS) {
		if (code == A_OK) save(w, true);
		else {
			shut_after = -1;
			if (code == A_ALT) { char p[PATH_MAX]; strcpy(p, d->path); load_into(p); }
			else if (kind == ASK_EXISTS) ask_save_as();
		}
		return;
	}
	if (code == A_ALT) close_tab(w, shut_after);
	else if (code == A_OK) save(w, false);
	else shut_after = -1;
}
static void picked(Win *w, int r) {
	if (r < 0) { shut_after = -1; return; }
	if (r != 1) return;
	if (!pick_saving) { open_path(pick.path); keep_soon(); return; }
	bool fresh = !d->path[0];
	snprintf(d->path, sizeof d->path, "%s", pick.path);
	detect();
	if (fresh && d->lang != L_TEXT) d->crlf = false; // un script neuf garde les fins de ligne de Linux
	save(w, true);
}

// --- positions ---------------------------------------------------------------------------
static int line_of(size_t p) {
	int a = 0, b = d->nl - 1;
	while (a < b) { int m = (a + b + 1) / 2; if (d->ls[m] <= p) a = m; else b = m - 1; }
	return a;
}
static int row_of(size_t p) {
	int a = 0, b = d->nr - 1;
	while (a < b) { int m = (a + b + 1) / 2; if (d->rows[m].a <= p) a = m; else b = m - 1; }
	return a;
}
static size_t bol(size_t p) { return d->ls[line_of(p)]; }
static size_t line_end(int l) { return l + 1 < d->nl ? d->ls[l + 1] - 1 : d->len; }
static bool word(size_t p) { unsigned char c = d->buf[p]; return isalnum(c) || c == '_' || c >= 0x80; }
static size_t word_left(size_t p) { while (p && !word(p - 1)) p--; while (p && word(p - 1)) p--; return p; }
static size_t word_right(size_t p) { while (p < d->len && !word(p)) p++; while (p < d->len && word(p)) p++; return p; }
static int col(size_t from, size_t to) { // tabulation : 4 colonnes
	int c = 0;
	for (size_t p = from; p < to; p = next(p)) c += d->buf[p] == '\t' ? 4 - c % 4 : width(p);
	return c;
}
static size_t at_col(int r, int c) {
	size_t p = d->rows[r].a, e = d->rows[r].z;
	int k = 0;
	while (p < e) { k += d->buf[p] == '\t' ? 4 - k % 4 : width(p); if (k > c) break; p = next(p); }
	if (p == e && r + 1 < d->nr && d->rows[r + 1].a == e && p > d->rows[r].a) p = prev(p); // coupure : rester sur la ligne
	return p;
}
static size_t row_end(int r) { return r + 1 < d->nr && d->rows[r + 1].a == d->rows[r].z && d->rows[r].z > d->rows[r].a ? prev(d->rows[r].z) : d->rows[r].z; }
static size_t vertical(int way) {
	int r = row_of(d->cur), to = iclamp(r + way, 0, d->nr - 1);
	if (way < 0 && !r) return 0;
	if (way > 0 && r == d->nr - 1) return d->len;
	return at_col(to, col(d->rows[r].a, d->cur));
}

// --- recherche -----------------------------------------------------------------------------
static bool match(size_t p) {
	size_t k = strlen(find);
	return k && p + k <= d->len && !(mcase ? strncmp(d->buf + p, find, k) : strncasecmp(d->buf + p, find, k));
}
static void search(int way, bool from_here) {
	size_t k = strlen(find);
	if (!k || k > d->len) { if (k) say(true, "%s", "Introuvable."); return; }
	size_t p = way > 0 ? (from_here ? sel_a() : sel_z()) : sel_a();
	for (size_t i = 0; i <= d->len; i++) {
		if (way < 0) p = p ? p - 1 : d->len - 1;
		else if (p >= d->len) p = 0;
		if (match(p)) { d->anchor = p; d->cur = p + k; d->follow = true; note[0] = 0; return; }
		if (way > 0) p++;
	}
	say(true, "%s", "Introuvable.");
}
static void replace_one(void) {
	if (sel_z() - sel_a() == strlen(find) && match(sel_a())) insert(repl, strlen(repl), 0);
	search(1, false);
}
static void replace_all(void) {
	size_t k = strlen(find), r = strlen(repl), first = 0, last = 0, count = 0;
	if (!k) return;
	for (size_t p = 0; p + k <= d->len;) if (match(p)) { if (!count++) first = p; last = p + k; p += k; } else p++;
	if (!count) { say(true, "%s", "Introuvable."); return; }
	size_t nn = last - first - count * k + count * r, o = 0;
	char *out = malloc(nn + 1);
	if (!out) return;
	for (size_t p = first; p < last;) if (match(p)) { memcpy(out + o, repl, r); o += r; p += k; } else out[o++] = d->buf[p++];
	if (edit(first, last - first, out, o, 0)) { char t[64]; snprintf(t, sizeof t, "%zu remplacement%s", count, count > 1 ? "s" : ""); say(false, "%s", t); }
	free(out);
}
static void open_bar(int mode) {
	bar = mode; barf = 0; note[0] = 0;
	if (mode != B_GOTO && sel_z() > sel_a() && sel_z() - sel_a() < sizeof find && !memchr(d->buf + sel_a(), '\n', sel_z() - sel_a()))
		snprintf(find, sizeof find, "%.*s", (int)(sel_z() - sel_a()), d->buf + sel_a());
	if (mode == B_GOTO) snprintf(num, sizeof num, "%d", line_of(d->cur) + 1);
	ui_field_select(mode == B_GOTO ? num : find, -1); // la premiere frappe remplace
}
static void go_line(void) {
	int l = atoi(num);
	if (l < 1 || l > d->nl) { say(true, "%s", "Ce numéro de ligne dépasse le nombre de lignes."); return; }
	d->cur = d->anchor = d->ls[l - 1]; d->follow = true; bar = B_NONE; note[0] = 0;
}
static void indent(bool back) { // Tab sur une selection de plusieurs lignes
	size_t a = bol(sel_a()), z = sel_z();
	int last = line_of(z > a && d->buf[z - 1] == '\n' ? z - 1 : z);
	z = line_end(last);
	char *out = malloc(z - a + (size_t)(last - line_of(a) + 1) + 1);
	if (!out) return;
	size_t o = 0;
	for (size_t p = a; p <= z; p++) {
		if (p == a || d->buf[p - 1] == '\n') {
			if (!back) { if (p < z && d->buf[p] != '\n') out[o++] = '\t'; }
			else if (p < z && d->buf[p] == '\t') continue;
			else { int s = 0; while (s < 4 && p < z && d->buf[p] == ' ') p++, s++; }
		}
		if (p < z) out[o++] = d->buf[p];
	}
	if (edit(a, z - a, out, o, 0)) { d->anchor = a; d->cur = a + o; }
	free(out);
}
static void set_zoom(int z) { zoom = iclamp(z, 10, 500); if (d) d->follow = true; }
static void command(Win *w, int c) {
	size_t a = sel_a(), z = sel_z();
	switch (c) {
	case E_UNDO: history(-1); break;
	case E_REDO: history(1); break;
	case E_CUT: if (z > a) { clip_set(d->buf + a, z - a); insert("", 0, 0); } break;
	case E_COPY: if (z > a) clip_set(d->buf + a, z - a); break;
	case E_PASTE: paste(); break;
	case E_DEL: if (z > a) insert("", 0, 0); else edit(a, next(a) - a, "", 0, 0); break;
	case E_ALL: d->anchor = 0; d->cur = d->len; break;
	case E_FIND: open_bar(B_FIND); break;
	case E_NEXT: if (find[0]) search(1, false); else open_bar(B_FIND); break;
	case E_PREV: if (find[0]) search(-1, false); else open_bar(B_FIND); break;
	case E_REPLACE: open_bar(B_REPLACE); break;
	case E_GOTO: open_bar(B_GOTO); break;
	case E_DATE: {
		char s[40];
		time_t t = time(NULL);
		insert(s, strftime(s, sizeof s, "%H:%M %d/%m/%Y", localtime(&t)), 0);
		break;
	}
	case F_NEW: tab_add(); break;
	case F_OPEN: pick_saving = false; pick_open(&pick, false, d->path[0] ? d->path : NULL, NULL); if (d->path[0]) { pick.name[0] = 0; } break;
	case F_SAVE: save(w, false); break;
	case F_SAVEAS: ask_save_as(); break;
	case F_SAVEALL: {
		int back = act;
		for (int i = 0; i < ntab && !ask.on && !pick.on; i++) if (dirty(tab[i])) { show(i); save(w, false); }
		if (!ask.on && !pick.on) show(back);
		break;
	}
	case F_CLOSE: ask_close(w, act); break;
	case F_QUIT: wm_request_close(w); break;
	case V_IN: set_zoom(zoom + 10); break;
	case V_OUT: set_zoom(zoom - 10); break;
	case V_RESET: set_zoom(100); break;
	case V_STATUS: status = !status; break;
	case V_WRAP: wrap = !wrap; d->left = 0; d->follow = true; break;
	case S_CRLF: case S_LF: if (d->crlf != (c == S_CRLF)) { d->crlf = c == S_CRLF; d->fmt = true; } break;
	default: if (c >= S_ENC && c < S_ENC + 5 && d->enc != c - S_ENC) { d->enc = c - S_ENC; d->fmt = true; }
	}
}
static void open_menu(Win *w, int which, int x, int y) {
	bool sel = sel_z() > sel_a();
	menu_open(&menu, x, y);
	if (which == 0) {
		menu_add(&menu, "Nouvel onglet\tCtrl+N", F_NEW, ntab < TABS);
		menu_add(&menu, "Ouvrir…\tCtrl+O", F_OPEN, true);
		menu_add(&menu, "Enregistrer\tCtrl+S", F_SAVE, true);
		menu_add(&menu, "Enregistrer sous…\tCtrl+Maj+S", F_SAVEAS, true);
		menu_add(&menu, "Enregistrer tout\tCtrl+Alt+S", F_SAVEALL, true);
		menu_add(&menu, NULL, 0, false);
		menu_add(&menu, "Fermer l'onglet\tCtrl+W", F_CLOSE, true);
		menu_add(&menu, "Quitter", F_QUIT, true);
	} else if (which == 1) {
		menu_add(&menu, "Annuler\tCtrl+Z", E_UNDO, d->hpos > 0);
		menu_add(&menu, "Rétablir\tCtrl+Y", E_REDO, d->hpos < d->nh);
		menu_add(&menu, NULL, 0, false);
		menu_add(&menu, "Couper\tCtrl+X", E_CUT, sel);
		menu_add(&menu, "Copier\tCtrl+C", E_COPY, sel);
		menu_add(&menu, "Coller\tCtrl+V", E_PASTE, *clip_get());
		menu_add(&menu, "Supprimer\tSuppr", E_DEL, sel);
		menu_add(&menu, NULL, 0, false);
		menu_add(&menu, "Rechercher\tCtrl+F", E_FIND, d->len);
		menu_add(&menu, "Suivant\tF3", E_NEXT, d->len);
		menu_add(&menu, "Précédent\tMaj+F3", E_PREV, d->len);
		menu_add(&menu, "Remplacer\tCtrl+H", E_REPLACE, d->len);
		menu_add(&menu, "Atteindre\tCtrl+G", E_GOTO, true);
		menu_add(&menu, NULL, 0, false);
		menu_add(&menu, "Tout sélectionner\tCtrl+A", E_ALL, d->len);
		menu_add(&menu, "Heure et date\tF5", E_DATE, true);
	} else if (which == 2) {
		menu_add(&menu, "Zoom avant\tCtrl +", V_IN, zoom < 500);
		menu_add(&menu, "Zoom arrière\tCtrl -", V_OUT, zoom > 10);
		menu_add(&menu, "Zoom par défaut\tCtrl 0", V_RESET, true);
		menu_add(&menu, NULL, 0, false);
		menu_add(&menu, "Barre d'état", V_STATUS, true); menu_check(&menu, status);
		menu_add(&menu, "Retour à la ligne", V_WRAP, true); menu_check(&menu, wrap);
	} else if (which == 3) {
		static const char *const n[] = {"UTF-8", "UTF-8 avec BOM", "UTF-16 LE", "UTF-16 BE", "ANSI"};
		for (int i = 0; i < 5; i++) { menu_add(&menu, n[i], S_ENC + i, true); menu_select(&menu, i == d->enc); }
	} else if (which == 4) {
		menu_add(&menu, "Windows (CRLF)", S_CRLF, true); menu_select(&menu, d->crlf);
		menu_add(&menu, "Unix (LF)", S_LF, true); menu_select(&menu, !d->crlf);
	} else {
		menu_add(&menu, "Annuler", E_UNDO, d->hpos > 0);
		menu_add(&menu, "Couper", E_CUT, sel);
		menu_add(&menu, "Copier", E_COPY, sel);
		menu_add(&menu, "Coller", E_PASTE, *clip_get());
		menu_add(&menu, "Supprimer", E_DEL, sel);
		menu_add(&menu, NULL, 0, false);
		menu_add(&menu, "Tout sélectionner", E_ALL, d->len);
	}
	wm_damage(w->r);
}

// --- dessin ----------------------------------------------------------------------------
static int bar_h(void) { return bar == B_REPLACE ? 80 : bar ? 42 : 0; }
static Rect view_in(Rect r) { int top = STRIP + MBAR + bar_h(); return rect(r.x, r.y + top, r.w, imax(20, r.h - top - (status ? STAT : 0))); }
static Rect view(Win *w) { return view_in(wm_content(w)); }
static const char *title_of(const Doc *t, char *b, size_t n) {
	if (t->path[0]) return base(t->path);
	size_t k = 0;
	while (k < t->len && (t->buf[k] == ' ' || t->buf[k] == '\n' || t->buf[k] == '\t')) k++;
	size_t e = k;
	while (e < t->len && t->buf[e] != '\n' && e - k < 30) e++;
	while (e < t->len && (t->buf[e] & 0xc0) == 0x80) e++;
	if (e == k) return "Sans titre";
	snprintf(b, n, "%.*s", (int)(e - k), t->buf + k);
	return b;
}
static void draw_tabs(Rect r) {
	fill(rect(r.x, r.y, r.w, STRIP), T.panel);
	int tw = iclamp((r.w - 56) / imax(1, ntab), 40, 220), x = r.x + 8;
	for (int i = 0; i < ntab; i++, x += tw) {
		Rect b = rect(x, r.y + 4, tw - 2, STRIP - 4), c = rect(x + tw - 30, r.y + 8, 24, 24);
		bool h = ui_zone(b, Z_TAB, i);
		if (i == act) fill_round(b, 7, C_TL | C_TR, T.surface); else if (h) fill_round(b, 7, C_TL | C_TR, T.hover);
		char t[160];
		text(rect(b.x + 12, b.y, b.w - (tw > 70 ? 46 : 16), b.h), LEFT, F_REG, 13, i == act ? T.text : T.dim, title_of(tab[i], t, sizeof t));
		if (tw <= 70 && i != act) continue;
		bool hc = ui_zone(c, Z_SHUT, i);
		if (hc) fill_round(c, 4, C_ALL, T.hover);
		if (dirty(tab[i]) && !hc && !h) ellipse(c.x + 12, c.y + 12, 3.5f, 3.5f, T.text); // non enregistre
		else icon(I_CLOSE, c.x + 12, c.y + 12, 12, T.dim);
	}
	Rect p = rect(x + 4, r.y + 6, 30, 28);
	if (ui_zone(p, Z_NEW, 0)) fill_round(p, 5, C_ALL, T.hover);
	icon(I_ADD, p.x + 15, p.y + 14, 14, T.text);
}
static void draw_menubar(Rect r) {
	static const char *const n[] = {"Fichier", "Modification", "Affichage"};
	int x = r.x + 6, y = r.y + STRIP;
	for (int i = 0; i < 3; i++) {
		Rect b = rect(x, y + 3, text_w(F_REG, 14, n[i]) + 20, MBAR - 6);
		if (ui_zone(b, Z_MBAR, i)) fill_round(b, 4, C_ALL, T.hover);
		text(b, CENTER, F_REG, 14, T.text, n[i]);
		x += b.w + 2;
	}
	fill(rect(r.x, y + MBAR - 1, r.w, 1), T.line);
}
static void draw_bar(Rect r) {
	int y = r.y + STRIP + MBAR + 5, x = r.x + 44, fw = imax(90, imin(300, r.w - 400));
	if (bar == B_GOTO) {
		x = r.x + 12;
		text(rect(x, y, 110, BTN_H), LEFT, F_REG, 14, T.text, "Atteindre la ligne");
		ui_field(rect(x + 126, y, 120, BTN_H), "Numéro", num, true, Z_FIELD, 0);
		ui_button(x + 254, y, "Atteindre", B_NORMAL, true, Z_FNEXT, 0);
	} else {
		Rect ex = rect(r.x + 8, y, 30, BTN_H);
		if (ui_zone(ex, Z_EXPAND, 0)) fill_round(ex, 5, C_ALL, T.hover);
		icon(bar == B_REPLACE ? I_DOWN : I_RIGHT, ex.x + 15, ex.y + 16, 12, T.text);
		ui_field(rect(x, y, fw, BTN_H), "Rechercher", find, barf == 0, Z_FIELD, 0);
		x += fw + 8;
		x += ui_button(x, y, "Suivant", B_NORMAL, find[0], Z_FNEXT, 0) + 6;
		x += ui_button(x, y, "Précédent", B_GHOST, find[0], Z_FPREV, 0) + 6;
		Rect cs = rect(x, y, 36, BTN_H);
		bool h = ui_zone(cs, Z_CASE, 0);
		if (mcase || h) fill_round(cs, 5, C_ALL, mcase ? T.soft : T.hover);
		if (mcase) stroke_round(cs, 5, T.accent);
		text(cs, CENTER, F_BOLD, 14, T.text, "Aa"); // respecter la casse
		x += 44;
		int count = 0; // gros fichier : pas de decompte a chaque image
		for (size_t p = 0, k = strlen(find); d->len < 1 << 20 && k && p + k <= d->len && count < 1000; p++) count += match(p);
		char t[32];
		snprintf(t, sizeof t, count >= 1000 ? "999+" : "%d", count);
		if (find[0] && d->len < 1 << 20) text(rect(x, y, r.x + r.w - 46 - x, BTN_H), LEFT, F_REG, 13, count ? T.dim : T.danger, t);
		if (bar == B_REPLACE) {
			x = r.x + 44; y += 38;
			ui_field(rect(x, y, fw, BTN_H), "Remplacer par", repl, barf == 1, Z_FIELD, 1);
			x += fw + 8;
			x += ui_button(x, y, "Remplacer", B_NORMAL, find[0], Z_REPL, 0) + 6;
			ui_button(x, y, "Remplacer tout", B_GHOST, find[0], Z_REPLALL, 0);
		}
	}
	ui_icon_button(rect(r.x + r.w - 38, r.y + STRIP + MBAR + 6, 30, 30), I_CLOSE, true, Z_BARCLOSE, 0);
	fill(rect(r.x, r.y + STRIP + MBAR + bar_h() - 1, r.w, 1), T.line);
}
static void draw_status(Rect r) {
	int y = r.y + r.h - STAT, l = line_of(d->cur);
	fill(rect(r.x, y, r.w, STAT), T.surface);
	fill(rect(r.x, y, r.w, 1), T.line);
	char a[128];
	size_t chars = 0, picked_ = 0, sa = sel_a(), sz = sel_z();
	for (size_t i = 0; i < d->len; i++) if ((d->buf[i] & 0xc0) != 0x80) { chars++; picked_ += i >= sa && i < sz; }
	int k = snprintf(a, sizeof a, "Ln %d, Col %d   |   ", l + 1, col(d->ls[l], d->cur) + 1);
	if (picked_) snprintf(a + k, sizeof a - k, "%zu sur %zu caractères", picked_, chars);
	else snprintf(a + k, sizeof a - k, "%zu caractère%s", chars, chars > 1 ? "s" : "");
	static const char *const encs[] = {"UTF-8", "UTF-8 avec BOM", "UTF-16 LE", "UTF-16 BE", "ANSI"};
	const char *right[] = {encs[d->enc], d->crlf ? "Windows (CRLF)" : "Unix (LF)"};
	int x = r.x + r.w - 8;
	for (int i = 0; i < 2; i++) {
		int w = imax(i ? 110 : 90, text_w(F_REG, 12, right[i]) + 16);
		x -= w;
		Rect b = rect(x, y + 2, w, STAT - 4);
		if (ui_zone(b, Z_STATUS, i)) fill_round(b, 3, C_ALL, T.hover);
		fill(rect(x, y + 6, 1, STAT - 12), T.line);
		text(rect(b.x + 8, b.y, b.w - 8, b.h), LEFT, F_REG, 12, T.text, right[i]);
	}
	char z[12];
	snprintf(z, sizeof z, "%d %%", zoom);
	x -= 60;
	Rect zb = rect(x, y + 2, 60, STAT - 4);
	if (ui_zone(zb, Z_STATUS, 2)) fill_round(zb, 3, C_ALL, T.hover);
	fill(rect(x, y + 6, 1, STAT - 12), T.line);
	text(zb, CENTER, F_REG, 12, T.text, z);
	int used = text_at(F_REG, 12, r.x + 12, y + 17, T.dim, a);
	const char *msg = note[0] ? note : lost ? "La copie de reprise n'a pas pu être écrite." : "";
	if (msg[0]) text(rect(r.x + 30 + used, y, x - r.x - 40 - used, STAT), LEFT, F_REG, 12, note_bad || lost ? T.danger : T.text, msg);
}
static void draw(Win *w, Rect r) {
	if (!ntab) return;
	d = tab[act];
	Rect v = view_in(r);
	float cell = cw();
	int line = lh(), size = fs(), wide = imax(4, (v.w - 2 * PAD - 8) / cell), want = wrap ? wide : 0;
	if (d->wrapped != want) { d->wrapped = want; rewrap(); }
	draw_tabs(r);
	draw_menubar(r);
	if (bar) draw_bar(r);
	fill(v, T.panel);
	int cr = row_of(d->cur), cc = col(d->rows[cr].a, d->cur), content = d->nr * line + 12;
	if (d->follow) {
		d->follow = false;
		d->scroll = iclamp(d->scroll, (cr + 1) * line - v.h + 12, cr * line);
		d->left = wrap ? 0 : iclamp(d->left, imax(0, cc - wide + 1), cc);
	}
	w->scroll = d->scroll;
	ui_scroll(w, v, content);
	d->scroll = w->scroll;
	Rect old = gfx_clip(rect(v.x, v.y, v.w - 9, v.h));
	size_t a = sel_a(), z = sel_z(), fl = bar == B_FIND || bar == B_REPLACE ? strlen(find) : 0;
	// Gris seulement : mots-cles en gras, commentaires effaces, chaines entre les deux.
	Color colors[] = {T.text, T.text, T.dim, 0xff000000u | ((T.text >> 1 & 0x7f7f7f) + (T.dim >> 1 & 0x7f7f7f)), T.accent};
	bool focus = !bar && !ask.on && !pick.on;
	for (int rw = imax(0, (d->scroll - 6) / line); rw < d->nr; rw++) {
		int y = v.y + 6 + rw * line - d->scroll, c = 0, ln = d->rows[rw].line, state = d->lst[ln], color = 0;
		if (y >= v.y + v.h) break;
		size_t p = d->rows[rw].a, e = d->rows[rw].z, hit = 0, lend = line_end(ln), tok = d->ls[ln];
		bool last = rw + 1 >= d->nr || d->rows[rw + 1].line != ln;
		if (d->lang) while (tok < p) { size_t k = token(d->buf, tok, lend, &state, &color); tok += k ? k : 1; }
		for (;;) {
			bool end = p >= e;
			int step = end ? 1 : d->buf[p] == '\t' ? 4 - c % 4 : width(p), x2 = v.x + PAD + lroundf((c - d->left) * cell), pw = lroundf((c - d->left + step) * cell) - lroundf((c - d->left) * cell);
			if (x2 > v.x + v.w) break;
			if (fl && !end && match(p)) hit = p + fl;
			if (p >= a && p < z && (!end || last) && c >= d->left) fill(rect(x2, y, pw, line), T.line);
			else if (p < hit && !end) fill(rect(x2, y, pw, line), T.soft);
			if (p == d->cur && (!end || last) && c >= d->left) fill(rect(x2, y + 1, focus ? 2 : 1, line - 2), focus ? T.text : T.dim);
			if (end) break;
			if (d->lang && p >= tok) { size_t k = token(d->buf, p, lend, &state, &color); tok = p + (k ? k : 1); }
			char ch[64] = {0};
			size_t q = next(p);
			memcpy(ch, d->buf + p, imin(q - p, 63));
			const char *s = ch;
			uint32_t cp = utf8_next(&s);
			if (cp > 32 && c >= d->left) {
				glyph_s(F_MONO, size, x2, y + (line + lroundf(size * 0.73f)) / 2, colors[color], ch);
				if (color == 1 || color == 4) glyph_s(F_MONO, size, x2 + 1, y + (line + lroundf(size * 0.73f)) / 2, colors[color], ch);
			}
			c += step; p = q;
		}
	}
	gfx_unclip(old);
	if (status) draw_status(r);
	menu_draw(&menu, r, Z_MENU);
	ask_draw(&ask, r, Z_ASK);
	pick_draw(&pick, r, Z_PICK);
}
static size_t at_point(Win *w, int x, int y) {
	Rect v = view(w);
	int r = iclamp((y - v.y - 6 + d->scroll) / lh(), 0, d->nr - 1);
	return at_col(r, imax(0, d->left + (x - v.x - PAD) / cw() + 0.5f));
}
static void mouse(Win *w, int x, int y, int what) {
	static double last;
	static size_t last_pos;
	static int clicks;
	if (ask.on || pick.on || !ntab) return;
	d = tab[act];
	Rect v = view(w);
	if (what == MS_DOWN || what == MS_RIGHT) {
		menu.on = false;
		if (!inside(v, x, y)) return;
		bar = B_NONE; note[0] = 0;
		v = view(w);
	}
	if (what == MS_UP) return;
	size_t p = at_point(w, x, y);
	if (what == MS_RIGHT) {
		if (p < sel_a() || p > sel_z()) d->cur = d->anchor = p;
		open_menu(w, 5, x, y);
	} else if (what == MS_DOWN) {
		clicks = p == last_pos && now() - last < 0.4 ? clicks % 3 + 1 : 1;
		last = now(); last_pos = p;
		if (clicks == 2) { d->anchor = d->cur = p; while (d->anchor && word(d->anchor - 1)) d->anchor--; while (d->cur < d->len && word(d->cur)) d->cur++; }
		else if (clicks == 3) { int l = line_of(p); d->anchor = d->ls[l]; d->cur = l + 1 < d->nl ? d->ls[l + 1] : d->len; }
		else { d->cur = p; if (!(held_mods() & M_SHIFT)) d->anchor = p; }
	} else {
		d->cur = p;
		if (y < v.y || y > v.y + v.h) d->follow = true;
	}
	seal();
	wm_damage(w->r);
}
static void wheel(Win *w, int n) {
	if (!ntab) return;
	d = tab[act];
	if (pick.on) { pick_wheel(&pick, n); return; }
	if (held_mods() & M_CTRL) { set_zoom(zoom + 10 * n); d->follow = false; }
	else if (held_mods() & M_SHIFT && !wrap) d->left = imax(0, d->left - n * 8);
	else d->scroll = iclamp(d->scroll - n * 3 * lh(), 0, imax(0, d->nr * lh() + 12 - view(w).h));
}
static bool key(Win *w, Key k) {
	bool ctrl = k.mods & M_CTRL, shift = k.mods & M_SHIFT, alt = k.mods & M_ALT, enter = k.sym == XKB_KEY_Return || k.sym == XKB_KEY_KP_Enter;
	uint32_t s = lower_sym(k.sym);
	if (!ntab) return false;
	d = tab[act];
	int page = imax(1, view(w).h / lh() - 1);
	if (ask.on) { int kind = ask.kind; answer(w, ask_key(&ask, k), kind); goto out; }
	if (pick.on) { picked(w, pick_key(&pick, k)); goto out; }
	if (menu.on) { int c = menu_key(&menu, k); if (c > 0) command(w, c); goto out; }
	int cmd = 0;
	if (alt && !ctrl && (s == XKB_KEY_f || s == XKB_KEY_e || s == XKB_KEY_a)) {
		Rect r = wm_content(w);
		int i = s == XKB_KEY_f ? 0 : s == XKB_KEY_e ? 1 : 2, x = r.x + 6;
		static const char *const n[] = {"Fichier", "Modification"};
		for (int j = 0; j < i; j++) x += text_w(F_REG, 14, n[j]) + 22;
		open_menu(w, i, x, r.y + STRIP + MBAR - 2);
		menu.hi = 0;
		goto out;
	}
	if (ctrl && alt && s == XKB_KEY_s) cmd = F_SAVEALL;
	else if (ctrl && shift && s == XKB_KEY_s) cmd = F_SAVEAS;
	else if (ctrl && s == XKB_KEY_s) cmd = F_SAVE;
	else if (ctrl && (s == XKB_KEY_n || s == XKB_KEY_t)) cmd = F_NEW;
	else if (ctrl && s == XKB_KEY_o) cmd = F_OPEN;
	else if (ctrl && (s == XKB_KEY_w || s == XKB_KEY_F4)) cmd = F_CLOSE;
	else if (ctrl && s == XKB_KEY_f) cmd = E_FIND;
	else if (ctrl && s == XKB_KEY_h) cmd = E_REPLACE;
	else if (ctrl && s == XKB_KEY_g) cmd = E_GOTO;
	else if (s == XKB_KEY_F3) cmd = shift ? E_PREV : E_NEXT;
	else if (s == XKB_KEY_F5) cmd = E_DATE;
	else if (ctrl && (s == XKB_KEY_plus || s == XKB_KEY_equal || s == XKB_KEY_KP_Add)) cmd = V_IN;
	else if (ctrl && (k.cp == '-' || s == XKB_KEY_minus || s == XKB_KEY_KP_Subtract)) cmd = V_OUT;
	else if (ctrl && (k.code == 11 || k.code == 82)) cmd = V_RESET; // touche 0, AZERTY comme QWERTY
	if (cmd) { command(w, cmd); goto out; }
	if (ctrl && (s == XKB_KEY_Tab || s == XKB_KEY_ISO_Left_Tab || s == XKB_KEY_Page_Down || s == XKB_KEY_Page_Up)) {
		bar = B_NONE;
		show((act + (shift || s == XKB_KEY_Page_Up ? ntab - 1 : 1)) % ntab);
		goto out;
	}
	if (bar) {
		char *f = bar == B_GOTO ? num : barf ? repl : find;
		size_t max = bar == B_GOTO ? sizeof num : sizeof find;
		if (s == XKB_KEY_Escape) bar = B_NONE;
		else if (enter) { if (bar == B_GOTO) go_line(); else if (barf == 1) replace_one(); else search(shift ? -1 : 1, false); }
		else if (s == XKB_KEY_Tab && bar == B_REPLACE) barf = !barf, ui_field_select(barf ? repl : find, -1);
		else {
			char old[sizeof find];
			snprintf(old, sizeof old, "%s", f);
			if (bar == B_GOTO && k.cp >= 32 && k.cp != 127 && !ctrl && !isdigit(k.cp)) goto out;
			if (!field_key(f, max, k)) goto text_keys;
			if (f == find && strcmp(old, f)) search(1, true);
		}
		goto out;
	}
text_keys:;
	size_t to = d->cur;
	bool move = true;
	if (s == XKB_KEY_Left) to = ctrl ? word_left(d->cur) : !shift && d->cur != d->anchor ? sel_a() : prev(d->cur);
	else if (s == XKB_KEY_Right) to = ctrl ? word_right(d->cur) : !shift && d->cur != d->anchor ? sel_z() : next(d->cur);
	else if (s == XKB_KEY_Up) to = vertical(-1); else if (s == XKB_KEY_Down) to = vertical(1);
	else if (s == XKB_KEY_Page_Up) to = vertical(-page); else if (s == XKB_KEY_Page_Down) to = vertical(page);
	else if (s == XKB_KEY_Home) to = ctrl ? 0 : d->rows[row_of(d->cur)].a; else if (s == XKB_KEY_End) to = ctrl ? d->len : row_end(row_of(d->cur));
	else move = false;
	if (move) { d->cur = to; if (!shift) d->anchor = d->cur; d->follow = true; seal(); goto out; }
	size_t a = sel_a(), z = sel_z();
	if (ctrl && shift && s == XKB_KEY_z) history(1);
	else if (ctrl && s == XKB_KEY_z) history(-1);
	else if (ctrl && s == XKB_KEY_y) history(1);
	else if (ctrl && s == XKB_KEY_a) command(w, E_ALL);
	else if ((ctrl && s == XKB_KEY_c) || (ctrl && s == XKB_KEY_Insert)) command(w, E_COPY);
	else if ((ctrl && s == XKB_KEY_x) || (shift && s == XKB_KEY_Delete && z > a)) command(w, E_CUT);
	else if ((ctrl && s == XKB_KEY_v) || (shift && s == XKB_KEY_Insert)) command(w, E_PASTE);
	else if (s == XKB_KEY_BackSpace || s == XKB_KEY_Delete) {
		bool bs = s == XKB_KEY_BackSpace;
		if (a == z) { if (bs) a = ctrl ? word_left(a) : prev(a); else z = ctrl ? word_right(z) : next(z); edit(a, z - a, "", 0, ctrl ? 0 : 2); }
		else insert("", 0, 0);
	} else if (enter) {
		char ind[80] = "\n"; // reprend le retrait de la ligne
		size_t b = bol(a), n = 1;
		while (n < sizeof ind - 1 && b < a && (d->buf[b] == ' ' || d->buf[b] == '\t')) ind[n++] = d->buf[b++];
		if (a && ((d->lang == L_C && d->buf[a - 1] == '{') || (d->lang == L_PY && d->buf[a - 1] == ':'))) ind[n++] = '\t';
		insert(ind, n, 0);
	} else if (s == XKB_KEY_Tab || s == XKB_KEY_ISO_Left_Tab) {
		if (shift || (z > a && memchr(d->buf + a, '\n', z - a))) indent(shift); else insert("\t", 1, 0);
	} else if (s == XKB_KEY_Escape) d->anchor = d->cur;
	else if (k.cp >= 32 && k.cp != 127 && !ctrl && !alt) { char c[4]; insert(c, utf8_put(c, k.cp), a == z); }
	else return false;
out:
	if (ntab) keep_soon();
	wm_damage(w->r);
	return true;
}
static void action(Win *w, int id, int arg) {
	if (!ntab) return;
	d = tab[act];
	if (id == Z_ASK) { int kind = ask.kind; answer(w, ask_pick(&ask, arg), kind); }
	else if (id == Z_PICK) picked(w, pick_action(&pick, arg));
	else if (id == Z_MENU) command(w, menu_pick(&menu, arg));
	else if (id == Z_TAB && arg < ntab) { bar = B_NONE; show(arg); }
	else if (id == Z_SHUT && arg < ntab) ask_close(w, arg);
	else if (id == Z_NEW) command(w, F_NEW);
	else if (id == Z_MBAR) {
		Zone *z = NULL;
		for (int i = 0; i < w->nzones; i++) if (w->zones[i].id == Z_MBAR && w->zones[i].arg == arg) z = &w->zones[i];
		if (z) open_menu(w, arg, z->r.x, z->r.y + z->r.h + 2);
	} else if (id == Z_STATUS) {
		Rect r = wm_content(w);
		if (arg == 2) set_zoom(100);
		else open_menu(w, arg ? 4 : 3, r.x + r.w - (arg ? 220 : 110), r.y + r.h - STAT - (arg ? 74 : 164));
	} else if (id == Z_FIELD) { barf = arg; }
	else if (id == Z_FNEXT) { if (bar == B_GOTO) go_line(); else search(1, false); }
	else if (id == Z_FPREV) search(-1, false);
	else if (id == Z_CASE) mcase = !mcase;
	else if (id == Z_EXPAND) { bar = bar == B_REPLACE ? B_FIND : B_REPLACE; barf = 0; }
	else if (id == Z_REPL) replace_one();
	else if (id == Z_REPLALL) replace_all();
	else if (id == Z_BARCLOSE) bar = B_NONE;
	if (ntab) keep_soon();
}
static bool closing(Win *w) { // rien n'est demande si la copie de reprise est sure
	(void)w;
	if (!ntab || keep_now()) return true;
	for (int i = 0; i < ntab; i++) if (dirty(tab[i])) {
		show(i);
		shut_after = i;
		ask_open(&ask, ASK_CLOSE, "Bloc-notes", "La reprise est impossible (disque plein ?).\nEnregistrer ce texte ?", "Enregistrer", false);
		ask.alt = "Ne pas enregistrer";
		return false;
	}
	return true;
}
static void tick(Win *w) { // sans modification en cours, on relit ; sinon on previent
	struct stat s;
	if (pending_keep) keep_now();
	if (!ntab) return;
	d = tab[act];
	if (!d->ondisk || ask.on || menu.on || pick.on || stat(d->loaded, &s) || !S_ISREG(s.st_mode) || !changed(&s)) return;
	if (!dirty(d) && !strcmp(d->path, d->loaded)) {
		size_t c = d->cur;
		int sc = d->scroll;
		char p[PATH_MAX];
		strcpy(p, d->loaded);
		if (!load_into(p)) return;
		d->cur = d->anchor = c < d->len ? c : d->len;
		d->scroll = sc; d->follow = false;
		say(false, "%s", "Rechargé : modifié par un autre programme");
	} else if (!d->stale) { d->stale = true; say(true, "%s", "Modifié par un autre programme"); }
	else return;
	wm_damage(w->r);
}
static void opened(Win *w) {
	(void)w;
	bar = B_NONE; menu.on = ask.on = false; shut_after = -1; note[0] = 0;
	restore();
	if (!ntab) tab_add();
}
static void closed(Win *w) {
	(void)w;
	if (ntab) keep_now();
	while (ntab) tab_free(ntab - 1);
	d = NULL;
	pick_close(&pick);
	pending_keep = false;
}
const App app_editeur = {.img = "editeur", .name = "Bloc-notes", .words = "editeur texte bloc-notes notepad code", .icon = I_EDIT, .tile = 0xff7d5bbe,
	.w = 900, .h = 620, .min_w = 560, .min_h = 320, .open = opened, .draw = draw, .action = action, .key = key, .wheel = wheel, .mouse = mouse, .closing = closing, .tick = tick, .close = closed};
