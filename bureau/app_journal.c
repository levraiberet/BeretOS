// Journal : noyau et services, lus directement, suivi en direct.
#include "app_commun.h"
#include <dirent.h>
#include <xkbcommon/xkbcommon-keysyms.h>
#include <sys/klog.h>
#include <sys/stat.h>

enum { Z_SRC = 1, Z_FIND, Z_COPY };
#define SRC 24
#define TAIL 65536
static char name[SRC][64];
static int nsrc, sel;
static char *txt, *match, find[80]; // match : les lignes qui contiennent la recherche
void draw_log(Win *w, Rect v, const char *s, bool follow);

static int cmp(const void *a, const void *b) { return strcmp(a, b); }
static void scan(void) {
	char keep[64] = "";
	if (sel > 0 && sel < nsrc) strcpy(keep, name[sel]);
	nsrc = 1;
	strcpy(name[0], "Noyau");
	DIR *d = opendir("/var/log");
	struct dirent *e;
	while (d && nsrc < SRC && (e = readdir(d))) {
		struct stat s;
		char p[300];
		snprintf(p, sizeof p, "/var/log/%s", e->d_name);
		if (e->d_name[0] != '.' && !stat(p, &s) && S_ISREG(s.st_mode) && s.st_size > 0) snprintf(name[nsrc++], 64, "%.60s", e->d_name);
	}
	if (d) closedir(d);
	qsort(name[1], nsrc - 1, 64, cmp);
	sel = 0;
	for (int i = 1; i < nsrc; i++) if (!strcmp(name[i], keep)) sel = i;
}
static void load(void) {
	if (!txt && !(txt = malloc(1 << 20))) return;
	txt[0] = 0;
	if (sel == 0) {
		int n = klogctl(3, txt, (1 << 20) - 1), o = 0;
		if (n < 0) n = 0;
		txt[n] = 0;
		bool bol = true;
		for (int i = 0; i < n; i++) { // retire le niveau <6> en tete de ligne
			if (bol && txt[i] == '<') while (i < n && txt[i] != '>') i++;
			else txt[o++] = txt[i];
			bol = txt[i] == '\n';
		}
		txt[o] = 0;
		return;
	}
	char p[300];
	snprintf(p, sizeof p, "/var/log/%s", name[sel]);
	FILE *f = fopen(p, "re");
	if (!f) return;
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	fseek(f, size > TAIL ? size - TAIL : 0, SEEK_SET);
	txt[fread(txt, 1, TAIL, f)] = 0;
	fclose(f);
	if (size > TAIL) { char *n = strchr(txt, '\n'); if (n) memmove(txt, n + 1, strlen(n)); }
}
static void sift(void) {
	free(match); match = NULL;
	if (!find[0] || !txt || !(match = malloc(strlen(txt) + 2))) return;
	size_t o = 0;
	for (char *p = txt, *e; *p; p = e) {
		e = strchrnul(p, '\n');
		char keep = *e;
		*e = 0;
		if (strcasestr(p, find)) { memcpy(match + o, p, e - p); o += e - p; match[o++] = '\n'; }
		*e = keep;
		if (keep) e++;
	}
	match[o] = 0;
}
static const char *shown(void) { return find[0] && match ? match : txt ? txt : ""; }
static void draw(Win *w, Rect r) {
	int side = 190, step = iclamp((r.h - 16) / imax(1, nsrc), 26, 34);
	fill_round(rect(r.x, r.y, side, r.h), w->max ? 0 : 8, C_BL, T.panel);
	fill(rect(r.x + side, r.y, 1, r.h), T.line);
	for (int i = 0; i < nsrc; i++) {
		Rect b = rect(r.x + 8, r.y + 8 + i * step, side - 16, step - 2);
		if (b.y + step > r.y + r.h) break;
		bool h = ui_zone(b, Z_SRC, i);
		if (i == sel) fill_round(b, 5, C_ALL, T.soft); else if (h) fill_round(b, 5, C_ALL, T.hover);
		char l[64];
		snprintf(l, sizeof l, "%s", !strcmp(name[i], "messages") ? "Système" : name[i]);
		char *dot = strstr(l, ".log");
		if (dot) *dot = 0;
		text(inset(b, 6), LEFT, i == sel ? F_BOLD : F_REG, 14, T.text, l);
	}
	Rect m = rect(r.x + side + 12, r.y + 8, r.w - side - 24, r.h - 20);
	int cw = ui_button_w("Copier");
	ui_field(rect(m.x, m.y, imin(360, m.w - cw - 8), BTN_H), "Filtrer les lignes", find, true, Z_FIND, 0);
	ui_button(m.x + m.w - cw, m.y, "Copier", B_GHOST, shown()[0], Z_COPY, 0);
	Rect v = rect(m.x, m.y + BTN_H + 8, m.w, m.h - BTN_H - 8);
	if (!shown()[0]) { w->scroll_max = 0; text(v, CENTER, F_REG, 14, T.dim, find[0] ? "Aucune ligne ne correspond." : "Ce journal est vide."); }
	else draw_log(w, v, shown(), true);
}
static void reload(Win *w) { w->scroll = w->scroll_max = 0; load(); sift(); }
static void action(Win *w, int id, int arg) {
	if (id == Z_SRC) { sel = arg; reload(w); }
	if (id == Z_COPY) { clip_set(shown(), strlen(shown())); toast(I_LOG, "Journal copié", "Collez-le où vous voulez."); }
}
static bool key(Win *w, Key k) {
	bool ctrl = k.mods & M_CTRL;
	if (ctrl && (k.sym == XKB_KEY_c || k.sym == XKB_KEY_C) && !ui_field_selection(find)) action(w, Z_COPY, 0);
	else if ((ctrl && (k.sym == XKB_KEY_Up || k.sym == XKB_KEY_Down)) && nsrc) { sel = (sel + (k.sym == XKB_KEY_Up ? nsrc - 1 : 1)) % nsrc; reload(w); }
	else if (k.sym == XKB_KEY_Up || k.sym == XKB_KEY_Down) w->scroll = iclamp(w->scroll + (k.sym == XKB_KEY_Up ? -57 : 57), 0, w->scroll_max);
	else if (k.sym == XKB_KEY_Home && !find[0]) w->scroll = 0;
	else if (k.sym == XKB_KEY_End && !find[0]) w->scroll = w->scroll_max;
	else if (k.sym == XKB_KEY_Escape) { find[0] = 0; reload(w); }
	else if (field_key(find, sizeof find, k)) reload(w);
	else return false;
	wm_damage(w->r);
	return true;
}
static void opened(Win *w) { (void)w; find[0] = 0; scan(); load(); sift(); }
static void tick(Win *w) { (void)w; load(); sift(); wm_damage_app(&app_journal); }
static void closed(Win *w) { (void)w; free(txt); free(match); txt = match = NULL; }
const App app_journal = {.img = "journal", .name = "Journal", .words = "logs erreurs noyau evenements", .icon = I_LOG, .tile = 0xff23808a, .w = 980, .h = 580, .min_w = 560, .min_h = 320,
	.open = opened, .draw = draw, .action = action, .key = key, .tick = tick, .close = closed};
