// Menu Demarrer (Epinglees, Toutes les applications, Recommande, compte et alimentation) et recherche,
// comme sous Windows 11.
#include "shell_int.h"
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <time.h>

#define COLS 6
#define CELL_H 84
#define LINE_H 40
#define REC_H 54
#define FOOT 64
#define RES 16
enum { A_PINS, A_ALL, A_REC, A_USER, A_POWER }; // ou est le clavier dans le menu

static char query[128];
static bool search, all_apps, power_open, letters;
// recherche : in_bar, le champ de la barre a le clavier ; from_search, ouverte sans passer par Demarrer
static bool in_bar, from_search, all_selected, stale = true;
static int shown; // resultats qui tiennent a l'ecran
static int area, top, page_row, psel; // top : liste de toutes les applications ; page_row : rangee des epinglees
static char recents[RECENTS][1024];
static int nrecents;
static bool on_actions; // recherche : le clavier est dans la colonne de droite
static int act_sel, filter; // 0 tout, 1 applications, 2 documents, 3 parametres

bool start_searching(void) { return search || query[0]; }

// --- mesures ------------------------------------------------------------------------------------------------------
static int room(void) { return H - BAR - 24; }
static int rec_rows(void) { return iclamp((room() - 118 - 3 * CELL_H - 48 - FOOT) / REC_H, 0, 3); }
static int pin_rows(void) { return iclamp((room() - 118 - FOOT - 48 - rec_rows() * REC_H) / CELL_H, 1, 3); }
Rect start_rect(void) {
	int h = imin(room(), 118 + 3 * CELL_H + 46 + 3 * REC_H + 6 + FOOT), w = imin(642, W - 16); // la meme pour Demarrer et la recherche : rien ne bouge en tapant
	return rect((W - w) / 2, H - BAR - 12 - h, w, h);
}

// --- texte --------------------------------------------------------------------------------------------------------
static int fold_next(const char **s) { // minuscule sans accent : "Éditeur" se range a E
	uint32_t c = utf8_next(s);
	if (c >= 0xc0 && c <= 0xff) c |= 32;
	if (c >= 0xe8 && c <= 0xeb) return 'e';
	if (c >= 0xe0 && c <= 0xe5) return 'a';
	if (c >= 0xee && c <= 0xef) return 'i';
	if (c >= 0xf4 && c <= 0xf6) return 'o';
	if (c >= 0xf9 && c <= 0xfc) return 'u';
	if (c == 0xe7) return 'c';
	return c >= 'A' && c <= 'Z' ? (int)c + 32 : (int)c;
}
static bool starts(const char *p, const char *q) {
	while (*q) if (!*p || fold_next(&p) != fold_next(&q)) return false;
	return true;
}
static bool word_starts(const char *words) {
	for (const char *p = words; p; p = strchr(p, ' '), p = p ? p + 1 : NULL) if (starts(p, query)) return true;
	return false;
}
static bool contains(const char *p) {
	for (; *p; utf8_next(&p)) if (starts(p, query)) return true;
	return false;
}
static int by_name(const void *a, const void *b) {
	const char *p = (*(const App *const *)a)->name, *q = (*(const App *const *)b)->name;
	while (*p && *q) { int d = fold_next(&p) - fold_next(&q); if (d) return d; }
	return !!*p - !!*q;
}
static int initial(const char *name) { int c = fold_next(&name); return c >= 'a' && c <= 'z' ? c - 32 : '#'; }

// --- toutes les applications : une ligne par lettre, puis ses applications ----------------------------------------
typedef struct { const App *app; int letter; } Row;
static Row rows[NAPPS + NSTORE + 30];
static int nrows;
static void build_rows(void) {
	const App *l[NAPPS + NSTORE];
	int n = app_count(), last = 0;
	for (int i = 0; i < n; i++) l[i] = app_at(i);
	qsort(l, n, sizeof *l, by_name);
	nrows = 0;
	for (int i = 0; i < n; i++) {
		int c = initial(l[i]->name);
		if (c != last) rows[nrows++] = (Row){NULL, last = c};
		rows[nrows++] = (Row){l[i], c};
	}
}
static int list_fit(void) { return imax(1, (start_rect().h - 118 - FOOT - 4) / LINE_H); }

