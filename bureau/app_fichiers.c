// Explorateur, facon Windows 11 : onglets, navigation, tri, selection, menus, glisser-deposer, recherche.
// Le dessin est dans app_fichiers_vue.c, le travail sur les fichiers dans app_fichiers_ops.c.
#include "app_fichiers_int.h"
#include <xkbcommon/xkbcommon-keysyms.h>

Ent *ent;
int n_ent, cur = -1;
static int cap, anchor = -1;
char path[PATH_MAX] = V_HOME, note[420];
bool note_bad, hidden, desc;
int sortk = K_NAME, view_mode = V_DETAILS, colw[K_N] = {0, 180, 150, 150, 90};
int input;
Edit_ edit;
char query[128];
bool deep, searching;
Menu menu;
Ask ask;
int npast, nnext, ntab = 1, at_tab;
bool xopen, xshow = true;
bool zipped; // le dossier montre est dans un ZIP : lecture seule
static char zip_show[PATH_MAX]; // « Afficher les dossiers extraits »
int drag;
Group groups[128];
int ngroups, groupk, pane;
int drop_item = -1, drop_side = -1, drop_crumb = -1, drop_tab = -1;
bool drop_copy;
Rect band;
Place places[PLACES];
int nplaces, side_scroll;
static char opened_[32][PATH_MAX] = {V_PC}; // dossiers deplies dans le volet
static int nopened = 1;
static char usb_names[DISKS][48];
static unsigned disks_sig;
static char *past[32], *next_[32];
typedef struct { char path[PATH_MAX], *past[32], *next[32]; int npast, nnext, scroll; } Tab;
static Tab tabs[TABS];
static time_t seen;
static Win *win;
static int press_x, press_y, press_item, band_x, band_y, col_drag, col_start;
static bool press_keep; // clic sur un element deja choisi : la selection ne se reduit qu'au relachement
static bool *band_was;
static int nband_was;
// Recherche dans les sous-dossiers : un processus ecrit les chemins trouves dans un fichier en memoire.
static int sfd = -1, sserial;
static char *found;
static size_t nfound;

#define say(bad, ...) (note_bad = (bad), snprintf(note, sizeof note, __VA_ARGS__))
static bool sideways_(void) { return view_mode == V_LIST && !ngroups; } // colonnes qui defilent de cote
static bool full(char *out, int i) { return i >= 0 && i < n_ent && path_join(out, ent[i].dir ? ent[i].dir : path, ent[i].name); }
bool ent_path(char *out, int i) { return full(out, i); }
bool is_virtual(const char *p) { return p[0] == ':'; }
bool in_trash(void) { return !strcmp(path, TRASH_F); }
// Dans la Corbeille, label est le chemin d'origine : on en montre le nom.
const char *ent_label(const Ent *e) { return !e->label ? e->name : e->label[0] == '/' ? path_base(e->label) : e->label; }
const char *kind_of(const Ent *e) {
	if (e->isdir) return "Dossier de fichiers";
	int t = e->type;
	return t >= 0 ? ftype_at(t)->kind : e->link ? "Lien" : "Fichier";
}
const char *tab_path(int i) { return i == at_tab ? path : tabs[i].path; }
const char *title_of(const char *p) {
	if (!strcmp(p, V_HOME)) return "Accueil";
	if (!strcmp(p, V_PC)) return "Ce PC";
	if (!strcmp(p, TRASH_F)) return "Corbeille";
	if (!strcmp(p, "/")) return "Système";
	if (!strcmp(p, "/data")) return "Données";
	if (!strcmp(p, "/data/windows")) return "Disque C:";
	if (!strcmp(p, "/mnt/bulk")) return "Second disque";
	if (disk_path(p) && !strchr(p + 9, '/')) for (int i = 0; i < nplaces; i++) if (places[i].eject && !strcmp(places[i].path, p)) return places[i].name;
	if (!strcmp(p, "/data/captures")) return "Captures";
	return path_base(p);
}

// --- tri « naturel », sans tenir compte des accents ------------------------------
static unsigned fold(const char **s) {
	uint32_t c = utf8_next(s);
	if (c >= 'A' && c <= 'Z') return c + 32;
	if (c < 0xc0 || c > 0x17f) return c;
	if (c >= 0x100) return c == 0x152 || c == 0x153 ? 'o' : c == 0x178 ? 'y' : c;
	static const char t[] = "aaaaaaaceeeeiiiidnooooo*ouuuuytsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
	char f = t[c - 0xc0];
	return f == '*' || f == '/' ? c : (unsigned)f;
}
static int natcmp(const char *a, const char *b) { // « photo 2 » avant « photo 10 »
	const char *a0 = a, *b0 = b;
	while (*a && *b) {
		if (*a >= '0' && *a <= '9' && *b >= '0' && *b <= '9') {
			while (*a == '0') a++;
			while (*b == '0') b++;
			size_t la = strspn(a, "0123456789"), lb = strspn(b, "0123456789");
			if (la != lb) return la < lb ? -1 : 1;
			int r = memcmp(a, b, la);
			if (r) return r;
			a += la; b += lb;
			continue;
		}
		unsigned x = fold(&a), y = fold(&b);
		if (x != y) return x < y ? -1 : 1;
	}
	return *a ? 1 : *b ? -1 : strcmp(a0, b0);
}
// La comparaison de natcmp, preparee une fois par nom : le tri de 10 000 noms ne fait plus que des strcmp.
// Un nombre devient « 0 », sa longueur, puis ses chiffres.
static size_t natkey(char *out, const char *s) {
	size_t k = 0;
	while (*s) {
		if (*s >= '0' && *s <= '9') {
			while (*s == '0') s++;
			size_t l = strspn(s, "0123456789");
			out[k++] = '0'; out[k++] = (char)(l < 254 ? l + 1 : 255);
			memcpy(out + k, s, l);
			k += l; s += l;
		} else k += utf8_put(out + k, fold(&s));
	}
	out[k] = 0;
	return k;
}
static int cmp(const void *a, const void *b);
static void sort_ents(void) {
	size_t room = 1;
	for (int i = 0; i < n_ent; i++) room += strlen(ent_label(&ent[i])) * 3 + 2;
	char *keys = malloc(room), *p = keys;
	for (int i = 0; i < n_ent; i++) {
		if (keys) { ent[i].key = p; p += natkey(p, ent_label(&ent[i])) + 1; }
		else ent[i].key = ent_label(&ent[i]); // memoire pleine : tri simple
	}
	qsort(ent, n_ent, sizeof *ent, cmp);
	for (int i = 0; i < n_ent; i++) ent[i].key = NULL;
	free(keys);
}
static void folded(char *out, size_t cap_, const char *s) {
	size_t k = 0;
	while (*s && k + 5 < cap_) k += utf8_put(out + k, fold(&s));
	out[k] = 0;
}
static bool matches(const char *name, const char *q_folded) {
	char f[NAME_MAX * 2 + 8];
	folded(f, sizeof f, name);
	return strstr(f, q_folded);
}
// Rang du groupe d'un element (les types se comparent par leur nom).
static int group_rank(const Ent *x) {
	if (groupk == GR_NAME) {
		const char *s = ent_label(x);
		unsigned c = fold(&s);
		return c >= '0' && c <= '9' ? 0 : c >= 'a' && c <= 'z' ? 1 + (c - 'a') : 27;
	}
	if (groupk == GR_SIZE) {
		if (x->isdir) return 0;
		off_t n = x->size;
		return !n ? 1 : n < 16 << 10 ? 2 : n < 1 << 20 ? 3 : n < 128 << 20 ? 4 : n < 1 << 30 ? 5 : n < (off_t)4 << 30 ? 6 : 7;
	}
	if (groupk == GR_DATE) {
		time_t t = time(NULL);
		struct tm a, b;
		localtime_r(&t, &a); localtime_r(&x->mtime, &b);
		a.tm_hour = b.tm_hour = 12; a.tm_min = a.tm_sec = b.tm_min = b.tm_sec = 0; a.tm_isdst = b.tm_isdst = -1;
		int days = (int)((mktime(&a) - mktime(&b) + 43200) / 86400), week = (a.tm_wday + 6) % 7; // lundi : 0
		return days <= 0 ? 0 : days == 1 ? 1 : days <= week ? 2 : days <= week + 7 ? 3 : a.tm_year == b.tm_year && a.tm_mon == b.tm_mon ? 4 :
			(a.tm_year * 12 + a.tm_mon) - (b.tm_year * 12 + b.tm_mon) == 1 ? 5 : a.tm_year == b.tm_year ? 6 : 7;
	}
	return 0;
}
static int group_cmp(const Ent *x, const Ent *y) { return groupk == GR_TYPE ? natcmp(kind_of(x), kind_of(y)) : group_rank(x) - group_rank(y); }
static void group_label(char *out, size_t n, const Ent *x) {
	static const char *const d[] = {"Aujourd'hui", "Hier", "Plus tôt cette semaine", "La semaine dernière", "Plus tôt ce mois-ci", "Le mois dernier", "Plus tôt cette année", "Il y a longtemps"};
	static const char *const z[] = {"Non spécifié", "Vide (0 Ko)", "Très petit (moins de 16 Ko)", "Petit (16 Ko à 1 Mo)", "Moyen (1 à 128 Mo)", "Grand (128 Mo à 1 Go)", "Très grand (1 à 4 Go)", "Gigantesque (plus de 4 Go)"};
	int r = group_rank(x);
	if (groupk == GR_TYPE) snprintf(out, n, "%s", kind_of(x));
	else if (groupk == GR_DATE) snprintf(out, n, "%s", d[r]);
	else if (groupk == GR_SIZE) snprintf(out, n, "%s", z[r]);
	else if (r >= 1 && r <= 26) snprintf(out, n, "%c", 'A' + r - 1);
	else snprintf(out, n, "%s", r ? "Autres" : "0 – 9");
}
static void group_build(void) {
	ngroups = 0;
	if (!groupk || is_virtual(path)) return;
	for (int i = 0; i < n_ent; i++) {
		if (i && (ngroups == 128 || !group_cmp(&ent[i - 1], &ent[i]))) { groups[ngroups - 1].count++; continue; }
		groups[ngroups].start = i; groups[ngroups].count = 1;
		group_label(groups[ngroups].label, sizeof groups->label, &ent[i]);
		ngroups++;
	}
}
static int cmp(const void *a, const void *b) {
	const Ent *x = a, *y = b;
	if (groupk) { int g = group_cmp(x, y); if (g) return g; }
	if (x->isdir != y->isdir) return y->isdir - x->isdir; // les dossiers restent en tete
	int r = sortk == K_TYPE ? natcmp(kind_of(x), kind_of(y)) : sortk == K_SIZE ? (x->size > y->size) - (x->size < y->size) :
		sortk == K_DATE ? (x->mtime > y->mtime) - (x->mtime < y->mtime) : sortk == K_WHERE ? natcmp(x->dir ? x->dir : x->label ? x->label : "", y->dir ? y->dir : y->label ? y->label : "") : 0;
	if (!r) r = strcmp(x->key, y->key);
	if (!r) r = strcmp(ent_label(x), ent_label(y));
	return desc ? -r : r;
}

