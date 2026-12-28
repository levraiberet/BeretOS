// Fenetre Proprietes : type, emplacement, taille (calculee a part), dates, lecture seule.
#include "app_fichiers.h"
#include <xkbcommon/xkbcommon-keysyms.h>

enum { Z_OK = 1, Z_RO };
typedef struct { uint64_t bytes, disk; int files, dirs; bool cut; } Count;
static Count *cnt;
static char **paths;
static int npaths, serial;
static bool counting, ready;
static Win *pw;
static struct stat st;
static time_t born;
static const App app_props;

static void walk(const char *p, int depth, dev_t dev) {
	struct stat s;
	if (lstat(p, &s) || cnt->files + cnt->dirs > 500000) { cnt->cut |= cnt->files + cnt->dirs > 500000; return; }
	cnt->disk += (uint64_t)s.st_blocks * 512;
	if (!S_ISDIR(s.st_mode)) { cnt->files++; cnt->bytes += s.st_size; return; }
	cnt->dirs++;
	if (depth > 100 || s.st_dev != dev) return;
	DIR *d = opendir(p);
	struct dirent *e;
	while (d && (e = readdir(d))) {
		char a[PATH_MAX];
		if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..") && path_join(a, p, e->d_name)) walk(a, depth + 1, dev);
	}
	if (d) closedir(d);
}
static void work(void) {
	alarm(60);
	for (int i = 0; i < npaths; i++) {
		struct stat s;
		if (lstat(paths[i], &s)) continue;
		walk(paths[i], 0, s.st_dev);
		if (S_ISDIR(s.st_mode) && cnt->dirs) cnt->dirs--; // le dossier lui-meme n'est pas compte
	}
}
static void done(char *out, int status, int arg) {
	(void)out;
	counting = false;
	if (arg != serial) { if (pw) { counting = true; memset(cnt, 0, sizeof *cnt); job_call(work, done, serial); } return; }
	ready = true;
	if (status) cnt->cut = true;
	if (pw) wm_damage(pw->r);
}
static void line_(Rect r, int *y, const char *k, const char *v) {
	text(rect(r.x + 20, *y, 130, 24), LEFT, F_REG, 13, T.dim, k);
	text(rect(r.x + 150, *y, r.w - 170, 24), LEFT, F_REG, 13, T.text, v);
	*y += 26;
}
static void sep(Rect r, int *y) { fill(rect(r.x + 20, *y + 4, r.w - 40, 1), T.line); *y += 12; }
static void when(char *b, size_t n, time_t t) { strftime(b, n, "%d/%m/%Y à %H:%M:%S", localtime(&t)); }
static void draw(Win *w, Rect r) {
	(void)w;
	if (!npaths) return;
	const char *p = paths[0], *name = path_base(p);
	bool dir = S_ISDIR(st.st_mode), one = npaths == 1;
	int t = dir ? -1 : ftype(name), y = r.y + 16;
	char b[PATH_MAX + 64], c[64];
	const char *pic = one ? fichiers_pic(name, dir) : "f-inconnu";
	picture(pic, r.x + 44, y + 22, 40);
	if (one) snprintf(b, sizeof b, "%s", name); else snprintf(b, sizeof b, "%d éléments", npaths);
	text(rect(r.x + 80, y + 10, r.w - 100, 26), LEFT, F_BOLD, 15, T.text, b);
	y += 52;
	sep(r, &y);
	if (one) {
		line_(r, &y, "Type", dir ? "Dossier de fichiers" : S_ISLNK(st.st_mode) ? "Lien" : t >= 0 ? ftype_at(t)->kind : "Fichier");
		if (!dir && t >= 0 && ftype_at(t)->open != O_AUTO) line_(r, &y, "S'ouvre avec", open_name(ftype_at(t)->open));
		if (S_ISLNK(st.st_mode)) { char l[PATH_MAX]; ssize_t n = readlink(p, l, sizeof l - 1); l[n > 0 ? n : 0] = 0; line_(r, &y, "Cible", l); }
	}
	path_dir(b, p);
	line_(r, &y, "Emplacement", b);
	if (!ready) line_(r, &y, "Taille", "Calcul…");
	else {
		fmt_bytes(c, sizeof c, cnt->bytes);
		snprintf(b, sizeof b, "%s (%llu octets)%s", c, (unsigned long long)cnt->bytes, cnt->cut ? " au moins" : "");
		line_(r, &y, "Taille", b);
		fmt_bytes(c, sizeof c, cnt->disk);
		line_(r, &y, "Sur le disque", c);
		if (dir || !one) { snprintf(b, sizeof b, "%d fichier%s, %d dossier%s", cnt->files, cnt->files > 1 ? "s" : "", cnt->dirs, cnt->dirs > 1 ? "s" : ""); line_(r, &y, "Contient", b); }
	}
	if (one) {
		sep(r, &y);
		if (born) { when(b, sizeof b, born); line_(r, &y, "Créé le", b); }
		when(b, sizeof b, st.st_mtime); line_(r, &y, "Modifié le", b);
		if (!dir) { when(b, sizeof b, st.st_atime); line_(r, &y, "Dernier accès", b); }
		sep(r, &y);
		snprintf(b, sizeof b, "%04o, propriétaire %d", st.st_mode & 07777, (int)st.st_uid);
		line_(r, &y, "Droits", b);
		if (!dir && S_ISREG(st.st_mode) && !ops_guarded(p)) {
			Rect box = rect(r.x + 150, y + 3, 18, 18);
			bool ro = !(st.st_mode & 0222);
			text(rect(r.x + 20, y, 130, 24), LEFT, F_REG, 13, T.dim, "Attributs");
			ui_zone(rect(box.x, y, 160, 24), Z_RO, 0);
			fill_round(box, 4, C_ALL, ro ? T.accent : T.field);
			stroke_round(box, 4, T.dim);
			if (ro) icon(I_CHECK, box.x + 9, box.y + 9, 14, T.on_accent);
			text(rect(box.x + 28, y, 140, 24), LEFT, F_REG, 13, T.text, "Lecture seule");
		}
	}
	ui_button(r.x + r.w - 20 - ui_button_w("OK"), r.y + r.h - 48, "OK", B_PRIMARY, true, Z_OK, 0);
}
static void act(Win *w, int id, int arg) {
	(void)arg;
	if (id == Z_OK) wm_close(w);
	else if (id == Z_RO) {
		mode_t m = st.st_mode & 07777;
		if (!chmod(paths[0], m & 0222 ? m & ~0222 : m | 0200)) stat(paths[0], &st);
	}
}
static bool key(Win *w, Key k) {
	if (k.sym != XKB_KEY_Escape && k.sym != XKB_KEY_Return) return false;
	wm_close(w);
	return true;
}
static void forget(void) { while (npaths) free(paths[--npaths]); free(paths); paths = NULL; }
static void closed(Win *w) { (void)w; pw = NULL; serial++; if (!counting) forget(); }
static const App app_props = {.name = "Propriétés", .icon = I_FILE, .tile = 0xff6a6a6a, .draw = draw, .action = act, .key = key, .close = closed};
void props_open(char **v, int n) {
	if (n < 1) return;
	if (pw) wm_close(pw);
	if (counting) { toast(I_FILE, "Calcul en cours", "Réessayez dans un instant."); return; }
	forget();
	if (!cnt) {
		void *m = mmap(NULL, sizeof *cnt, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
		if (m == MAP_FAILED) return;
		cnt = m;
	}
	paths = calloc(n, sizeof *paths);
	if (!paths) return;
	for (; npaths < n; npaths++) paths[npaths] = strdup(v[npaths]);
	if (lstat(paths[0], &st)) { toast(I_FILE, "Élément introuvable", path_base(paths[0])); forget(); return; }
	struct statx x;
	born = !statx(AT_FDCWD, paths[0], AT_SYMLINK_NOFOLLOW, STATX_BTIME, &x) && x.stx_mask & STATX_BTIME ? x.stx_btime.tv_sec : 0;
	ready = false;
	memset(cnt, 0, sizeof *cnt);
	char title[300];
	if (n == 1) snprintf(title, sizeof title, "Propriétés de %.200s", path_base(paths[0])); else snprintf(title, sizeof title, "Propriétés de %d éléments", n);
	pw = wm_free_open(&app_props, title, "fichiers", 440, imin(560, H - 60));
	if (!pw) return;
	counting = true;
	job_call(work, done, ++serial);
}