// --- recherche ----------------------------------------------------------------------------------------------------
// Les fichiers des dossiers personnels, sous-dossiers compris : lus une fois par recherche, en largeur
// (les moins profonds d'abord), bornes en nombre et en temps ; les liens ne sont pas suivis.
static char *idx; // suite de « genre chemin\0 » : d dossier, r racine (jamais proposee), f fichier
static size_t idx_len, idx_cap;
static void index_add(char kind, const char *dir, const char *name) {
	size_t need = strlen(dir) + strlen(name) + 3;
	if (need > 1024) return;
	if (idx_len + need > idx_cap) {
		size_t cap = idx_cap * 2 + 65536;
		char *n = realloc(idx, cap);
		if (!n) return;
		idx = n; idx_cap = cap;
	}
	idx_len += sprintf(idx + idx_len, "%c%s%s%s", kind, dir, *name ? "/" : "", name) + 1;
}
static void index_files(void) {
	static const char *const roots[] = {"/data/Bureau", "/data/Documents", "/data/Téléchargements", "/data/Images", "/data/Musique", "/data/Vidéos"};
	double end = now() + 0.1;
	int n = 0;
	idx_len = 0; stale = false;
	for (size_t i = 0; i < sizeof roots / sizeof *roots; i++) index_add('r', roots[i], "");
	for (size_t o = 0; o < idx_len && n < 20000 && now() < end; o += strlen(idx + o) + 1) {
		if (idx[o] == 'f') continue;
		char dir[1024];
		snprintf(dir, sizeof dir, "%s", idx + o + 1);
		DIR *d = opendir(dir);
		for (struct dirent *e; d && n < 20000 && (e = readdir(d)); n++) {
			if (e->d_name[0] == '.') continue;
			bool sub = e->d_type == DT_DIR;
			if (e->d_type == DT_UNKNOWN) {
				struct stat st;
				sub = !fstatat(dirfd(d), e->d_name, &st, AT_SYMLINK_NOFOLLOW) && S_ISDIR(st.st_mode);
			}
			index_add(sub ? 'd' : 'f', dir, e->d_name);
		}
		if (d) closedir(d);
	}
}
enum { R_APP, R_SET, R_FILE };
typedef struct { int kind, page; bool dir; const App *app; char name[256], path[1024]; } Result;
static Result res[RES];
static int nres;
static Result *add_res(int kind, const App *app, const char *name, const char *path) {
	if (nres == RES) return NULL;
	for (int i = 0; i < nres; i++) if (path && !strcmp(res[i].path, path)) return NULL;
	Result *r = &res[nres++];
	*r = (Result){.kind = kind, .app = app};
	snprintf(r->name, sizeof r->name, "%s", name);
	snprintf(r->path, sizeof r->path, "%s", path ? path : "");
	return r;
}
static bool add_file(const char *path, bool dir) {
	const char *b = strrchr(path, '/');
	Result *r = b ? add_res(R_FILE, NULL, b + 1, path) : NULL;
	if (r) r->dir = dir;
	return r;
}
static const char *kind_name(const Result *r) {
	return r->kind == R_APP ? "Application" : r->kind == R_SET ? "Paramètre système" : r->dir ? "Dossier de fichiers" : "Fichier";
}
// 0 : le nom commence par la saisie ; 1 : un de ses mots ; 2 : elle est dedans ; -1 : absent
static int rank(const char *name) {
	if (starts(name, query)) return 0;
	for (const char *p = name; *p; p++) if (strchr(" -_.('", *p) && starts(p + 1, query)) return 1;
	return contains(name) ? 2 : -1;
}
static void find_apps(int max) {
	int n = app_count();
	for (int pass = 0; pass < 4 && max; pass++) for (int i = 0; i < n && max; i++) {
		const App *a = app_at(i);
		int k = rank(a->name);
		if (k < 0 && a->words && word_starts(a->words)) k = 3;
		if (k == pass && add_res(R_APP, a, a->name, NULL)) max--;
	}
}
static const struct { const char *name, *words; int page; } sets[] = { // chacun ouvre sa page de Parametres
	{"Wi-Fi", "wifi reseau internet connexion", PG_WIFI}, {"Son et volume", "son volume sortie muet haut-parleur", PG_SON},
	{"Affichage", "ecran affichage luminosite resolution veille", PG_ECRAN}, {"Thème clair ou sombre", "theme clair sombre couleur apparence personnaliser", PG_PERSO},
	{"Clavier", "clavier azerty qwerty langue saisie heure date", PG_HEURE}, {"Mode d'énergie", "energie alimentation performance silencieux veille batterie", PG_ALIM},
	{"Mises à jour", "mise a jour update version", PG_MAJ}, {"Stockage", "stockage disque espace", PG_STOCKAGE},
	{"Applications installées", "applications installees desinstaller programmes", PG_INSTALLEES}, {"Informations système", "systeme a propos memoire processeur adresse version", PG_APROPOS},
	{"Ethernet", "ethernet cable reseau adresse ip", PG_ETHERNET}, {"Bluetooth et appareils", "bluetooth appareils peripheriques souris imprimante", PG_APPAREILS},
	{"Comptes", "compte utilisateur nom ssh cle", PG_COMPTES}, {"Confidentialité et sécurité", "confidentialite securite pare-feu recents", PG_SECU}};
#define NSETS (sizeof sets / sizeof *sets)
static void find_sets(int max) {
	for (int pass = 0; pass < 2; pass++) for (size_t i = 0; i < NSETS && max; i++) {
		if (pass == 0 ? !starts(sets[i].name, query) : !(contains(sets[i].name) || word_starts(sets[i].words))) continue;
		bool have = false;
		for (int k = 0; k < nres; k++) have |= res[k].kind == R_SET && res[k].page == sets[i].page;
		Result *r = have ? NULL : add_res(R_SET, &app_systeme, sets[i].name, NULL);
		if (r) r->page = sets[i].page, max--;
	}
}
static void find_files(int max) {
	if (stale) index_files();
	for (int i = 0; i < nrecents && max; i++) // les fichiers deja ouverts d'abord
		if (rank(strrchr(recents[i], '/') + 1) >= 0 && add_file(recents[i], false)) max--;
	size_t best[3][12]; // un seul passage : les meilleurs de chaque rang
	int got[3] = {0}, want = imin(max, 12);
	for (size_t o = 0; o < idx_len && got[0] < want; o += strlen(idx + o) + 1) {
		const char *b = idx[o] == 'r' ? NULL : strrchr(idx + o + 1, '/');
		int k = b ? rank(b + 1) : -1;
		if (k >= 0 && got[k] < want) best[k][got[k]++] = o;
	}
	for (int pass = 0; pass < 3; pass++) for (int i = 0; i < got[pass] && max; i++)
		if (add_file(idx + best[pass][i] + 1, idx[best[pass][i]] == 'd')) max--;
}
static void find(void) {
	nres = 0; sel = 0; act_sel = 0; on_actions = false;
	char typed[sizeof query]; // les espaces de la fin ne comptent pas
	strcpy(typed, query);
	for (size_t n = strlen(query); n && query[n - 1] == ' '; n--) query[n - 1] = 0;
	if (query[0]) {
		bool set_first = false; // le nom d'un reglage commence par la saisie, aucune application : il passe devant
		for (size_t i = 0; i < NSETS; i++) set_first |= starts(sets[i].name, query);
		for (int i = 0; i < app_count(); i++) set_first &= !starts(app_at(i)->name, query);
		if (filter == 1) find_apps(12);
		else if (filter == 2) find_files(12);
		else if (filter == 3) find_sets(12);
		else {
			if (set_first) find_sets(3), find_apps(4); else find_apps(4), find_sets(3);
			find_files(4);
		}
	}
	strcpy(query, typed);
}