// --- dossiers epingles -------------------------------------------------------------
#define PINS "/data/beretos/epingles"
static const char *const pin_default[] = {"/data/Bureau", "/data/Téléchargements", "/data/Documents", "/data/Images", "/data/Musique", "/data/Vidéos", "/data/captures"};
#define NPINS (int)(sizeof pin_default / sizeof *pin_default)
static int is_open(const char *p) { for (int i = 0; i < nopened; i++) if (!strcmp(opened_[i], p)) return i; return -1; }
static void toggle(const char *p) {
	int i = is_open(p);
	if (i >= 0) { if (i != --nopened) strcpy(opened_[i], opened_[nopened]); }
	else if (nopened < 32) snprintf(opened_[nopened++], PATH_MAX, "%s", p);
}
// Un dossier a-t-il des sous-dossiers ? Le compte de liens suffit (2 : aucun), sans le parcourir.
static bool has_dirs(const char *p) { struct stat s; return !stat(p, &s) && S_ISDIR(s.st_mode) && s.st_nlink != 2; }
static Place *add_place(const char *name, const char *p, const char *pic, int depth) {
	if (nplaces >= PLACES) return NULL;
	Place *q = &places[nplaces];
	free(q->path);
	*q = (Place){.path = strdup(p), .pic = pic ? pic : folder_pic(p), .depth = depth};
	if (!q->path) return NULL;
	q->name = name ? name : title_of(q->path);
	nplaces++;
	return q;
}
static void add_node(const char *name, const char *p, const char *pic, int depth, bool kids);
static int by_name(const void *a, const void *b) { return natcmp(*(char *const *)a, *(char *const *)b); }
static void add_children(const char *p, int depth) {
	if (depth > 8) return;
	DIR *d = opendir(p);
	if (!d) return;
	char *v[128];
	int n = 0;
	struct dirent *e;
	while (n < 128 && (e = readdir(d))) {
		if (e->d_name[0] == '.') continue;
		struct stat s;
		if (e->d_type != DT_DIR && (e->d_type != DT_UNKNOWN || fstatat(dirfd(d), e->d_name, &s, AT_SYMLINK_NOFOLLOW) || !S_ISDIR(s.st_mode))) continue;
		if ((v[n] = strdup(e->d_name))) n++;
	}
	closedir(d);
	qsort(v, n, sizeof *v, by_name);
	for (int i = 0; i < n; i++) {
		char c[PATH_MAX];
		if (path_join(c, p, v[i])) add_node(NULL, c, NULL, depth, has_dirs(c));
		free(v[i]);
	}
}
static void add_node(const char *name, const char *p, const char *pic, int depth, bool kids) {
	Place *q = add_place(name, p, pic, depth);
	if (!q) return;
	q->kids = kids;
	q->open = kids && is_open(p) >= 0;
	if (q->open && p[0] == '/') add_children(p, depth + 1);
}
static void add_pin(const char *p, bool gap) {
	int at = nplaces;
	add_node(NULL, p, NULL, 0, has_dirs(p));
	if (at < nplaces) places[at].pinned = true, places[at].gap = gap;
}
static void places_load(void) {
	static char b[16384];
	nplaces = 0;
	add_place("Accueil", V_HOME, "fichiers", 0);
	if (read_file(PINS, b, sizeof b) >= 0 && !access(PINS, F_OK)) {
		int k = 0; // strtok_r : add_pin ne doit pas perdre la suite
		char *save;
		for (char *l = strtok_r(b, "\n", &save); l && k < 16; l = strtok_r(NULL, "\n", &save)) if (l[0] == '/') add_pin(l, !k++);
	} else for (int i = 0; i < NPINS; i++) {
		if (!mkdir(pin_default[i], 0755) && chown(pin_default[i], 1000, 1000)) {}
		add_pin(pin_default[i], !i);
	}
	Disk v[DISKS];
	int nd = disks_scan(v, DISKS), pc = nplaces;
	add_node("Ce PC", V_PC, "ordinateur", 0, true);
	if (pc < nplaces) places[pc].gap = true;
	if (is_open(V_PC) >= 0) {
		static const struct { const char *p, *label; } d[] = {{"/data/windows", "Disque C:"}, {"/data", "Données"}, {"/mnt/bulk", "Second disque"}};
		for (int i = 0; i < 3; i++) if (!access(d[i].p, R_OK)) add_node(d[i].label, d[i].p, "f-disque", 1, has_dirs(d[i].p));
	}
	for (int i = 0; i < nd; i++) { // les cles restent visibles, Ce PC deplie ou non
		int at = nplaces;
		add_node(NULL, v[i].mnt, "f-usb", is_open(V_PC) >= 0, v[i].mounted);
		if (at < nplaces) places[at].eject = true, places[at].name = strcpy(usb_names[i], v[i].name);
	}
	add_place("Corbeille", TRASH_F, "corbeille", 0);
}
static int pinned_at(const char *p) { for (int i = 0; i < nplaces; i++) if (places[i].pinned && !strcmp(places[i].path, p)) return i; return -1; }
static void pin(const char *p, bool on) {
	if (on == (pinned_at(p) >= 0) || strchr(p, '\n')) return;
	mkdir("/data/beretos", 0755);
	FILE *f = fopen(PINS ".nouveau", "we");
	if (!f) { say(true, "Impossible d'épingler : %s", strerror(errno)); return; }
	for (int i = 0; i < nplaces; i++) if (places[i].pinned && strcmp(places[i].path, p)) fprintf(f, "%s\n", places[i].path);
	if (on) fprintf(f, "%s\n", p);
	if (!fclose(f)) rename(PINS ".nouveau", PINS);
	places_load();
}

// --- contenu affiche -------------------------------------------------------------
static void clear(void) { ngroups = 0; while (n_ent) { n_ent--; free(ent[n_ent].name); free(ent[n_ent].dir); free(ent[n_ent].label); } }
static Ent *push(const char *name) {
	if (n_ent == cap) { Ent *t = realloc(ent, (cap ? cap * 2 : 128) * sizeof *ent); if (!t) return NULL; ent = t; cap = cap ? cap * 2 : 128; }
	Ent *e = &ent[n_ent];
	*e = (Ent){.name = strdup(name), .type = -1};
	if (!e->name) return NULL;
	n_ent++;
	return e;
}
static void fill_stat(Ent *e, const struct stat *s) {
	e->isdir = S_ISDIR(s->st_mode); e->size = s->st_size; e->mtime = s->st_mtime; e->mode = s->st_mode;
	e->type = e->isdir ? -1 : ftype(e->name);
}
// Dans un grand dossier, stat est le plus lent : il n'est fait que pour ce qu'on montre ou additionne.
void ent_need(int i) {
	Ent *e = &ent[i];
	char p[PATH_MAX];
	struct stat s;
	if (!e->lazy) return;
	e->lazy = false;
	if (full(p, i) && !lstat(p, &s)) fill_stat(e, &s);
}
static void push_path(const char *p, int sect) { // element designe par son chemin complet
	struct stat s;
	if (lstat(p, &s)) return;
	char dir[PATH_MAX];
	path_dir(dir, p);
	Ent *e = push(path_base(p));
	if (!e) return;
	if (S_ISLNK(s.st_mode)) { e->link = true; struct stat t; if (!stat(p, &t)) s = t; }
	fill_stat(e, &s);
	e->dir = strdup(dir); e->sect = sect;
}
static void load_home(void) {
	for (int i = 0; i < nplaces; i++) if (places[i].pinned) {
		struct stat s;
		if (stat(places[i].path, &s)) { // les dossiers habituels sont crees au premier passage
			if (strncmp(places[i].path, "/data/", 6) || mkdir(places[i].path, 0755)) continue;
			if (chown(places[i].path, 1000, 1000)) {}
		}
		push_path(places[i].path, 0);
		if (n_ent && ent[n_ent - 1].sect == 0) ent[n_ent - 1].label = strdup(places[i].name);
	}
	static char b[24 * 1025];
	recents_read(b, sizeof b);
	int k = 0;
	for (char *l = strtok(b, "\n"); l && k < 20; l = strtok(NULL, "\n")) if (l[0] == '/') { int was = n_ent; push_path(l, 1); k += n_ent > was; }
}
static void load_pc(void) {
	static const struct { const char *p, *label; } d[] = {{"/data/windows", "Disque C:"}, {"/data", "Données"}, {"/mnt/bulk", "Second disque"}, {"/", "Système (en mémoire)"}};
	for (int i = 0; i < 4; i++) {
		struct statvfs v;
		struct stat s;
		if (stat(d[i].p, &s) || !S_ISDIR(s.st_mode) || statvfs(d[i].p, &v)) continue;
		Ent *e = push(d[i].p);
		if (!e) break;
		e->dir = strdup("/"); e->isdir = true; e->label = strdup(d[i].label); e->pic = "f-disque";
		e->size = (off_t)v.f_blocks * v.f_frsize; e->avail = (off_t)v.f_bavail * v.f_frsize;
		free(e->name);
		e->name = strdup(d[i].p[1] ? d[i].p + 1 : ".");
	}
	Disk v[DISKS];
	for (int i = 0, n = disks_scan(v, DISKS); i < n; i++) {
		Ent *e = push(v[i].mnt + 1);
		if (!e) break;
		e->dir = strdup("/"); e->isdir = true; e->label = strdup(v[i].name); e->pic = "f-usb"; e->size = v[i].size; e->avail = -1;
		struct statvfs s;
		if (v[i].mounted && !statvfs(v[i].mnt, &s)) e->size = (off_t)s.f_blocks * s.f_frsize, e->avail = (off_t)s.f_bavail * s.f_frsize;
	}
}
static void read_dir(void) {
	char q[sizeof query * 2 + 8];
	folded(q, sizeof q, query);
	DIR *d = opendir(path);
	struct stat s;
	if (!d) { say(true, "Dossier inaccessible : %s", strerror(errno)); return; }
	seen = stat(path, &s) ? 0 : s.st_mtime;
	struct dirent *x;
	bool tr = in_trash();
	// trier ou regrouper par taille ou par date demande tout ; sinon le nom et le genre suffisent
	bool quick = !tr && sortk != K_SIZE && sortk != K_DATE && groupk != GR_SIZE && groupk != GR_DATE;
	while ((x = readdir(d))) {
		if (!strcmp(x->d_name, ".") || !strcmp(x->d_name, "..") || (!hidden && x->d_name[0] == '.' && !tr)) continue;
		if (!strncmp(x->d_name, ".partiel-", 9)) continue; // copie en cours
		if (q[0] && !tr && !matches(x->d_name, q)) continue;
		if (quick && (x->d_type == DT_REG || x->d_type == DT_DIR)) {
			Ent *e = push(x->d_name);
			if (!e) break;
			e->lazy = true;
			e->isdir = x->d_type == DT_DIR;
			e->type = e->isdir ? -1 : ftype(e->name);
			continue;
		}
		if (fstatat(dirfd(d), x->d_name, &s, AT_SYMLINK_NOFOLLOW)) continue; // disparu entre-temps
		bool link = S_ISLNK(s.st_mode);
		if (link) { struct stat t; if (!fstatat(dirfd(d), x->d_name, &t, 0)) s = t; }
		Ent *e = push(x->d_name);
		if (!e) break;
		e->link = link;
		fill_stat(e, &s);
		if (tr) {
			char info[PATH_MAX], orig[PATH_MAX] = "";
			struct stat i;
			if (path_join(info, TRASH_I, e->name) && read_file(info, orig, sizeof orig) > 0 && orig[0] == '/') {
				e->label = strdup(orig);
				e->type = e->isdir ? -1 : ftype(path_base(orig));
				if (!stat(info, &i)) e->mtime = i.st_mtime;
			}
			if (q[0] && !matches(ent_label(e), q)) { free(e->name); free(e->label); n_ent--; }
		}
	}
	closedir(d);
}
static int by_name_raw(const void *a, const void *b) { const Ent *x = a, *y = b; int r = strcmp(x->name, y->name); return r ? r : y->isdir - x->isdir; }
static void read_zip(void) { // un etage d'une archive
	char arc[PATH_MAX], inner[PATH_MAX], q[sizeof query * 2 + 8];
	folded(q, sizeof q, query);
	ZEnt *v;
	struct stat s;
	if (!zip_split(path, arc, inner)) { say(true, "Cette archive n'existe plus."); return; }
	seen = stat(arc, &s) ? 0 : s.st_mtime;
	int n = zip_list(arc, &v);
	if (n < 0) { say(true, "Archive abîmée ou illisible."); return; }
	size_t l = strlen(inner);
	for (int i = 0; i < n; i++) {
		const char *p = v[i].name;
		if (v[i].unsafe || (l && (strncmp(p, inner, l) || p[l] != '/'))) continue;
		p += l ? l + 1 : 0;
		size_t k = strcspn(p, "/");
		char name[NAME_MAX + 1];
		snprintf(name, sizeof name, "%.*s", (int)k, p);
		Ent *e = push(name);
		if (!e) break;
		e->isdir = p[k] == '/' || v[i].dir;
		e->size = e->isdir ? 0 : v[i].size; e->mtime = v[i].mtime;
		e->type = e->isdir ? -1 : ftype(e->name);
		e->link = v[i].link;
	}
	zip_free(v, n);
	qsort(ent, n_ent, sizeof *ent, by_name_raw); // un dossier revient a chaque element qu'il contient
	int k = 0;
	for (int i = 0; i < n_ent; i++) {
		if ((k && !strcmp(ent[k - 1].name, ent[i].name)) || (q[0] && !matches(ent[i].name, q))) { free(ent[i].name); continue; }
		ent[k++] = ent[i];
	}
	n_ent = k;
}
static void load_found(void) {
	for (size_t i = 0; i < nfound; i += strlen(found + i) + 1) push_path(found + i, 0);
}
static int by_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static void load(const char *keep) { // keep : chemin ou nom a choisir ; sinon la selection est gardee
	char **was = NULL, *wcur = NULL, p[PATH_MAX];
	int nwas = 0;
	if (!keep) {
		for (int i = 0; i < n_ent; i++) if (ent[i].sel && full(p, i)) { char **t = realloc(was, (nwas + 1) * sizeof *t); if (t) { was = t; was[nwas++] = strdup(p); } }
		if (full(p, cur)) wcur = strdup(p);
		if (nwas) qsort(was, nwas, sizeof *was, by_str); // des milliers de selections restent rapides
	}
	clear();
	cur = anchor = -1;
	drag = 0;
	zipped = !is_virtual(path) && zip_split(path, NULL, NULL);
	if (zipped) read_zip();
	else if (!strcmp(path, V_HOME)) load_home();
	else if (!strcmp(path, V_PC)) load_pc();
	else if (deep) load_found();
	else read_dir();
	if (n_ent && !is_virtual(path)) sort_ents();
	group_build();
	char *k = keep ? strdup(keep) : NULL;
	for (int i = 0; i < n_ent; i++) {
		if (!full(p, i)) continue;
		if (k) { if (!strcmp(p, k) || !strcmp(ent[i].name, k)) { ent[i].sel = true; cur = anchor = i; } continue; }
		char *pp = p;
		if (nwas && bsearch(&pp, was, nwas, sizeof *was, by_str)) ent[i].sel = true;
		if (wcur && !strcmp(p, wcur)) cur = anchor = i;
	}
	while (nwas) free(was[--nwas]);
	free(was); free(wcur); free(k);
}
static void reload(const char *keep) { load(keep); if (win) { wm_damage(win->r); if (keep) show_item(win, cur); } }

// --- recherche ---------------------------------------------------------------------
static int sq_fd;
static char sq[sizeof query * 2 + 8];
static int hits, seen_n;
static time_t until;
static void visit(const char *dir, dev_t dev, int depth) {
	DIR *d = opendir(dir);
	struct dirent *e;
	while (d && hits < 2000 && (e = readdir(d))) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || (e->d_name[0] == '.' && !hidden)) continue;
		if ((++seen_n & 255) == 0 && time(NULL) > until) break;
		char p[PATH_MAX];
		struct stat s;
		if (!path_join(p, dir, e->d_name) || lstat(p, &s)) continue;
		if (matches(e->d_name, sq)) { if (write(sq_fd, p, strlen(p) + 1) < 0) break; hits++; }
		if (S_ISDIR(s.st_mode) && s.st_dev == dev && depth < 40) visit(p, dev, depth + 1); // ni lien ni autre disque
	}
	if (d) closedir(d);
}
static void search_work(void) {
	until = time(NULL) + 20;
	sq_fd = sfd; hits = seen_n = 0;
	folded(sq, sizeof sq, query);
	struct stat s;
	if (!stat(path, &s)) visit(path, s.st_dev, 0);
}
static void search_done(char *out, int status, int arg) {
	(void)out; (void)status;
	if (arg != sserial || !searching) return;
	searching = false;
	off_t end = lseek(sfd, 0, SEEK_END);
	free(found); found = NULL; nfound = 0;
	if (end > 0 && (found = malloc(end + 1)) && pread(sfd, found, end, 0) == end) { found[end] = 0; nfound = end; }
	close(sfd); sfd = -1;
	deep = true;
	clear(); cur = -1;
	reload(NULL);
	if (win) win->scroll = 0;
}
static void search_stop(void) {
	sserial++;
	searching = deep = false;
	free(found); found = NULL; nfound = 0;
}
static void search_deep(void) {
	if (!query[0] || is_virtual(path) || in_trash() || zipped) return;
	search_stop();
	if (sfd >= 0) close(sfd);
	sfd = memfd_create("recherche", MFD_CLOEXEC);
	if (sfd < 0) return;
	searching = true;
	job_call(search_work, search_done, sserial);
}

// --- navigation --------------------------------------------------------------------
static void forget(char **s, int *k) { while (*k) free(s[--*k]); }
static void go_raw(Win *w, const char *to, const char *keep) {
	char p[PATH_MAX];
	snprintf(p, sizeof p, "%s", to);
	strcpy(path, p);
	note[0] = 0; input = 0; xopen = false; menu.on = false; w->scroll = 0;
	search_stop(); query[0] = 0;
	clear(); cur = -1;
	places_load();
	load(keep);
	show_item(w, cur);
	wm_damage(w->r);
}
// Une cle n'est lue (montee) que quand on y va.
static bool usb_ready(Win *w, const char *p) {
	if (!disk_path(p)) return true;
	char mnt[64];
	snprintf(mnt, sizeof mnt, "%.*s", (int)(9 + strcspn(p + 9, "/")), p);
	const char *why = disk_mount(mnt);
	if (why) { say(true, "%s", why); wm_damage(w->r); }
	return !why;
}
static void eject(Win *w, const char *mnt) {
	char p[64];
	snprintf(p, sizeof p, "%s", mnt);
	size_t l = strlen(p);
	if (ops_busy()) { say(true, "Une copie est en cours : attendez qu'elle finisse."); wm_damage(w->r); return; }
	// nos onglets quittent le disque d'abord
	for (int i = 0; i < ntab; i++) if (i != at_tab && !strncmp(tabs[i].path, p, l) && (!tabs[i].path[l] || tabs[i].path[l] == '/')) strcpy(tabs[i].path, V_PC);
	if (!strncmp(path, p, l) && (!path[l] || path[l] == '/')) go_raw(w, V_PC, NULL);
	thumb_free();
	const char *why = disk_eject(p);
	places_load();
	reload(NULL);
	if (why) say(true, "%s", why); else say(false, "Vous pouvez retirer le disque en toute sécurité.");
	disks_sig = disks_watch();
	wm_damage(w->r);
}
static void go(Win *w, const char *to, const char *keep) {
	if (!usb_ready(w, to)) return;
	if (!strcmp(to, TRASH_F)) ops_trash_dirs();
	if (strcmp(to, path)) {
		if (!is_virtual(to)) {
			struct stat s;
			if (!zip_split(to, NULL, NULL) && (stat(to, &s) || !S_ISDIR(s.st_mode))) { say(true, "Ce dossier n'existe pas."); wm_damage(w->r); return; }
		}
		if (npast == 32) { free(past[0]); memmove(past, past + 1, 31 * sizeof *past); npast--; }
		past[npast++] = strdup(path);
		forget(next_, &nnext);
	}
	go_raw(w, to, keep);
}
static void travel(Win *w, bool back) {
	if (deep || searching) { search_stop(); query[0] = 0; reload(NULL); return; }
	if (back ? !npast : !nnext) return;
	char *to = back ? past[--npast] : next_[--nnext];
	if (back) { if (nnext < 32) next_[nnext++] = strdup(path); } else if (npast < 32) past[npast++] = strdup(path);
	char from[PATH_MAX];
	strcpy(from, path);
	go_raw(w, to, back ? from : NULL);
	free(to);
}
static void up(Win *w) {
	char p[PATH_MAX], name[PATH_MAX];
	if (!strcmp(path, V_HOME) || !strcmp(path, V_PC)) return;
	strcpy(name, path);
	if (!path[1] || !strcmp(path, "/data") || !strcmp(path, TRASH_F) || !strcmp(path, "/mnt/bulk") || !strcmp(path, "/data/windows") || (disk_path(path) && !strchr(path + 9, '/'))) strcpy(p, V_PC);
	else path_dir(p, path);
	go(w, p, name);
}