void start_reset(bool s) {
	query[0] = 0; search = from_search = s; all_apps = power_open = letters = false;
	in_bar = s && BAR_FIELD; all_selected = false; stale = true;
	sel = 0; area = A_PINS; top = page_row = psel = 0; filter = 0;
	nrecents = fichiers_recents(recents);
	nres = 0; on_actions = false;
}
bool start_in_bar(void) { return pop == POP_MENU && start_searching() && in_bar; }
bool start_to_bar(void) { // clic dans le champ de la barre pendant une recherche : il prend le clavier
	if (!BAR_FIELD) return false;
	in_bar = search = from_search = true;
	wm_damage_all();
	return true;
}
bool start_escape(void) {
	if (power_open) power_open = false;
	else if (letters) letters = false;
	else if (on_actions) on_actions = false;
	else if (query[0]) { // efface ; une recherche commencee dans Demarrer y revient
		query[0] = 0; nres = 0; sel = 0; all_selected = false; search = from_search; psel = 0;
		wm_damage_all();
		return true;
	} else if (all_apps) all_apps = false, sel = 0, area = A_PINS;
	else return false;
	pop_damage();
	return true;
}

// --- dessin -------------------------------------------------------------------------------------------------------
static void ring_focus(Rect r, int rad, bool on) { if (on) { stroke_round(r, rad, T.accent); stroke_round(inset(r, 1), rad - 1, T.accent); } }
// La saisie dans un champ, ici ou dans la barre : la fin reste visible quand elle depasse.
static void typed_text(Rect r, const char *hint) {
	const char *p = query;
	while (*p && text_w(F_REG, 14, p) > r.w - 3) utf8_next(&p);
	int w = *p ? text_w(F_REG, 14, p) : 0;
	if (all_selected && w) fill(rect(r.x, r.y + r.h / 2 - 9, w, 18), T.accent);
	text(rect(r.x, r.y, r.w, r.h), LEFT, F_REG, 14, !*p ? T.dim : all_selected ? T.field : T.text, *p ? p : hint);
	fill(rect(r.x + w + (w ? 1 : 0), r.y + r.h / 2 - 9, 1, 18), T.accent);
}
static void field_line(Rect s) { fill(rect(s.x + s.h / 2, s.y + s.h - 2, s.w - s.h, 2), T.accent); }
static void search_box(Rect m) {
	Rect s = rect(m.x + 32, m.y + 24, m.w - 64, 34);
	ui_zone(s, Z_NONE, 0);
	fill_round(s, 17, C_ALL, T.field);
	stroke_round(s, 17, T.edge);
	field_line(s);
	icon(I_SEARCH, s.x + 22, s.y + 17, 16, T.text);
	typed_text(rect(s.x + 40, s.y, s.w - 56, s.h), "Rechercher des applications, des paramètres et des documents");
}
void start_bar_field(Rect s) {
	field_line(s);
	typed_text(rect(s.x + 36, s.y, s.w - 46, s.h), "Rechercher");
}
static void small_button(Rect r, const char *label, int id, int arg, bool focus, int chev) { // petit bouton d'en-tete
	bool h = ui_zone(r, id, arg);
	fill_round(r, 4, C_ALL, h ? T.hover : T.raised);
	stroke_round(r, 4, T.edge);
	text(rect(r.x + (chev < 0 ? 22 : 10), r.y, r.w - 30, r.h), LEFT, F_REG, 12, T.text, label);
	icon(chev < 0 ? I_LEFT : I_RIGHT, chev < 0 ? r.x + 12 : r.x + r.w - 12, r.y + r.h / 2, 12, T.text);
	ring_focus(r, 4, focus);
}
static const char *when(const char *p, char *b, size_t n) { // « il y a 5 min », « hier »
	struct stat st;
	if (stat(p, &st)) return "Fichier";
	time_t t = time(NULL), m = st.st_mtime;
	long d = t > m ? t - m : 0;
	if (d < 60) return "À l'instant";
	if (d < 3600) snprintf(b, n, "Il y a %ld min", d / 60);
	else if (d < 86400) snprintf(b, n, "Il y a %ld h", d / 3600);
	else if (d < 172800) return "Hier";
	else { struct tm tm; strftime(b, n, "%d/%m/%Y", localtime_r(&m, &tm)); }
	return b;
}
static void draw_pins(Rect m) {
	const App *l[MAXPIN];
	int n = pin_apps(PIN_START, l), per = pin_rows(), total = (n + COLS - 1) / COLS, cw = (m.w - 64) / COLS, y = m.y + 118;
	page_row = iclamp(page_row, 0, imax(0, total - per));
	text(rect(m.x + 64, m.y + 78, 300, 26), LEFT, F_BOLD, 14, T.text, "Épinglées");
	const char *all = "Toutes les applications";
	int bw = text_w(F_REG, 12, all) + 36;
	small_button(rect(m.x + m.w - 64 - bw + 32, m.y + 79, bw, 24), all, Z_ALL, 0, area == A_ALL, 1);
	if (!n) text(rect(m.x, y, m.w, CELL_H), CENTER, F_REG, 13, T.dim, "Épinglez des applications depuis « Toutes les applications ».");
	for (int i = page_row * COLS; i < imin(n, (page_row + per) * COLS); i++) {
		Rect r = rect(m.x + 32 + i % COLS * cw + 2, y + (i / COLS - page_row) * CELL_H + 2, cw - 4, CELL_H - 4);
		bool h = ui_zone(r, Z_APP, i), down = ui_pressed(r, Z_APP, i);
		chosen(r, 4, false, h);
		ring_focus(r, 4, area == A_PINS && i == sel && sel >= 0 && psel);
		app_pic(l[i], r.x + r.w / 2, r.y + 30 + down, down ? 28 : 32);
		text(rect(r.x + 2, r.y + 54, r.w - 4, 20), CENTER, F_REG, 12, T.text, l[i]->name);
	}
	int pages = (total + per - 1) / per; // points des pages, a droite de la grille
	if (pages > 1) for (int i = 0; i < pages; i++) {
		int cy = y + per * CELL_H / 2 - pages * 7 + i * 14 + 7;
		ui_zone(rect(m.x + m.w - 22, cy - 7, 14, 14), Z_PINPAGE, i);
		ring(m.x + m.w - 15, cy, (page_row + per - 1) / per == i ? 3 : 2, 0, (page_row + per - 1) / per == i ? T.text : T.dim);
	}
}
static void draw_recommended(Rect m) {
	int per = rec_rows(), y = m.y + 118 + pin_rows() * CELL_H + 8, cw = (m.w - 64) / 2;
	if (!per) return;
	text(rect(m.x + 64, y, 300, 26), LEFT, F_BOLD, 14, T.text, "Recommandé");
	int bw = text_w(F_REG, 12, "Plus") + 36;
	small_button(rect(m.x + m.w - 32 - bw, y + 1, bw, 24), "Plus", Z_ACT, 9, false, 1);
	if (!nrecents) text(rect(m.x + 64, y + 34, m.w - 128, 40), LEFT, F_REG, 12, T.dim, "Les fichiers que vous ouvrez apparaîtront ici.");
	for (int i = 0; i < imin(nrecents, per * 2); i++) {
		Rect r = rect(m.x + 40 + i % 2 * cw, y + 34 + i / 2 * REC_H, cw - 8, REC_H - 4);
		const char *b = strrchr(recents[i], '/') + 1;
		char d[64];
		chosen(r, 4, false, ui_zone(r, Z_RECENT, i));
		ring_focus(r, 4, area == A_REC && i == sel);
		picture(fichiers_pic(b, false), r.x + 28, r.y + REC_H / 2 - 2, 32);
		text(rect(r.x + 56, r.y + 6, r.w - 64, 20), LEFT, F_BOLD, 12, T.text, b);
		text(rect(r.x + 56, r.y + 26, r.w - 64, 18), LEFT, F_REG, 12, T.dim, when(recents[i], d, sizeof d));
	}
}
static void draw_all(Rect m) {
	int y = m.y + 118, fit = list_fit();
	build_rows();
	text(rect(m.x + 64, m.y + 78, 300, 26), LEFT, F_BOLD, 14, T.text, "Toutes les applications");
	int bw = text_w(F_REG, 12, "Retour") + 38;
	small_button(rect(m.x + m.w - 32 - bw, m.y + 79, bw, 24), "Retour", Z_ALL, 0, area == A_ALL, -1);
	if (letters) { // la grille des lettres : on saute a une section
		for (int i = 0; i < 27; i++) {
			int c = i ? 'A' + i - 1 : '#';
			bool has = false;
			for (int k = 0; k < nrows && !has; k++) has = !rows[k].app && rows[k].letter == c;
			Rect r = rect(m.x + m.w / 2 - 4 * 48 + i % 8 * 48, y + 20 + i / 8 * 48, 44, 44);
			if (has && ui_zone(r, Z_LPICK, c)) fill_round(r, 4, C_ALL, T.hover);
			char s[2] = {(char)c, 0};
			text(r, CENTER, F_BOLD, 16, has ? T.text : T.line, s);
		}
		return;
	}
	top = iclamp(top, 0, imax(0, nrows - fit));
	for (int i = top; i < imin(nrows, top + fit); i++) {
		Rect r = rect(m.x + 32, y + (i - top) * LINE_H, m.w - 64, LINE_H - 2);
		if (!rows[i].app) {
			Rect b = rect(r.x + 16, r.y + 3, 32, 32);
			chosen(b, 4, false, ui_zone(b, Z_LETTER, rows[i].letter));
			char s[2] = {(char)rows[i].letter, 0};
			text(b, CENTER, F_BOLD, 14, T.text, s);
			continue;
		}
		chosen(r, 4, false, ui_zone(r, Z_APP, i));
		ring_focus(r, 4, area == A_PINS && i == sel && psel);
		app_pic(rows[i].app, r.x + 32, r.y + r.h / 2, 24);
		text(rect(r.x + 60, r.y, r.w - 68, r.h), LEFT, F_REG, 14, T.text, rows[i].app->name);
	}
	if (nrows > fit) {
		int h = fit * LINE_H, th = imax(24, h * fit / nrows);
		fill_round(rect(m.x + m.w - 14, y + (h - th) * top / (nrows - fit), 4, th), 2, C_ALL, T.dim);
	}
}
static void file_icon(const char *name, bool dir, int cx, int cy, int size) {
	if (!picture(fichiers_pic(name, dir), cx, cy, size)) picture("f-inconnu", cx, cy, size);
}
static void result_icon(const Result *r, int cx, int cy, int size) {
	if (r->kind == R_APP) app_pic(r->app, cx, cy, size);
	else if (r->kind == R_SET) app_pic(&app_systeme, cx, cy, size);
	else file_icon(r->name, r->dir, cx, cy, size);
}
static int actions(const Result *r, const char **label, int *cmd) { // ce que l'on peut faire du resultat choisi
	int n = 0;
	label[n] = "Ouvrir"; cmd[n++] = 0;
	if (r->kind == R_APP) {
		label[n] = pinned(PIN_START, r->app) ? "Détacher du menu Démarrer" : "Épingler au menu Démarrer"; cmd[n++] = 1;
		label[n] = pinned(PIN_BAR, r->app) ? "Détacher de la barre des tâches" : "Épingler à la barre des tâches"; cmd[n++] = 2;
	} else if (r->kind == R_FILE) {
		label[n] = "Ouvrir l'emplacement du fichier"; cmd[n++] = 3;
		label[n] = "Copier le chemin d'accès"; cmd[n++] = 4;
	}
	return n;
}
// Un nom ou un chemin long sur plusieurs lignes, coupees apres un « / » ou un espace quand c'est possible.
static int wrapped(Rect r, const char *s, int lines, int align, int font, int size) {
	int used = 0, lh = size + 6;
	for (; *s && used < lines; used++) {
		char b[1024];
		size_t n = 0, cut = 0;
		while (s[n] && n < sizeof b - 5) {
			const char *p = s + n;
			utf8_next(&p);
			memcpy(b, s, p - s); b[p - s] = 0;
			if (text_w(font, size, b) > r.w) break;
			n = p - s;
			if (s[n - 1] == '/' || s[n - 1] == ' ') cut = n;
		}
		if (s[n] && cut > n / 2) n = cut;
		if (!n) break;
		if (used == lines - 1) n = strlen(s); // la derniere se termine par « … »
		snprintf(b, sizeof b, "%.*s", (int)n, s);
		text(rect(r.x, r.y + used * lh, r.w, lh), align, font, size, T.text, b);
		s += n;
	}
	return used * lh;
}
static void draw_home(Rect m, int y, int lw) { // accueil de la recherche : recents et applications
	static const char *const only[] = {"", "Tapez le nom d'une application.", "Tapez le nom d'un document ou d'un dossier.", "Tapez le nom d'un paramètre."};
	if (filter) { text(rect(m.x, y + 40, m.w, 28), CENTER, F_REG, 14, T.dim, only[filter]); return; }
	text(rect(m.x + 40, y, 200, 28), LEFT, F_BOLD, 14, T.text, "Récents");
	for (int i = 0; i < imin(nrecents, 6); i++) {
		Rect r = rect(m.x + 32, y + 34 + i * 40, lw - 16, 38);
		chosen(r, 4, psel && i == sel, ui_zone(r, Z_RECENT, i));
		const char *b = strrchr(recents[i], '/') + 1;
		file_icon(b, false, r.x + 22, r.y + 19, 28);
		text(rect(r.x + 44, r.y, r.w - 52, r.h), LEFT, F_REG, 14, T.text, b);
	}
	if (!nrecents) text(rect(m.x + 40, y + 34, lw - 24, 28), LEFT, F_REG, 12, T.dim, "Aucun fichier ouvert récemment.");
	const App *l[MAXPIN];
	int n = imin(9, pin_apps(PIN_START, l)), cw = (m.w - lw - 56) / 3, x0 = m.x + lw + 32;
	text(rect(x0 + 8, y, 200, 28), LEFT, F_BOLD, 14, T.text, "Applications fréquentes");
	for (int i = 0; i < n; i++) {
		Rect r = rect(x0 + i % 3 * cw, y + 34 + i / 3 * 88, cw - 8, 80);
		fill_round(r, 6, C_ALL, ui_zone(r, Z_ACT, 10 + i) ? T.hover : T.raised);
		stroke_round(r, 6, T.edge);
		app_pic(l[i], r.x + r.w / 2, r.y + 30, 32);
		text(rect(r.x + 4, r.y + 52, r.w - 8, 20), CENTER, F_REG, 12, T.text, l[i]->name);
	}
}
static void draw_search(Rect m, int top_y) {
	static const char *const tabs[] = {"Tout", "Applications", "Documents", "Paramètres"};
	for (int i = 0, x = m.x + 32; i < 4; i++) {
		int w = text_w(F_BOLD, 14, tabs[i]) + 20;
		Rect r = rect(x, top_y, w, 30);
		bool h = ui_zone(r, Z_FILTER, i);
		if (h) fill_round(r, 4, C_ALL, T.hover);
		text(r, CENTER, i == filter ? F_BOLD : F_REG, 14, i == filter || h ? T.text : T.dim, tabs[i]);
		if (i == filter) fill_round(rect(r.x + r.w / 2 - 8, r.y + r.h - 3, 16, 3), 1, C_ALL, T.accent);
		x += w + 4;
	}
	int y = top_y + 42, bottom = m.y + m.h - 12, lw = imin(320, m.w / 2 - 16);
	shown = 0;
	if (!query[0]) { draw_home(m, y, lw); return; }
	if (!nres) {
		text(rect(m.x, y + 40, m.w, 32), CENTER, F_REG, 16, T.text, "Aucun résultat");
		text(rect(m.x, y + 74, m.w, 24), CENTER, F_REG, 12, T.dim, "Vérifiez l'orthographe ou essayez un autre mot.");
		return;
	}
	int ry = y;
	for (int i = 0; i < nres; i++) {
		const Result *r = &res[i];
		const char *head = i == 0 ? "Meilleur résultat" : i == 1 || r->kind != res[i - 1].kind ? r->kind == R_APP ? "Applications" : r->kind == R_SET ? "Paramètres" : "Documents" : NULL;
		int h = i ? 36 : 60;
		if (ry + h + (head ? 28 : 0) > bottom) break;
		if (head) { text(rect(m.x + 40, ry, lw - 24, 24), LEFT, F_BOLD, 14, T.text, head); ry += 28; }
		Rect l = rect(m.x + 32, ry, lw - 16, h - 2), peek = rect(l.x + l.w - 28, l.y, 28, l.h);
		bool hot = ui_zone(l, Z_FOUND, i), more = i != sel && ui_zone(peek, Z_ACT, 100 + i);
		chosen(l, 4, i == sel, hot || more);
		if (i == sel) fill_round(rect(l.x, l.y + l.h / 2 - 8, 3, 16), 1, C_ALL, T.accent);
		else { // le chevron montre la fiche sans ouvrir
			if (more) fill_round(peek, 4, C_ALL, T.hover);
			icon(I_RIGHT, peek.x + 14, peek.y + peek.h / 2, 12, T.dim);
		}
		result_icon(r, l.x + (i ? 24 : 30), l.y + l.h / 2, i ? 24 : 40);
		if (i) text(rect(l.x + 46, l.y, l.w - 76, l.h), LEFT, F_REG, 14, T.text, r->name);
		else {
			text(rect(l.x + 60, l.y + 9, l.w - 90, 22), LEFT, F_BOLD, 14, T.text, r->name);
			text(rect(l.x + 60, l.y + 31, l.w - 90, 18), LEFT, F_REG, 12, T.dim, kind_name(r));
		}
		ry += h;
		shown = i + 1;
	}
	sel = iclamp(sel, 0, imax(0, shown - 1));
	// a droite : la fiche du resultat choisi et ses actions
	const Result *r = &res[sel];
	Rect p = rect(m.x + lw + 28, y, m.w - lw - 52, bottom - y);
	fill_round(p, 8, C_ALL, T.raised);
	stroke_round(p, 8, T.edge);
	result_icon(r, p.x + p.w / 2, p.y + 52, 64);
	int ay = p.y + 98 + wrapped(rect(p.x + 12, p.y + 98, p.w - 24, 0), r->name, 3, CENTER, F_BOLD, 18);
	text(rect(p.x + 12, ay + 2, p.w - 24, 20), CENTER, F_REG, 12, T.dim, kind_name(r));
	ay += 34;
	if (r->kind == R_FILE) { // le dossier qui le contient, sans « /data/ »
		char d[1024];
		snprintf(d, sizeof d, "%s", r->path + (strncmp(r->path, "/data/", 6) ? 0 : 6));
		char *s = strrchr(d, '/');
		if (s && s != d) *s = 0;
		text(rect(p.x + 16, ay, p.w - 32, 18), LEFT, F_REG, 12, T.dim, "Emplacement");
		ay += 20 + wrapped(rect(p.x + 16, ay + 20, p.w - 32, 0), d, 4, LEFT, F_REG, 12) + 10;
	}
	fill(rect(p.x, ay, p.w, 1), T.line);
	const char *label[4];
	int cmd[4], n = actions(r, label, cmd);
	act_sel = iclamp(act_sel, 0, n - 1);
	for (int i = 0; i < n; i++) {
		Rect a = rect(p.x + 8, ay + 8 + i * 34, p.w - 16, 32);
		chosen(a, 4, false, ui_zone(a, Z_ACT, i));
		ring_focus(a, 4, on_actions && i == act_sel);
		icon(cmd[i] == 0 ? I_FORWARD : cmd[i] == 3 ? I_FOLDER : cmd[i] == 4 ? I_COPY : I_PIN, a.x + 18, a.y + 16, 16, T.text);
		text(rect(a.x + 36, a.y, a.w - 40, a.h), LEFT, F_REG, 12, T.text, label[i]);
	}
}
static void draw_foot(Rect m) { // le compte a gauche, l'alimentation a droite
	int by = m.y + m.h - FOOT;
	fill_round(rect(m.x + 1, by, m.w - 2, FOOT - 1), 7, C_BL | C_BR, T.soft);
	fill(rect(m.x + 1, by, m.w - 2, 1), T.edge);
	Rect u = rect(m.x + 52, by + 12, 150, 40);
	chosen(u, 4, false, ui_zone(u, Z_ACCOUNT, 0));
	ring_focus(u, 4, area == A_USER);
	ring(u.x + 24, by + 32, 16, 0, T.field);
	picture("beret", u.x + 24, by + 32, 28);
	text(rect(u.x + 52, u.y, 92, 40), LEFT, F_REG, 12, T.text, compte);
	Rect p = rect(m.x + m.w - 92, by + 12, 40, 40);
	bool h = ui_zone(p, Z_POWER, 0);
	chosen(p, 4, power_open, h);
	ring_focus(p, 4, area == A_POWER && !power_open);
	icon(I_POWER, p.x + 20, p.y + 20, 18, T.text);
}
static void draw_power(Rect m) {
	int by = m.y + m.h - FOOT, w = 228;
	Rect f = rect(imin(m.x + m.w - 72 - w / 2, m.x + m.w - w - 8), by - 108, w, 116);
	panel(f, 8, 20);
	ui_zone(f, Z_NONE, 0);
	const struct { enum Icon i; const char *l; int z; } items[] = {{I_MOON, "Veille de l'écran", Z_NAP}, {I_POWER, "Arrêter", Z_POWEROFF}, {I_RESTART, "Redémarrer", Z_REBOOT}};
	for (int i = 0; i < 3; i++) {
		Rect r = rect(f.x + 4, f.y + 4 + i * 36, f.w - 8, 36);
		if (ui_zone(r, items[i].z, 0)) fill_round(r, 4, C_ALL, T.hover);
		ring_focus(r, 4, area == A_POWER && psel && i == sel);
		icon(items[i].i, r.x + 20, r.y + 18, 16, T.text);
		text(rect(r.x + 40, r.y, r.w - 44, 36), LEFT, F_REG, 14, T.text, items[i].l);
	}
}
void start_draw(Rect m) {
	if (start_in_bar()) { draw_search(m, m.y + 16); return; } // le champ est dans la barre
	search_box(m);
	if (start_searching()) { draw_search(m, m.y + 68); return; }
	if (all_apps) draw_all(m); else { draw_pins(m); draw_recommended(m); }
	draw_foot(m);
	if (power_open) draw_power(m);
}

// --- actions ------------------------------------------------------------------------------------------------------
static void open_location(const char *path) {
	char d[1024];
	snprintf(d, sizeof d, "%s", path);
	char *s = strrchr(d, '/');
	if (s && s != d) *s = 0;
	shell_open(POP_NONE);
	fichiers_dir(d);
}
static void open_result(int i) {
	if (i < 0 || i >= nres) return;
	Result r = res[i];
	shell_open(POP_NONE);
	if (r.kind == R_FILE) fichiers_open(r.path); else if (r.kind == R_SET) params_page(r.page); else wm_launch(r.app);
}
static void do_action(int i) {
	if (sel >= nres) return;
	const char *label[4];
	int cmd[4], n = actions(&res[sel], label, cmd);
	if (i >= n) return;
	if (cmd[i] == 0) open_result(sel);
	else if (cmd[i] == 3) open_location(res[sel].path);
	else if (cmd[i] == 4) { clip_set(res[sel].path, strlen(res[sel].path)); shell_open(POP_NONE); }
	else { pin_toggle(cmd[i] == 1 ? PIN_START : PIN_BAR, res[sel].app); wm_damage_all(); }
}
static void open_recent(int i) {
	char p[1024];
	if (i < 0 || i >= nrecents) return;
	snprintf(p, sizeof p, "%s", recents[i]);
	shell_open(POP_NONE);
	fichiers_open(p);
}
bool start_action(int id, int arg) {
	const App *l[MAXPIN];
	switch (id) {
	case Z_APP:
		if (all_apps) { build_rows(); if (arg < nrows && rows[arg].app) wm_launch(rows[arg].app); }
		else if (arg < pin_apps(PIN_START, l)) wm_launch(l[arg]);
		return true;
	case Z_ALL: all_apps = !all_apps; letters = power_open = false; sel = top = 0; area = A_PINS; psel = 0; break;
	case Z_PINPAGE: page_row = arg * pin_rows(); break;
	case Z_LETTER: letters = true; break;
	case Z_LPICK:
		letters = false;
		for (int i = 0; i < nrows; i++) if (!rows[i].app && rows[i].letter == arg) { top = i; sel = i + 1; break; }
		break;
	case Z_POWER: power_open = !power_open; area = A_POWER; sel = 0; psel = 0; break;
	case Z_ACCOUNT: params_page(PG_COMPTES); return true;
	case Z_RECENT: open_recent(arg); return true;
	case Z_FILTER: filter = arg; search |= !!query[0]; psel = 0; find(); wm_damage_all(); break;
	case Z_FOUND: open_result(arg); return true; // au premier clic, comme Windows
	case Z_ACT:
		if (arg >= 100) { sel = arg - 100; act_sel = 0; on_actions = false; break; }
		if (arg == 9 && !start_searching()) { shell_open(POP_NONE); wm_launch(&app_fichiers); return true; }
		if (arg >= 10) { if (arg - 10 < pin_apps(PIN_START, l)) wm_launch(l[arg - 10]); return true; }
		do_action(arg);
		return true;
	default: return false;
	}
	pop_damage();
	return true;
}