// --- onglets ------------------------------------------------------------------------
static void tab_save(Win *w) {
	Tab *t = &tabs[at_tab];
	strcpy(t->path, path);
	memcpy(t->past, past, sizeof past); memcpy(t->next, next_, sizeof next_);
	t->npast = npast; t->nnext = nnext; t->scroll = w->scroll;
}
static void tab_load(Win *w, int i) {
	Tab *t = &tabs[i];
	at_tab = i;
	memcpy(past, t->past, sizeof past); memcpy(next_, t->next, sizeof next_);
	npast = t->npast; nnext = t->nnext;
	int scroll = t->scroll;
	go_raw(w, t->path, NULL);
	w->scroll = scroll;
}
static void tab_go(Win *w, int i) { if (i != at_tab && i >= 0 && i < ntab) { tab_save(w); tab_load(w, i); } }
static void tab_new(Win *w, const char *p) {
	if (ntab == TABS) { say(true, "Dix onglets au plus."); wm_damage(w->r); return; }
	tab_save(w);
	Tab *t = &tabs[ntab];
	*t = (Tab){0};
	snprintf(t->path, sizeof t->path, "%s", p);
	tab_load(w, ntab++);
}
static void tab_close(Win *w, int i) {
	if (i < 0 || i >= ntab) return;
	if (ntab == 1) { wm_close(w); return; }
	tab_save(w);
	forget(tabs[i].past, &tabs[i].npast); forget(tabs[i].next, &tabs[i].nnext);
	memmove(tabs + i, tabs + i + 1, (ntab - i - 1) * sizeof *tabs);
	ntab--;
	tab_load(w, at_tab > i ? at_tab - 1 : imin(at_tab, ntab - 1));
}

// --- selection ------------------------------------------------------------------------
int nsel(void) { int k = 0; for (int i = 0; i < n_ent; i++) k += ent[i].sel; return k; }
int first_sel(void) { if (cur >= 0 && cur < n_ent && ent[cur].sel) return cur; for (int i = 0; i < n_ent; i++) if (ent[i].sel) return i; return -1; }
static void select_only(int i) { for (int k = 0; k < n_ent; k++) ent[k].sel = k == i; cur = anchor = i; }
static void select_range(int i, bool add) {
	int a = anchor < 0 ? i : anchor;
	for (int k = 0; k < n_ent; k++) ent[k].sel = (k >= imin(a, i) && k <= imax(a, i)) || (add && ent[k].sel);
	cur = i;
}
static char **selected(int *k) { // chemins choisis ; liberes a l'appel suivant
	static char **v;
	static int nv;
	forget(v, &nv);
	free(v);
	v = calloc(n_ent + 1, sizeof *v);
	for (int i = 0; v && i < n_ent; i++) { char p[PATH_MAX]; if (ent[i].sel && full(p, i)) v[nv++] = strdup(p); }
	*k = v ? nv : 0;
	return v;
}
static bool any_guarded(void) {
	char p[PATH_MAX];
	for (int i = 0; i < n_ent; i++) if (ent[i].sel && (!full(p, i) || ops_guarded(p))) return true;
	return false;
}
static bool fixed_view(void) { return !strcmp(path, V_HOME) || !strcmp(path, V_PC); } // rien a y creer ni deplacer
static bool read_only(void) { return fixed_view() || zipped; }

// --- presse-papiers et operations -------------------------------------------------------
bool is_cut(int i) {
	char p[PATH_MAX];
	return full(p, i) && presse_coupe(p);
}
static void hold(bool cut) {
	int k;
	if (!nsel() || in_trash()) return;
	if (cut && zipped) { say(true, "Une archive se lit seulement : utilisez Copier."); return; }
	if (cut && any_guarded()) { say(true, "BeretOS a besoin de cet élément à sa place."); return; }
	char **v = selected(&k);
	if (!k) return;
	presse_poser(v, k, cut); // aussi pour le bureau et les applications ; le Terminal colle les chemins
	say(false, "%d élément%s %s", k, k > 1 ? "s" : "", cut ? "coupé(s)" : "copié(s)");
}
static void start(int op, char **v, int k, const char *dest) {
	if (!k) return;
	if (!ops_start(op, v, k, dest)) say(true, "Une opération est déjà en cours.");
	else note[0] = 0;
}
static bool writable_here(const char *dest) {
	if (is_virtual(dest) || !strcmp(dest, TRASH_F) || zip_split(dest, NULL, NULL)) return false;
	return true;
}
static void paste(const char *dest) {
	if (!presse_liste(NULL, NULL)) return;
	if (!writable_here(dest)) { say(true, "On ne peut pas coller ici."); return; }
	if (!presse_coller(dest)) say(true, "Une opération est déjà en cours."); else note[0] = 0;
}
static void confirm_delete(void) {
	int k = nsel(), i = first_sel();
	if (!k || ops_busy() || read_only()) return;
	if (any_guarded()) { say(true, "BeretOS a besoin de cet élément."); return; }
	char b[400];
	if (k == 1) snprintf(b, sizeof b, "Voulez-vous vraiment supprimer\n« %.150s » ?\nIl sera effacé pour de bon.", ent_label(&ent[i]));
	else snprintf(b, sizeof b, "Voulez-vous vraiment supprimer\nces %d éléments ?\nIls seront effacés pour de bon.", k);
	ask_open(&ask, C_DELETE, k == 1 ? "Supprimer le fichier" : "Supprimer les éléments", b, "Oui", true);
}
static void trash(void) {
	if (!nsel() || ops_busy() || read_only()) return;
	if (any_guarded()) { say(true, "BeretOS a besoin de cet élément."); return; }
	ops_trash_dirs();
	char p[PATH_MAX];
	if (in_trash() || access(TRASH_F, W_OK) || (full(p, first_sel()) && !strncmp(p, "/tmp/", 5))) { confirm_delete(); return; } // pas de corbeille possible
	int i = first_sel(), k;
	char **v = selected(&k);
	start(OP_TRASH, v, k, NULL);
	if (i >= 0) cur = i;
}
void fx_note(bool bad, const char *msg) { note_bad = bad; snprintf(note, sizeof note, "%s", msg); if (win) wm_damage(win->r); }
void fx_changed(const char *show_) {
	if (!win || !win->open) return;
	struct stat s;
	if (zip_show[0] && !ops_busy()) { // extraction finie : on montre le dossier
		char p[PATH_MAX];
		strcpy(p, zip_show);
		zip_show[0] = 0;
		if (!stat(p, &s) && S_ISDIR(s.st_mode)) { go(win, p, NULL); return; }
	}
	if (deep) { search_stop(); query[0] = 0; }
	reload(show_);
}

// --- saisie ---------------------------------------------------------------------------
static void edit_set(const char *s, int from, int to) {
	snprintf(edit.s, sizeof edit.s, "%s", s);
	int l = strlen(edit.s);
	edit.anc = iclamp(from, 0, l); edit.cur = iclamp(to < 0 ? l : to, 0, l);
}
static int left_of(int i) { while (i > 0 && (edit.s[--i] & 0xc0) == 0x80) {} return i; }
static int right_of(int i) { if (edit.s[i]) do i++; while ((edit.s[i] & 0xc0) == 0x80); return i; }
static void edit_put(const char *s, size_t k, size_t max) { // remplace la selection
	int a = imin(edit.anc, edit.cur), b = imax(edit.anc, edit.cur);
	size_t l = strlen(edit.s);
	if (l - (b - a) + k >= max) return;
	memmove(edit.s + a + k, edit.s + b, l - b + 1);
	memcpy(edit.s + a, s, k);
	edit.cur = edit.anc = a + k;
}
static bool edit_key(Key k, size_t max) {
	bool ctrl = k.mods & M_CTRL, shift = k.mods & M_SHIFT;
	uint32_t s = lower_sym(k.sym);
	int a = imin(edit.anc, edit.cur), b = imax(edit.anc, edit.cur);
	if (s == XKB_KEY_Left) edit.cur = a != b && !shift ? a : left_of(edit.cur);
	else if (s == XKB_KEY_Right) edit.cur = a != b && !shift ? b : right_of(edit.cur);
	else if (s == XKB_KEY_Home) edit.cur = 0;
	else if (s == XKB_KEY_End) edit.cur = strlen(edit.s);
	else if (ctrl && s == XKB_KEY_a) { edit.anc = 0; edit.cur = strlen(edit.s); return true; }
	else if (s == XKB_KEY_BackSpace || s == XKB_KEY_Delete) {
		if (a == b) {
			if (s == XKB_KEY_Delete) edit.anc = right_of(edit.cur);
			else if (ctrl) { int i = edit.cur; while (i && strchr(" /", edit.s[i - 1])) i--; while (i && !strchr(" /", edit.s[i - 1])) i--; edit.anc = i; }
			else edit.anc = left_of(edit.cur);
		}
		edit_put("", 0, max);
		return true;
	} else if (ctrl && (s == XKB_KEY_c || s == XKB_KEY_x)) {
		if (a != b) { clip_set(edit.s + a, b - a); if (s == XKB_KEY_x) edit_put("", 0, max); }
		return true;
	} else if (ctrl && s == XKB_KEY_v) { edit_put(clip_get(), strcspn(clip_get(), "\r\n"), max); return true; }
	else if (k.cp >= 32 && k.cp != 127 && !ctrl && !(k.mods & M_ALT)) {
		char u[8];
		edit_put(u, utf8_put(u, k.cp), max);
		return true;
	} else return false;
	if (!shift) edit.anc = edit.cur;
	return true;
}