// --- clavier ------------------------------------------------------------------------------------------------------
static void page_follow(void) { int row = sel / COLS, per = pin_rows(); page_row = iclamp(page_row, row - per + 1, row); }
static void list_follow(void) { top = iclamp(top, sel - list_fit() + 1, sel > 0 && !rows[sel - 1].app ? sel - 1 : sel); }
static void list_step(int d) {
	for (int i = sel + d; i >= 0 && i < nrows; i += d) if (rows[i].app) { sel = i; break; }
	list_follow();
}
// Une touche de saisie dans la recherche. Ctrl+A choisit tout : la frappe suivante remplace.
static void type_key(Key k) {
	bool ctrl = k.mods & M_CTRL;
	if (ctrl && (k.sym == XKB_KEY_a || k.sym == XKB_KEY_A)) { all_selected = query[0]; return; }
	bool del = k.sym == XKB_KEY_BackSpace || k.sym == XKB_KEY_Delete || k.sym == XKB_KEY_KP_Delete;
	if (all_selected && (del || (ctrl && (k.sym == XKB_KEY_v || k.sym == XKB_KEY_V)) || (k.cp >= 32 && !(k.mods & (M_CTRL | M_ALT))))) {
		query[0] = 0; all_selected = false;
		if (del) { search = true; find(); return; }
	}
	if (!query[0] && k.cp == ' ') return;
	if (field_key(query, sizeof query, k)) { if (!query[0]) search = true, psel = 0; find(); }
}
void start_key(Key k) {
	bool enter = k.sym == XKB_KEY_Return || k.sym == XKB_KEY_KP_Enter, tab = k.sym == XKB_KEY_Tab || k.sym == XKB_KEY_ISO_Left_Tab;
	bool menu = k.sym == XKB_KEY_Menu || (k.sym == XKB_KEY_F10 && (k.mods & M_SHIFT)), shift = k.mods & M_SHIFT;
	Rect m = start_rect();
	wm_damage_all(); // le champ de la barre aussi
	if (start_searching()) {
		if (tab) { filter = (filter + (shift ? 3 : 1)) % 4; psel = 0; find(); return; }
		if (enter) { if (on_actions) do_action(act_sel); else if (query[0]) open_result(sel); else if (psel && !filter) open_recent(sel); return; }
		int n = query[0] ? shown : filter ? 0 : imin(nrecents, 6);
		if (k.sym == XKB_KEY_Down) { if (on_actions) act_sel++; else if (!query[0] && !psel) psel = 1, sel = 0; else sel = imin(sel + 1, imax(0, n - 1)); }
		else if (k.sym == XKB_KEY_Up) { if (on_actions) act_sel = imax(0, act_sel - 1); else sel = imax(0, sel - 1); }
		else if (k.sym == XKB_KEY_Right && query[0] && nres) on_actions = true;
		else if (k.sym == XKB_KEY_Left) on_actions = false;
		else type_key(k);
		return;
	}
	if (power_open) {
		psel = 1;
		if (k.sym == XKB_KEY_Down) sel = (sel + 1) % 3; else if (k.sym == XKB_KEY_Up) sel = (sel + 2) % 3;
		else if (enter) { if (!sel) { shell_open(POP_NONE); want_nap = true; } else power_ask(sel == 1 ? 2 : 1); }
		return;
	}
	if (tab) { // d'une zone a l'autre
		int n = all_apps ? 3 : 5;
		static const int in_all[] = {A_ALL, A_PINS, A_POWER}, in_pins[] = {A_ALL, A_PINS, A_REC, A_USER, A_POWER};
		const int *z = all_apps ? in_all : in_pins;
		int at = 0;
		for (int i = 0; i < n; i++) if (z[i] == area) at = i;
		area = z[(at + (shift ? n - 1 : 1)) % n];
		sel = 0; psel = 1;
		if (area == A_REC && !(nrecents && rec_rows())) area = A_USER;
		if (all_apps && area == A_PINS) { build_rows(); sel = 1; list_follow(); }
		return;
	}
	if (!(k.cp == ' ') && field_key(query, sizeof query, k)) { if (query[0]) { area = A_PINS; power_open = false; find(); } return; }
	const App *l[MAXPIN];
	int np = pin_apps(PIN_START, l), nr = imin(nrecents, rec_rows() * 2);
	if (enter) {
		if (area == A_ALL) start_action(Z_ALL, 0);
		else if (area == A_REC) open_recent(sel);
		else if (area == A_USER) params_page(PG_COMPTES);
		else if (area == A_POWER) start_action(Z_POWER, 0), psel = 1;
		else if (all_apps) { build_rows(); if (sel < nrows && rows[sel].app) wm_launch(rows[sel].app); }
		else if (sel < np) wm_launch(l[sel]);
		return;
	}
	if (menu) {
		if (area == A_PINS) start_context(Z_APP, sel, m.x + m.w / 2 - 60, m.y + m.h / 2);
		return;
	}
	bool arrow = k.sym == XKB_KEY_Down || k.sym == XKB_KEY_Up || k.sym == XKB_KEY_Left || k.sym == XKB_KEY_Right;
	if (!arrow) return;
	if (!psel) { psel = 1; if (all_apps) { build_rows(); sel = 0; list_step(1); } return; }
	if (area == A_PINS && all_apps) {
		build_rows();
		if (k.sym == XKB_KEY_Down) list_step(1); else if (k.sym == XKB_KEY_Up) list_step(-1);
	} else if (area == A_PINS) {
		if (k.sym == XKB_KEY_Right) sel = imin(sel + 1, np - 1);
		else if (k.sym == XKB_KEY_Left) sel = imax(sel - 1, 0);
		else if (k.sym == XKB_KEY_Up) { if (sel >= COLS) sel -= COLS; else area = A_ALL; }
		else if (sel / COLS < (np - 1) / COLS) sel = imin(sel + COLS, np - 1);
		else if (nr) area = A_REC, sel = 0;
		else area = A_POWER;
		if (area == A_PINS) page_follow();
	} else if (area == A_REC) {
		if (k.sym == XKB_KEY_Right) sel = imin(sel + 1, nr - 1);
		else if (k.sym == XKB_KEY_Left) sel = imax(sel - 1, 0);
		else if (k.sym == XKB_KEY_Down) { if (sel + 2 < nr) sel += 2; else area = A_USER; }
		else if (sel >= 2) sel -= 2;
		else area = A_PINS, sel = 0;
	} else if (area == A_ALL) { if (k.sym == XKB_KEY_Down) area = A_PINS, sel = all_apps ? 1 : 0; }
	else { // pied
		if (k.sym == XKB_KEY_Up) area = all_apps ? A_PINS : nr ? A_REC : A_PINS, sel = 0;
		else if (k.sym == XKB_KEY_Right) area = A_POWER;
		else if (k.sym == XKB_KEY_Left) area = A_USER;
	}
}
void start_wheel(int d) {
	if (start_searching() || letters) return;
	if (all_apps) { build_rows(); top = iclamp(top - d * 2, 0, imax(0, nrows - list_fit())); }
	else page_row -= d > 0 ? 1 : -1; // borne au dessin
	pop_damage();
}