// --- renommer, creer --------------------------------------------------------------------
static void rename_start(Win *w) {
	int i = first_sel();
	char p[PATH_MAX];
	if (!full(p, i)) return;
	if (ops_guarded(p) || in_trash() || read_only()) { say(true, "Cet élément ne se renomme pas."); return; }
	cur = i;
	input = 1;
	const char *d = strrchr(ent[i].name, '.');
	edit_set(ent[i].name, 0, !ent[i].isdir && d && d != ent[i].name ? d - ent[i].name : -1); // le nom sans l'extension, comme Windows
	show_item(w, i);
}
static int put_name(const char *from, const char *to) {
	if (!renameat2(AT_FDCWD, from, AT_FDCWD, to, RENAME_NOREPLACE)) return 0;
	struct stat s;
	if (errno != EINVAL && errno != ENOSYS) return -1;
	if (!lstat(to, &s)) { errno = EEXIST; return -1; }
	return rename(from, to);
}
static bool good_name(const char *s) { return s[0] && !strchr(s, '/') && strcmp(s, ".") && strcmp(s, "..") && strlen(s) <= NAME_MAX; }
static void rename_apply(const char *name) {
	char p[PATH_MAX], q[PATH_MAX], dir[PATH_MAX], keep[PATH_MAX];
	if (!full(q, cur)) return;
	if (!strcmp(name, ent[cur].name)) return;
	path_dir(dir, q);
	if (!good_name(name) || !path_join(p, dir, name)) { say(true, "Un nom ne peut pas être vide ni contenir de barre oblique."); return; }
	if (nsel() > 1) { // plusieurs : « nom (1) », « nom (2) »
		char stem[NAME_MAX + 1], *dot;
		snprintf(stem, sizeof stem, "%s", name);
		if ((dot = strrchr(stem, '.')) && dot != stem) *dot = 0;
		int k = 0;
		for (int i = 0; i < n_ent; i++) {
			if (!ent[i].sel || !full(q, i) || ops_guarded(q)) continue;
			const char *ext = ent[i].isdir ? NULL : strrchr(ent[i].name, '.');
			char nn[NAME_MAX + 32];
			do snprintf(nn, sizeof nn, "%.200s (%d)%.40s", stem, ++k, ext && ext != ent[i].name ? ext : "");
			while (path_join(p, path, nn) && !access(p, F_OK) && k < 100000);
			if (put_name(q, p)) say(true, "Échec : %s", strerror(errno)); else ops_note(q, p);
		}
		reload(NULL);
		return;
	}
	strcpy(keep, p);
	if (put_name(q, p)) { say(true, "%s", errno == EEXIST ? "Ce nom est déjà pris ici." : errno == ENOENT ? "Cet élément n'existe plus." : "Impossible de renommer."); reload(NULL); return; }
	ops_note(q, p);
	note[0] = 0;
	reload(keep);
}
static void commit(Win *w) {
	int mode = input;
	input = 0;
	if (mode == 2) {
		char p[PATH_MAX];
		struct stat s;
		snprintf(p, sizeof p, "%s", edit.s);
		size_t l = strlen(p);
		while (l > 1 && p[l - 1] == '/') p[--l] = 0;
		if (!strcasecmp(p, "Accueil")) go(w, V_HOME, NULL);
		else if (!strcasecmp(p, "Ce PC")) go(w, V_PC, NULL);
		else if (!strcasecmp(p, "Corbeille")) go(w, TRASH_F, NULL);
		else if (p[0] == '/' && !stat(p, &s)) {
			if (S_ISDIR(s.st_mode)) go(w, p, NULL); else { const char *why = open_path(p, O_AUTO); if (why) say(true, "%s", why); }
		} else say(true, "Ce chemin n'existe pas.");
	} else if (mode == 1) rename_apply(edit.s);
}
static void create(Win *w, bool dir) {
	char p[PATH_MAX];
	struct stat s;
	if (!writable_here(path)) return;
	if (deep || query[0]) { search_stop(); query[0] = 0; }
	const char *base_ = dir ? "Nouveau dossier" : "Nouveau document texte.txt";
	if (!path_join(p, path, base_)) return;
	for (int i = 2; !lstat(p, &s) && i < 1000; i++) { // « Nouveau dossier (2) »
		char nm[128];
		if (dir) snprintf(nm, sizeof nm, "Nouveau dossier (%d)", i); else snprintf(nm, sizeof nm, "Nouveau document texte (%d).txt", i);
		if (!path_join(p, path, nm)) return;
	}
	int fd = dir ? mkdir(p, 0755) : open(p, O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0644);
	if (fd < 0) { say(true, "Création impossible : %s", errno == ENOSPC ? "disque plein" : strerror(errno)); return; }
	if (!dir) close(fd);
	if (!stat(path, &s) && lchown(p, s.st_uid, s.st_gid)) {} // au meme proprietaire que le dossier
	ops_note(NULL, p);
	note[0] = 0;
	load(p);
	rename_start(w);
}

// --- ouvrir et commandes ------------------------------------------------------------------
// Un fichier d'une archive : sorti dans un dossier provisoire, puis ouvert.
static struct { char arc[PATH_MAX], inner[PATH_MAX], dir[40]; int how; volatile int *shm; } zo;
static void zo_work(void) {
	ZipJob j = {&zo.shm[0], &zo.shm[1], &zo.shm[2], NULL, NULL, NULL};
	if (!zip_extract(zo.arc, zo.inner, zo.dir, &j)) zo.shm[2] = 1;
}
static void zo_done(char *out, int status, int arg) {
	(void)out; (void)arg;
	char p[PATH_MAX];
	path_join(p, zo.dir, path_base(zo.inner));
	const char *why = status || zo.shm[2] || access(p, R_OK) ? "Impossible d'ouvrir ce fichier de l'archive." : (chmod(p, 0444), open_path(p, zo.how));
	if (why) fx_note(true, why); else fx_note(false, "");
}
static void zip_open(const char *p, int how) {
	if (!zip_split(p, zo.arc, zo.inner)) return;
	ZEnt *v;
	uint64_t bytes = 0;
	int n = zip_list(zo.arc, &v), why = n < 0 ? -1 : zip_check(v, n, zo.inner, &bytes);
	if (n >= 0) zip_free(v, n);
	if (why || bytes > 200 << 20) { say(true, why == ZIP_LOCKED ? "Protégé par un mot de passe : utilisez « Extraire tout »." : "Utilisez « Extraire tout » pour ce fichier."); return; }
	if (!zo.shm) { void *m = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0); if (m == MAP_FAILED) return; zo.shm = m; }
	memset((void *)zo.shm, 0, 3 * sizeof *zo.shm);
	strcpy(zo.dir, "/tmp/zip-XXXXXX");
	if (!mkdtemp(zo.dir)) return;
	chmod(zo.dir, 0755);
	zo.how = how;
	say(false, "Ouverture…");
	job_call(zo_work, zo_done, 0);
}
// « Extraire tout » : la boite de Windows 11, dans la fenetre.
static char xarc[PATH_MAX];
static void extract_ask(const char *arc) {
	char dir[PATH_MAX];
	snprintf(xarc, sizeof xarc, "%s", arc);
	snprintf(dir, sizeof dir, "%s", arc);
	char *d = strrchr(dir, '.');
	if (d && d > strrchr(dir, '/') + 1) *d = 0;
	if ((d = strrchr(dir, '.')) && !strcasecmp(d, ".tar")) *d = 0;
	xopen = true; input = 4;
	edit_set(dir, strlen(dir) - strlen(path_base(dir)), -1);
}
static void extract_go(void) {
	char dir[PATH_MAX], *one = xarc;
	snprintf(dir, sizeof dir, "%s", edit.s);
	size_t l = strlen(dir);
	while (l > 1 && dir[l - 1] == '/') dir[--l] = 0;
	struct stat s;
	if (dir[0] != '/' || zip_split(dir, NULL, NULL) || (!stat(dir, &s) && !S_ISDIR(s.st_mode))) { say(true, "Choisissez un dossier."); return; }
	xopen = false; input = 0;
	if (xshow) strcpy(zip_show, dir); else zip_show[0] = 0;
	start(OP_EXTRACT, &one, 1, dir);
}
static void open_item(Win *w, int i, int how) {
	char p[PATH_MAX];
	if (!full(p, i)) return;
	if (in_trash()) { char *one = p; props_open(&one, 1); return; }
	struct stat s;
	if (zipped) { if (ent[i].isdir) go(w, p, NULL); else zip_open(p, how); return; }
	if (stat(p, &s)) { say(true, "Cet élément n'existe plus."); reload(NULL); return; }
	if (S_ISDIR(s.st_mode) || (how == O_AUTO && zip_name(p))) { go(w, p, NULL); return; }
	const char *why = open_path(p, how);
	if (why) say(true, "%s", why);
}
static void open_sel(Win *w) {
	int k = nsel(), i = first_sel();
	if (i < 0) return;
	if (ent[i].isdir) { open_item(w, i, O_AUTO); return; }
	if (k > 8) { say(true, "Huit fichiers au plus à la fois."); return; }
	int *v = malloc(k * sizeof *v), m = 0;
	for (int j = 0; v && j < n_ent; j++) if (ent[j].sel && !ent[j].isdir) v[m++] = j;
	for (int j = 0; j < m; j++) open_item(w, v[j], O_AUTO);
	free(v);
}
static int with_how[10];
static void entry(const char *label, const char *key_, int icon_, int cmd, bool en) {
	if (!label) { menu_add(&menu, NULL, 0, false); return; }
	menu_add(&menu, label, cmd, en);
	if (icon_ >= 0) menu_icon(&menu, icon_);
	if (key_) menu_keys(&menu, key_);
}
static void with_entry(const char *label, int how, int cur_how, int *k) {
	with_how[*k] = how;
	menu_add(&menu, label, C_WITH + (*k)++, true);
	menu_check(&menu, cur_how == how);
}
static void with_menu(int i) { // les applications qui savent ouvrir ce fichier
	int t = ent[i].type, how = t >= 0 ? ftype_at(t)->open : O_AUTO, k = 0;
	if (image_name(ent[i].name)) with_entry("Photos", O_VIEW, how, &k);
	if (how == O_EXE) with_entry("Programme Windows", O_EXE, how, &k);
	with_entry("Bloc-notes", O_TEXT, how, &k);
	with_entry("Firefox", O_WEB, how, &k);
	if (magasin_installe("vscode")) with_entry("VS Code", O_CODE, how, &k);
	if (how == O_OFFICE || magasin_installe("libreoffice")) with_entry("LibreOffice", O_OFFICE, how, &k);
	if (how == O_VLC || magasin_installe("vlc")) with_entry("VLC", O_VLC, how, &k);
	if (how == O_GIMP || magasin_installe("gimp")) with_entry("GIMP", O_GIMP, how, &k);
}
static void sub(const char *label, int icon_, int cmd, bool en);
static void sub_fill(int cmd) {
#define S_(label, c, m) do { entry(label, NULL, -1, c, true); menu_check(&menu, m); } while (0)
	if (cmd == M_SORT) {
		static const char *const l[K_N] = {"Nom", "Emplacement", "Modifié le", "Type", "Taille"};
		for (int k = 0; k < K_N; k++) if (k != K_WHERE || deep) S_(l[k], C_SORT + k, sortk == k);
		entry(NULL, NULL, -1, 0, false);
		S_("Croissant", C_ASC, !desc);
		S_("Décroissant", C_DESC, desc);
		entry(NULL, NULL, -1, 0, false);
		sub("Regrouper par", I_SORT, M_GROUP, !is_virtual(path));
	} else if (cmd == M_GROUP) {
		static const char *const g[GR_N] = {"Aucun", "Nom", "Modifié le", "Type", "Taille"};
		for (int k = 0; k < GR_N; k++) S_(g[k], C_GROUP + k, groupk == k);
	} else if (cmd == M_VIEW) {
		static const struct { const char *l; int v; } m[] = {{"Très grandes icônes", V_XL}, {"Grandes icônes", V_BIG}, {"Icônes moyennes", V_MEDIUM}, {"Petites icônes", V_SMALL}, {"Liste", V_LIST}, {"Détails", V_DETAILS}, {"Mosaïques", V_TILES}, {"Contenu", V_CONTENT}};
		for (int k = 0; k < V_N; k++) S_(m[k].l, C_VIEW + m[k].v, view_mode == m[k].v);
		entry(NULL, NULL, -1, 0, false);
		S_("Volet d'aperçu", C_PREVIEW, pane == P_PREVIEW);
		S_("Volet de détails", C_DETAILS, pane == P_DETAILS);
		entry(NULL, NULL, -1, 0, false);
		S_("Éléments masqués", C_HIDDEN, hidden);
	} else if (cmd == M_NEW) {
		entry("Dossier", NULL, I_FOLDER, C_NEWDIR, true);
		entry("Document texte", NULL, I_FILE, C_NEWFILE, true);
	} else if (cmd == M_MORE) {
		entry("Sélectionner tout", "Ctrl+A", -1, C_ALL_SEL, n_ent > 0);
		entry("Ne rien sélectionner", NULL, -1, C_NONE_SEL, nsel() > 0);
		entry("Inverser la sélection", NULL, -1, C_INVERT, n_ent > 0);
		entry(NULL, NULL, -1, 0, false);
		entry(ops_undo_name() ? "Annuler la dernière action" : "Annuler", "Ctrl+Z", -1, C_UNDO, ops_undo_name() != NULL);
		entry("Ouvrir le Terminal ici", NULL, -1, C_TERM, !fixed_view());
		entry("Propriétés", NULL, -1, C_PROPS, !is_virtual(path));
	}
#undef S_
}
static void sub(const char *label, int icon_, int cmd, bool en) {
	menu_sub(&menu, label, en);
	menu_icon(&menu, icon_);
	if (cmd == M_OPENWITH) with_menu(first_sel()); else sub_fill(cmd);
	menu_end(&menu);
}
static void quick(int icon_, int cmd, bool en, const char *label) { menu_top(&menu, icon_, label, cmd, en); }
static void separator(void) { menu_add(&menu, NULL, 0, false); }
static void context(int x, int y) { // menu contextuel : rangee d'icones puis liste
	int k = nsel(), i = first_sel();
	bool one = k == 1, tr = in_trash(), busy = ops_busy(), here = writable_here(path);
	menu_open(&menu, x, y);
	if (tr) {
		if (k) {
			entry("Restaurer", NULL, I_RESTOREF, C_RESTORE, !busy);
			entry("Supprimer définitivement", "Suppr", I_TRASH, C_DELETE, !busy);
			entry("Propriétés", "Alt+Entrée", I_FILE, C_PROPS, true);
		} else {
			entry("Vider la corbeille", NULL, I_TRASH, C_EMPTY, n_ent && !busy);
			entry("Actualiser", "F5", I_RESTART, C_REFRESH, true);
		}
		return;
	}
	if (zipped) {
		if (k) {
			entry("Ouvrir", "Entrée", I_FOLDER, C_OPEN, true);
			entry("Copier", "Ctrl+C", I_COPY, C_COPY, true);
		}
		entry("Extraire tout", NULL, I_ARCHIVE, C_EXTRACT, !busy);
		return;
	}
	if (k && !strcmp(path, V_PC)) {
		entry("Ouvrir", "Entrée", I_FOLDER, C_OPEN, one);
		entry("Ouvrir dans un nouvel onglet", NULL, I_ADD, C_OPENTAB, one);
		entry("Propriétés", "Alt+Entrée", I_FILE, C_PROPS, one);
		return;
	}
	if (k) {
		char p[PATH_MAX];
		bool g = any_guarded(), isdir = ent[i].isdir;
		quick(I_CUT, C_CUT, !g && here, "Couper");
		quick(I_COPY, C_COPY, true, "Copier");
		if (isdir && one) quick(I_PASTE, C_PASTE + 1000, presse_liste(NULL, NULL) && !busy, "Coller");
		quick(I_RENAME, C_RENAME, !g && here, "Renommer");
		quick(I_TRASH, C_TRASH, !g && !busy && !fixed_view(), "Supprimer");
		entry("Ouvrir", "Entrée", isdir ? I_FOLDER : I_APP, C_OPEN, true);
		if (isdir && one) entry("Ouvrir dans un nouvel onglet", NULL, I_ADD, C_OPENTAB, true);
		if (!isdir && one) sub("Ouvrir avec", I_APP, M_OPENWITH, true);
		if (one && full(p, i) && (deep || !strcmp(path, V_HOME))) entry("Ouvrir l'emplacement", NULL, I_FOLDER, C_LOCATION, true);
		if (isdir && one && full(p, i)) {
			if (pinned_at(p) >= 0) entry("Retirer de l'accès rapide", NULL, I_CLOSE, C_UNPIN, true);
			else entry("Épingler à l'accès rapide", NULL, I_ADD, C_PIN, true);
		}
		separator();
		int t = one && !isdir ? ent[i].type : -1;
		if (t >= 0 && ftype_at(t)->open == O_ARCH) entry("Extraire tout", NULL, I_ARCHIVE, C_EXTRACT, !busy && here);
		entry("Compresser en fichier ZIP", NULL, I_ARCHIVE, C_ZIP, !busy && here);
		entry("Copier en tant que chemin d'accès", NULL, I_COPY, C_COPYPATH, one);
		if (isdir && one) entry("Ouvrir dans le Terminal", NULL, I_TERM, C_TERM, true);
		separator();
		entry("Propriétés", "Alt+Entrée", I_FILE, C_PROPS, true);
	} else {
		sub("Affichage", I_LIST, M_VIEW, !fixed_view());
		sub("Trier par", I_DOWN, M_SORT, !fixed_view());
		entry("Actualiser", "F5", I_RESTART, C_REFRESH, true);
		separator();
		entry("Coller", "Ctrl+V", I_PASTE, C_PASTE, presse_liste(NULL, NULL) && !busy && here);
		if (ops_undo_name()) entry("Annuler", "Ctrl+Z", I_RESTOREF, C_UNDO, !busy);
		sub("Nouveau", I_ADD, M_NEW, here);
		separator();
		entry("Ouvrir dans le Terminal", NULL, I_TERM, C_TERM, !fixed_view());
		entry("Propriétés", "Alt+Entrée", I_FILE, C_PROPS, !is_virtual(path));
	}
}
static void side_context(int i, int x, int y) {
	if (i < 0 || i >= nplaces) return;
	menu_open(&menu, x, y);
	static char target[PATH_MAX];
	strcpy(target, places[i].path);
	entry("Ouvrir", NULL, I_FOLDER, 1000 + i, true);
	entry("Ouvrir dans un nouvel onglet", NULL, I_ADD, 2000 + i, true);
	if (places[i].pinned) entry("Retirer de l'accès rapide", NULL, I_CLOSE, 3000 + i, true);
	else if (places[i].path[0] == '/' && !places[i].eject && places[i].depth) entry("Épingler à l'accès rapide", NULL, I_ADD, 5000 + i, true);
	if (places[i].eject) entry("Éjecter", NULL, I_UP, 4000 + i, true);
	if (!strcmp(places[i].path, TRASH_F)) entry("Vider la corbeille", NULL, I_TRASH, C_EMPTY, !ops_busy());
}
static void props(void) {
	int k;
	char **v = selected(&k);
	if (k) props_open(v, k);
	else if (!is_virtual(path)) { char *one = path; props_open(&one, 1); }
}
static void command(Win *w, int c) {
	char p[PATH_MAX];
	int i = first_sel(), k;
	if (c >= 5000) { if (c - 5000 < nplaces) { snprintf(p, sizeof p, "%s", places[c - 5000].path); pin(p, true); } return; }
	if (c >= 4000) { if (c - 4000 < nplaces) eject(w, places[c - 4000].path); return; }
	if (c >= 3000) { if (c - 3000 < nplaces) pin(places[c - 3000].path, false); return; }
	if (c >= 2000) { if (c - 2000 < nplaces && usb_ready(w, places[c - 2000].path)) tab_new(w, places[c - 2000].path); return; }
	if (c == 1000 + C_PASTE) { if (full(p, i) && ent[i].isdir) paste(p); return; }
	if (c >= 1000) { if (c - 1000 < nplaces) go(w, places[c - 1000].path, NULL); return; }
	if (c >= C_WITH) { if (i >= 0 && c - C_WITH < 10) open_item(w, i, with_how[c - C_WITH]); return; }
	if (c >= C_VIEW) { view_mode = c - C_VIEW; w->scroll = 0; show_item(w, cur); return; }
	if (c >= C_GROUP && c < C_GROUP + GR_N) { groupk = c - C_GROUP; reload(NULL); return; }
	if (c == C_ASC || c == C_DESC) { desc = c == C_DESC; reload(NULL); return; }
	if (c >= C_SORT) { sortk = c - C_SORT; reload(NULL); return; }
	switch (c) {
	case C_OPEN: open_sel(w); break;
	case C_OPENTAB: if (full(p, i) && ent[i].isdir) tab_new(w, p); break;
	case C_TERM: if (i >= 0 && ent[i].isdir && full(p, i)) terminal_open_at(p); else if (!is_virtual(path)) terminal_open_at(path); break;
	case C_CUT: hold(true); break;
	case C_COPY: hold(false); break;
	case C_PASTE: paste(path); break;
	case C_RENAME: rename_start(w); break;
	case C_TRASH: trash(); break;
	case C_DELETE: confirm_delete(); break;
	case C_NEWDIR: create(w, true); break;
	case C_NEWFILE: create(w, false); break;
	case C_REFRESH: note[0] = 0; places_load(); if (deep) search_deep(); else reload(NULL); break;
	case C_HIDDEN: hidden = !hidden; reload(NULL); break;
	case C_PREVIEW: pane = pane == P_PREVIEW ? P_NONE : P_PREVIEW; show_item(w, cur); break;
	case C_DETAILS: pane = pane == P_DETAILS ? P_NONE : P_DETAILS; show_item(w, cur); break;
	case C_PROPS: props(); break;
	case C_RESTORE: { char **v = selected(&k); if (in_trash()) start(OP_RESTORE, v, k, NULL); break; }
	case C_EMPTY: ask_open(&ask, C_EMPTY, "Vider la corbeille", "Voulez-vous vraiment effacer pour de bon\ntout le contenu de la Corbeille ?", "Oui", true); break;
	case C_EXTRACT: { char arc[PATH_MAX]; if (zipped && zip_split(path, arc, NULL)) extract_ask(arc); else if (full(p, i)) extract_ask(p); break; }
	case C_ZIP: {
		char **v = selected(&k), dir[PATH_MAX];
		if (!k) break;
		path_dir(dir, v[0]);
		start(OP_ZIP, v, k, dir);
		break;
	}
	case C_UNDO: if (!ops_busy() && !ops_undo()) say(false, "Rien à annuler."); break;
	case C_PIN: if (full(p, i)) pin(p, true); break;
	case C_UNPIN: if (full(p, i)) { pin(p, false); reload(NULL); } break;
	case C_COPYPATH: if (full(p, i)) clip_set(p, strlen(p)); break;
	case C_LOCATION: if (full(p, i)) { char dir[PATH_MAX]; path_dir(dir, p); go(w, dir, p); } break;
	case C_ALL_SEL: for (int j = 0; j < n_ent; j++) ent[j].sel = true; break;
	case C_NONE_SEL: select_only(-1); break;
	case C_INVERT: for (int j = 0; j < n_ent; j++) ent[j].sel = !ent[j].sel; break;
	}
}
static void open_menu_at(int cmd, Rect b) { // boutons de la barre de commandes
	menu_open(&menu, b.x, b.y + b.h + 4);
	sub_fill(cmd);
}
static void confirm(int kind) {
	if (kind == C_DELETE) { int k; char **v = selected(&k); start(OP_DELETE, v, k, NULL); }
	if (kind == C_EMPTY) { ops_trash_dirs(); char *one = TRASH_F; start(OP_EMPTY, &one, 1, NULL); }
}