// --- clic droit ---------------------------------------------------------------------------------------------------
void start_context(int id, int arg, int x, int y) {
	const App *l[MAXPIN], *a = NULL;
	bool in_pins = false;
	if (id == Z_APP) {
		if (all_apps) { build_rows(); if (arg < nrows) a = rows[arg].app; }
		else if (arg < pin_apps(PIN_START, l)) a = l[arg], in_pins = true;
	} else if (id == Z_FOUND && arg < nres && res[arg].kind == R_APP) a = res[arg].app;
	else if (id == Z_RECENT && arg < nrecents) {
		ctx_begin(x, y);
		snprintf(ctx_paths[0], sizeof ctx_paths[0], "%s", recents[arg]);
		menu_add(&ctx, "Ouvrir", M_PATH0, true);
		menu_add(&ctx, "Ouvrir l'emplacement du fichier", M_LOCATE, true);
		menu_icon(&ctx, I_FOLDER);
		ctx_show();
		return;
	}
	if (id == Z_FOUND && arg < nres && res[arg].kind == R_FILE) {
		ctx_begin(x, y);
		snprintf(ctx_paths[0], sizeof ctx_paths[0], "%s", res[arg].path);
		menu_add(&ctx, "Ouvrir", M_PATH0, true);
		menu_add(&ctx, "Ouvrir l'emplacement du fichier", M_LOCATE, true);
		menu_icon(&ctx, I_FOLDER);
		ctx_show();
		return;
	}
	if (!a) return;
	ctx_begin(x, y);
	ctx_app = a; ctx_win = NULL;
	menu_add(&ctx, "Ouvrir", M_OPEN, true);
	menu_add(&ctx, NULL, 0, false);
	if (in_pins && arg) menu_add(&ctx, "Déplacer vers le début", M_PIN_TOP, true);
	menu_add(&ctx, pinned(PIN_START, a) ? "Détacher du menu Démarrer" : "Épingler au menu Démarrer", M_PIN_START, true);
	menu_icon(&ctx, I_PIN);
	menu_add(&ctx, pinned(PIN_BAR, a) ? "Détacher de la barre des tâches" : "Épingler à la barre des tâches", M_PIN_BAR, true);
	menu_icon(&ctx, I_PIN);
	ctx_show();
}