// --- clics sur les zones ----------------------------------------------------------------
static Rect zone_of(Win *w, int id, int arg) {
	for (int i = 0; i < w->nzones; i++) if (w->zones[i].id == id && w->zones[i].arg == arg) return w->zones[i].r;
	return rect(w->r.x + 20, w->r.y + 80, 0, 0);
}
static void action(Win *w, int id, int arg) {
	if (id == Z_ASK) { int kind = ask.kind; if (ask_pick(&ask, arg) == A_OK) confirm(kind); return; }
	if (id == Z_MENU) { int c = menu_pick(&menu, arg); if (c) command(w, c); return; }
	if (id == Z_INPUT) return;
	if (xopen) {
		if (id == Z_XOK) extract_go();
		if (id == Z_XNO) xopen = false, input = 0;
		if (id == Z_XSHOW) xshow = !xshow;
		return;
	}
	menu.on = false;
	if (input == 1 || (input == 2 && id != Z_PATH)) commit(w);
	if (input == 3 && id != Z_SEARCH && id != Z_SEARCHX) input = 0;
	switch (id) {
	case Z_NAV: if (arg == 2) up(w); else if (arg == 3) command(w, C_REFRESH); else travel(w, arg == 0); break;
	case Z_CRUMB: case Z_CRUMBH: { // arg : longueur du chemin ; 0 : Accueil ou Ce PC selon le dossier
		char p[PATH_MAX];
		if (arg < 0) go(w, arg == -1 ? V_PC : V_HOME, NULL);
		else { snprintf(p, sizeof p, "%.*s", imax(1, arg), path); go(w, p, NULL); }
		break;
	}
	case Z_PATH: if (input != 2) { input = 2; const char *p = is_virtual(path) ? title_of(path) : path; edit_set(p, 0, -1); } break;
	case Z_SEARCH: if (input != 3) { input = 3; edit_set(query, strlen(query), -1); } break;
	case Z_SEARCHX: search_stop(); query[0] = 0; input = 0; reload(NULL); break;
	case Z_SORT:
		if (arg == sortk) desc = !desc; else { sortk = arg; desc = arg == K_DATE || arg == K_SIZE; }
		reload(NULL);
		break;
	case Z_CMD:
		if (arg >= M_NEW && arg <= M_MORE) open_menu_at(arg, zone_of(w, Z_CMD, arg));
		else command(w, arg);
		break;
	case Z_VIEWBTN: view_mode = arg; w->scroll = 0; show_item(w, cur); break;
	case Z_TABNEW: tab_new(w, V_HOME); break;
	case Z_TABX: tab_close(w, arg); break;
	case Z_TAB: tab_go(w, arg); break;
	case Z_ROW: if (arg < n_ent) { select_only(arg); open_item(w, arg, O_AUTO); } break; // Entree sur la zone au clavier
	case Z_SIDEH: if (arg < nplaces) go(w, places[arg].path, NULL); break;
	case Z_TWIST:
		if (arg < nplaces) { char p[PATH_MAX]; snprintf(p, sizeof p, "%s", places[arg].path); if (usb_ready(w, p)) { toggle(p); places_load(); } }
		break;
	case Z_EJECT: if (arg < nplaces) eject(w, places[arg].path); break;
	}
}

// --- souris : selection, rectangle, glisser-deposer, colonnes ---------------------------------
static int zone_at(Win *w, int x, int y, int *arg) {
	for (int i = w->nzones - 1; i >= 0; i--) if (inside(w->zones[i].r, x, y)) { *arg = w->zones[i].arg; return w->zones[i].id; }
	return 0;
}
static void drop_reset(void) { drop_item = drop_side = drop_crumb = drop_tab = -1; }
static bool drop_target(Win *w, char *out) { // dossier sous la souris
	drop_reset();
	int arg = 0, id = zone_at(w, mouse_x, mouse_y, &arg);
	if (inside(listr, mouse_x, mouse_y)) {
		int i = item_at(w, mouse_x, mouse_y);
		if (i >= 0 && ent[i].isdir && !ent[i].sel && full(out, i)) { drop_item = i; return true; }
		return false; // dans le vide : deja ici
	}
	if (id == Z_SIDEH && arg < nplaces && strcmp(places[arg].path, path) && places[arg].path[0] == '/') { drop_side = arg; strcpy(out, places[arg].path); return true; }
	if (id == Z_CRUMBH && arg > 0) { snprintf(out, PATH_MAX, "%.*s", arg, path); if (strcmp(out, path)) { drop_crumb = arg; return true; } }
	if ((id == Z_TABH || id == Z_TAB) && arg < ntab && arg != at_tab && tab_path(arg)[0] == '/') { drop_tab = arg; strcpy(out, tab_path(arg)); return true; }
	return false;
}
static bool other_disk(const char *a, const char *b) { struct stat x, y; return !stat(a, &x) && !stat(b, &y) && x.st_dev != y.st_dev; }
static void drop(Win *w) {
	char to[PATH_MAX];
	if (!drop_target(w, to)) return;
	int k;
	char **v = selected(&k);
	if (!k) return;
	if (!strcmp(to, TRASH_F)) { trash(); return; }
	if (zip_split(to, NULL, NULL)) return;
	bool copy = drop_copy || in_trash() || zipped;
	if (in_trash()) { say(true, "Utilisez « Restaurer »."); return; }
	if (!copy && any_guarded()) { say(true, "BeretOS a besoin de cet élément à sa place."); return; }
	start(copy ? OP_COPY : OP_MOVE, v, k, to);
}
static void band_update(Win *w) {
	if (mouse_y > listr.y + listr.h && !sideways_()) w->scroll = imin(w->scroll_max, w->scroll + 24);
	if (mouse_y < listr.y && !sideways_()) w->scroll = imax(0, w->scroll - 24);
	int sx = sideways_() ? w->scroll : 0, sy = sideways_() ? 0 : w->scroll;
	int x = iclamp(mouse_x, listr.x, listr.x + listr.w) + sx, y = iclamp(mouse_y, listr.y, listr.y + listr.h) + sy;
	Rect r = rect(imin(x, band_x), imin(y, band_y), abs(x - band_x) + 1, abs(y - band_y) + 1);
	band = rect(r.x - sx, r.y - sy, r.w, r.h);
	for (int i = 0; i < n_ent; i++) {
		Rect it = item_rect(w, i);
		if (view_mode == V_BIG || view_mode == V_XL || view_mode == V_MEDIUM) it = inset(it, 8);
		bool in = !empty(intersect(it, band));
		ent[i].sel = i < nband_was && band_was[i] ? !in : in;
		if (in) cur = i;
	}
}
static void mouse(Win *w, int x, int y, int what) {
	static double last;
	static int last_i = -1;
	win = w;
	if (ask.on) return;
	if (what == MS_UP) {
		if (drag == 2) drop(w);
		else if (drag == 1 && press_keep && press_item >= 0 && press_item < n_ent) select_only(press_item);
		drag = 0; drop_reset(); band = rect(0, 0, 0, 0);
		wm_damage(w->r);
		return;
	}
	if (what == MS_MOVE) {
		if (drag == 1 && press_item >= 0 && abs(x - press_x) + abs(y - press_y) > 8 && !fixed_view()) drag = 2;
		if (drag == 2) { // Ctrl : copier ; Maj : deplacer ; sinon copier seulement vers un autre disque, comme Windows
			char to[PATH_MAX], from[PATH_MAX];
			int m = held_mods();
			drop_copy = m & M_CTRL;
			if (drop_target(w, to) && !(m & (M_CTRL | M_SHIFT)) && full(from, first_sel())) drop_copy = other_disk(from, to);
		}
		else if (drag == 3) band_update(w);
		else if (drag == 4) colw[col_drag] = iclamp(col_start + x - press_x, col_drag == K_NAME ? 160 : 60, 640);
		if (drag >= 2) wm_damage(w->r);
		return;
	}
	drag = 0;
	int arg = 0, id = zone_at(w, x, y, &arg);
	if (xopen) return; // la boite ne laisse passer que ses boutons
	if (what == MS_RIGHT) {
		if (input) commit(w);
		if (id == Z_MENU && arg == -1) menu.on = false;
		if (id == Z_SIDEH) side_context(arg, x, y);
		else if (inside(listr, x, y)) {
			int i = item_at(w, x, y);
			if (i < 0) select_only(-1); else if (!ent[i].sel) select_only(i); else cur = i;
			context(x, y);
		} else menu.on = false;
		wm_damage(w->r);
		return;
	}
	menu.on = false;
	if (id == (Z_COLSEP | UI_DRAG)) { drag = 4; col_drag = arg; press_x = x; col_start = colw[arg]; int c[K_N], wd[K_N], k = columns_of(c, wd, listr.w - 16); for (int i = 0; i < k; i++) if (c[i] == arg) col_start = wd[i]; return; }
	if (input) commit(w);
	if (input == 0 && id == Z_SIDEH) { if (arg < nplaces) go(w, places[arg].path, NULL); return; }
	if (id == Z_CRUMBH) { if (arg < 0) go(w, arg == -1 ? V_PC : V_HOME, NULL); else { char p[PATH_MAX]; snprintf(p, sizeof p, "%.*s", imax(1, arg), path); go(w, p, NULL); } return; }
	if (!inside(listr, x, y)) { wm_damage(w->r); return; }
	int i = item_at(w, x, y), m = held_mods();
	note[0] = 0;
	press_x = x; press_y = y; press_item = i; press_keep = false;
	if (i >= 0) {
		if (!m && last_i == i && now() - last < 0.45) { last_i = -1; open_item(w, i, O_AUTO); wm_damage(w->r); return; }
		last_i = m ? -1 : i; last = now();
		if (m & M_SHIFT) select_range(i, m & M_CTRL);
		else if (m & M_CTRL) { ent[i].sel = !ent[i].sel; cur = anchor = i; }
		else if (ent[i].sel) { press_keep = true; cur = anchor = i; }
		else select_only(i);
		if (ent[i].sel) drag = 1;
	} else { // dans le vide : rectangle de selection
		last_i = -1;
		if (!(m & M_CTRL)) select_only(-1);
		free(band_was);
		nband_was = n_ent;
		band_was = calloc(n_ent + 1, sizeof *band_was);
		if (!band_was) nband_was = 0;
		for (int j = 0; j < nband_was; j++) band_was[j] = ent[j].sel;
		band_x = x + (sideways_() ? w->scroll : 0); band_y = y + (sideways_() ? 0 : w->scroll);
		band = rect(x, y, 0, 0);
		drag = 3;
	}
	wm_damage(w->r);
}

// --- clavier ---------------------------------------------------------------------------
static void move_cur(Win *w, int to, int mods) {
	if (!n_ent) return;
	to = iclamp(to, 0, n_ent - 1);
	if (mods & M_SHIFT) select_range(to, false); else if (mods & M_CTRL) cur = to; else select_only(to);
	show_item(w, to);
}
static int step_of(Win *w, int dx, int dy) { // fleches selon la disposition
	if (cur < 0) return 0;
	Rect a = item_rect(w, cur);
	if (dx) {
		if ((view_mode == V_DETAILS || view_mode == V_CONTENT) && !fixed_view()) return cur;
		for (int i = cur + dx; i >= 0 && i < n_ent; i += dx) { Rect b = item_rect(w, i); if (b.y == a.y && (dx > 0 ? b.x > a.x : b.x < a.x)) return i; if (!sideways_()) return i; }
		return cur;
	}
	for (int i = cur + dy; i >= 0 && i < n_ent; i += dy) { Rect b = item_rect(w, i); if (sideways_() && !fixed_view()) return i; if (dy > 0 ? b.y > a.y && b.x <= a.x + a.w / 2 && b.x + b.w > a.x : b.y < a.y && b.x <= a.x && b.x + b.w > a.x) return i; }
	return dy > 0 && !fixed_view() ? n_ent - 1 : cur;
}
static bool key(Win *w, Key k) {
	bool ctrl = k.mods & M_CTRL, shift = k.mods & M_SHIFT, alt = k.mods & M_ALT;
	uint32_t s = lower_sym(k.sym);
	static char typed[64];
	static double typed_at;
	win = w;
	if (ask.on) {
		int kind = ask.kind;
		if (ask_key(&ask, k) == A_OK) confirm(kind);
	} else if (menu.on) { int c = menu_key(&menu, k); if (c > 0) command(w, c); }
	else if (xopen) {
		if (s == XKB_KEY_Return || s == XKB_KEY_KP_Enter) extract_go();
		else if (s == XKB_KEY_Escape) xopen = false, input = 0;
		else if (!edit_key(k, sizeof edit.s)) return false;
	} else if (input) {
		if (s == XKB_KEY_Return || s == XKB_KEY_KP_Enter) {
			if (input == 3) { input = 0; search_deep(); } else commit(w);
		} else if (s == XKB_KEY_Escape) { if (input == 3) { search_stop(); query[0] = 0; reload(NULL); } input = 0; }
		else if (s == XKB_KEY_Tab) return false;
		else {
			if (!edit_key(k, input == 3 ? sizeof query : input == 1 ? NAME_MAX + 1 : sizeof edit.s)) return false;
			if (input == 3 && strcmp(query, edit.s)) { // filtre au fil de la frappe
				search_stop();
				snprintf(query, sizeof query, "%s", edit.s);
				clear(); cur = -1; w->scroll = 0;
				load(NULL);
			}
		}
	} else if (alt) {
		if (s == XKB_KEY_Left) travel(w, true); else if (s == XKB_KEY_Right) travel(w, false); else if (s == XKB_KEY_Up) up(w);
		else if (s == XKB_KEY_p) command(w, shift ? C_DETAILS : C_PREVIEW);
		else if (s == XKB_KEY_Return) props(); else if (s == XKB_KEY_d) action(w, Z_PATH, 0); else return false;
	} else if (s == XKB_KEY_Escape && (searching || deep || query[0])) { search_stop(); query[0] = 0; reload(NULL); }
	else if (s == XKB_KEY_Down) move_cur(w, cur < 0 ? 0 : step_of(w, 0, 1), k.mods);
	else if (s == XKB_KEY_Up) move_cur(w, cur < 0 ? 0 : step_of(w, 0, -1), k.mods);
	else if (s == XKB_KEY_Right) move_cur(w, cur < 0 ? 0 : step_of(w, 1, 0), k.mods);
	else if (s == XKB_KEY_Left) move_cur(w, cur < 0 ? 0 : step_of(w, -1, 0), k.mods);
	else if (s == XKB_KEY_Page_Down) move_cur(w, cur + imax(1, listr.h / ROW - 1), k.mods);
	else if (s == XKB_KEY_Page_Up) move_cur(w, cur - imax(1, listr.h / ROW - 1), k.mods);
	else if (s == XKB_KEY_Home) move_cur(w, 0, k.mods);
	else if (s == XKB_KEY_End) move_cur(w, n_ent - 1, k.mods);
	else if ((s == XKB_KEY_Return || s == XKB_KEY_KP_Enter) && w->focus < 0) open_sel(w);
	else if (s == XKB_KEY_BackSpace) travel(w, true);
	else if (s == XKB_KEY_Delete) { if (shift || in_trash()) confirm_delete(); else trash(); }
	else if (s == XKB_KEY_F2) rename_start(w);
	else if (s == XKB_KEY_F5) command(w, C_REFRESH);
	else if (s == XKB_KEY_F4 || (ctrl && s == XKB_KEY_l)) action(w, Z_PATH, 0);
	else if (s == XKB_KEY_F3 || (ctrl && (s == XKB_KEY_f || s == XKB_KEY_e))) action(w, Z_SEARCH, 0);
	else if (s == XKB_KEY_Menu || (shift && s == XKB_KEY_F10)) { Rect r = cur >= 0 ? item_rect(w, cur) : listr; context(r.x + 60, iclamp(r.y + ROW, listr.y, listr.y + listr.h)); }
	else if (s == XKB_KEY_Escape) select_only(-1);
	else if (ctrl && shift && s == XKB_KEY_n) create(w, true);
	else if (ctrl && shift && k.code >= 2 && k.code <= 9) { // Ctrl+Maj+1 a 8, comme Windows
		static const int v[] = {V_XL, V_BIG, V_MEDIUM, V_SMALL, V_LIST, V_DETAILS, V_TILES, V_CONTENT};
		command(w, C_VIEW + v[k.code - 2]);
	}
	else if (ctrl && s == XKB_KEY_t) tab_new(w, V_HOME);
	else if (ctrl && s == XKB_KEY_w) { tab_close(w, at_tab); return true; }
	else if (ctrl && (s == XKB_KEY_Tab || s == XKB_KEY_ISO_Left_Tab)) tab_go(w, (at_tab + (shift ? ntab - 1 : 1)) % ntab);
	else if (ctrl && s == XKB_KEY_c) hold(false);
	else if (ctrl && s == XKB_KEY_x) hold(true);
	else if (ctrl && s == XKB_KEY_v) paste(path);
	else if (ctrl && s == XKB_KEY_z) command(w, C_UNDO);
	else if (ctrl && s == XKB_KEY_a) command(w, C_ALL_SEL);
	else if (ctrl && s == XKB_KEY_h) command(w, C_HIDDEN);
	else if (ctrl && s == XKB_KEY_space && cur >= 0) ent[cur].sel = !ent[cur].sel;
	else if (!ctrl && k.cp > 32 && k.cp != 127) { // taper pour trouver
		if (now() - typed_at > 1) typed[0] = 0;
		typed_at = now();
		size_t l = strlen(typed);
		if (l + 5 < sizeof typed) typed[l + utf8_put(typed + l, k.cp)] = 0;
		char q[160], f[NAME_MAX * 2 + 8];
		folded(q, sizeof q, typed);
		for (int i = 0; i < n_ent; i++) {
			int j = (imax(0, cur) + (l ? 0 : 1) + i) % n_ent; // une seule lettre : passe au suivant
			folded(f, sizeof f, ent_label(&ent[j]));
			if (!strncmp(f, q, strlen(q))) { select_only(j); show_item(w, j); break; }
		}
	} else return false;
	wm_damage(w->r);
	return true;
}

// --- vie de la fenetre -------------------------------------------------------------------------
static void tick(Win *w) { // relit seulement si le dossier a change
	struct stat s;
	if (ops_busy() || input || menu.on || ask.on || drag || deep) return;
	unsigned sig = disks_watch(); // une cle branchee ou retiree
	if (sig != disks_sig) {
		disks_sig = sig;
		places_load();
		if (disk_path(path) && stat(path, &s)) go_raw(w, V_PC, NULL);
		else if (!strcmp(path, V_PC)) reload(NULL);
		wm_damage(w->r);
	}
	if (is_virtual(path)) return;
	char arc[PATH_MAX];
	if (zipped && zip_split(path, arc, NULL)) { if (!stat(arc, &s) && s.st_mtime != seen) reload(NULL); }
	else if (stat(path, &s)) { // le dossier a disparu : on remonte
		char p[PATH_MAX];
		path_dir(p, path);
		say(true, "Le dossier n'existe plus.");
		go(w, stat(p, &s) ? V_HOME : p, NULL);
		say(true, "Le dossier n'existe plus.");
	} else if (s.st_mtime != seen) reload(NULL);
}
static void opened(Win *w) {
	win = w;
	ntab = 1; at_tab = 0; npast = nnext = 0;
	strcpy(path, V_HOME);
	note[0] = 0; input = 0; menu.on = ask.on = false; listr = rect(0, 0, 0, 0); drag = 0;
	side_scroll = 0;
	disks_modules();
	disks_sig = disks_watch();
	go_raw(w, V_HOME, NULL);
}
static void wheel(Win *w, int d) {
	if (inside(sider, mouse_x, mouse_y)) side_scroll -= d * 60; // borne par le dessin
	else if (held_mods() & M_CTRL) { // Ctrl + molette : affichage plus grand ou plus petit
		static const int v[] = {V_CONTENT, V_TILES, V_DETAILS, V_LIST, V_SMALL, V_MEDIUM, V_BIG, V_XL};
		int i = 0;
		while (i < V_N - 1 && v[i] != view_mode) i++;
		view_mode = v[iclamp(i + d, 0, V_N - 1)]; // d > 0 : molette vers le haut
		w->scroll = 0; show_item(w, cur);
	}
	else w->scroll = iclamp(w->scroll - d * 60, 0, w->scroll_max);
}
static void closed(Win *w) {
	(void)w;
	if (ops_busy()) ops_window(); // la suite reste visible, et les conflits ont une reponse
	search_stop();
	clear();
	free(ent); ent = NULL; cap = 0; cur = anchor = -1;
	forget(past, &npast); forget(next_, &nnext);
	for (int i = 0; i < ntab; i++) if (i != at_tab) { forget(tabs[i].past, &tabs[i].npast); forget(tabs[i].next, &tabs[i].nnext); }
	ntab = 1; at_tab = 0;
	free(band_was); band_was = NULL; nband_was = 0;
	if (!wm_win(&app_visionneuse)->open) thumb_free();
	win = NULL;
}
void fichiers_dir(const char *p) {
	char copy[PATH_MAX];
	snprintf(copy, sizeof copy, "%s", p);
	wm_launch(&app_fichiers);
	Win *w = wm_win(&app_fichiers);
	if (!strcmp(copy, TRASH_F)) ops_trash_dirs();
	if (w && w->open) { go(w, copy, NULL); wm_damage(w->r); }
}
static void draw(Win *w, Rect r) { win = w; vue_draw(w, r); }
const App app_fichiers = {.img = "fichiers", .name = "Explorateur de fichiers", .words = "explorer fichiers dossiers explorateur disque documents captures corbeille telechargements", .icon = I_FOLDER, .tile = 0xffb9770e,
	.w = 1100, .h = 660, .min_w = 560, .min_h = 380, .open = opened, .draw = draw, .title = vue_title, .action = action, .key = key, .mouse = mouse, .wheel = wheel, .tick = tick, .close = closed, .fd = ops_fd, .readable = ops_readable};
