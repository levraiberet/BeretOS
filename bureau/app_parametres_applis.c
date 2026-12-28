// Applications installees : celles du Magasin, les programmes Windows (cles Uninstall que leurs installateurs ecrivent
// dans le registre de la passerelle) et les applications du bureau. Desinstaller lance le vrai desinstalleur.
#include "app_parametres.h"
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>

#define MAXW 48
typedef struct { char key[200], name[96], version[32], cmd[400]; uint32_t kb; } WinApp;
static WinApp win[MAXW];
static int nwin;
static struct timespec reg_at;
static bool busy;
static char doing[96];

static const char *win_root(void) { return getenv("BUREAU_WINDOWS") ?: "/data/windows"; }

// registre.bin : pour chaque valeur, cle, nom (\1 : la cle elle-meme), type, taille, donnees. Ecrit par des programmes :
// tout est borne.
static bool str(const uint8_t **p, const uint8_t *end, char *out, size_t n) {
	uint32_t l;
	if (end - *p < 4) return false;
	memcpy(&l, *p, 4); *p += 4;
	if (l > 1 << 16 || (size_t)(end - *p) < l) return false;
	snprintf(out, n, "%.*s", (int)(l < n - 1 ? l : n - 1), (const char *)*p);
	*p += l;
	return true;
}
static void read_registry(void) {
	char path[300];
	snprintf(path, sizeof path, "%.250s/registre.bin", win_root());
	struct stat st;
	int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size > 8 << 20) { if (fd >= 0) close(fd); nwin = 0; reg_at.tv_sec = 0; return; }
	if (st.st_mtim.tv_sec == reg_at.tv_sec && st.st_mtim.tv_nsec == reg_at.tv_nsec) { close(fd); return; }
	reg_at = st.st_mtim;
	nwin = 0;
	uint8_t *d = malloc(st.st_size + 1);
	ssize_t len = d ? read(fd, d, st.st_size) : 0;
	close(fd);
	for (const uint8_t *p = d, *end = d + (len > 0 ? len : 0); d && p < end;) {
		char key[200], name[64], value[400];
		uint32_t type, size;
		if (!str(&p, end, key, sizeof key) || !str(&p, end, name, sizeof name) || end - p < 8) break;
		memcpy(&type, p, 4); memcpy(&size, p + 4, 4); p += 8;
		if (size > 1 << 20 || (size_t)(end - p) < size) break;
		const uint8_t *data = p;
		p += size;
		char *u = strcasestr(key, "\\CurrentVersion\\Uninstall\\");
		if (!u || strchr(u + 26, '\\')) continue;
		int i = 0;
		while (i < nwin && strcasecmp(win[i].key, key)) i++;
		if (i == nwin) {
			if (nwin == MAXW) continue;
			memset(&win[nwin], 0, sizeof *win);
			snprintf(win[nwin++].key, sizeof win->key, "%s", key);
		}
		snprintf(value, sizeof value, "%.*s", (int)(size < sizeof value - 1 ? size : sizeof value - 1), (const char *)data);
		if (!strcasecmp(name, "DisplayName")) snprintf(win[i].name, sizeof win->name, "%.95s", value);
		if (!strcasecmp(name, "DisplayVersion")) snprintf(win[i].version, sizeof win->version, "%.31s", value);
		if (!strcasecmp(name, "UninstallString")) snprintf(win[i].cmd, sizeof win->cmd, "%s", value);
		if (!strcasecmp(name, "EstimatedSize") && size == 4) memcpy(&win[i].kb, data, 4);
	}
	free(d);
	for (int i = 0; i < nwin; i++) if (!win[i].name[0]) win[i--] = win[--nwin];
}

// "C:\Program Files\X\uninstall.exe" /S : le chemin reel sous C:, sans tenir compte de la casse, et les arguments.
static bool resolve(const char *cmd, char *path, size_t n, char *args, size_t an) {
	char exe[400];
	const char *rest = "";
	if (*cmd == '"') {
		const char *q = strchr(cmd + 1, '"');
		if (!q) return false;
		snprintf(exe, sizeof exe, "%.*s", (int)(q - cmd - 1), cmd + 1);
		rest = q + 1;
	} else {
		const char *q = strcasestr(cmd, ".exe");
		if (!q) return false;
		snprintf(exe, sizeof exe, "%.*s", (int)(q + 4 - cmd), cmd);
		rest = q + 4;
	}
	if ((exe[0] != 'C' && exe[0] != 'c') || exe[1] != ':' || exe[2] != '\\') return false; // MsiExec et le reste : non
	snprintf(args, an, "%s", rest);
	snprintf(path, n, "%s", win_root());
	char *save, *part = strtok_r(exe + 3, "\\/", &save);
	for (; part; part = strtok_r(NULL, "\\/", &save)) {
		if (!strcmp(part, "..")) return false;
		DIR *d = opendir(path);
		struct dirent *e = NULL;
		while (d && (e = readdir(d)) && strcasecmp(e->d_name, part)) {}
		if (!d || !e) { if (d) closedir(d); return false; }
		size_t l = strlen(path);
		snprintf(path + l, n - l, "/%s", e->d_name);
		closedir(d);
		struct stat st;
		if (lstat(path, &st) || S_ISLNK(st.st_mode)) return false;
	}
	return true;
}

static void removed(char *out, int status, int arg) {
	busy = false;
	const char *why = strstr(out, "! ");
	char t[160];
	snprintf(t, sizeof t, "%.*s", why ? (int)strcspn(why + 2, "\n") : 100, why ? why + 2 : status ? "Voir le journal du Magasin." : doing);
	toast(I_APPS, status ? "Désinstallation impossible" : arg ? "Désinstalleur terminé" : "Application retirée", t);
	reg_at.tv_sec = 0;
	read_registry();
	wm_damage_all(); // le menu et la barre changent
}
static struct { char name[96], id[24], exe[500], args[400]; } pending;
static bool confirmed(void *arg, bool ok) {
	(void)arg;
	if (!ok || busy) return true;
	busy = true;
	snprintf(doing, sizeof doing, "%s", pending.name);
	if (pending.id[0]) job_run((const char *const[]){"atelier", "magasin", "retirer", pending.id, NULL}, removed, 0);
	else {
		static char a[400];
		snprintf(a, sizeof a, "%s", pending.args);
		const char *v[12] = {"/usr/bin/passerelle", pending.exe};
		int n = 2;
		char *save, *t = strtok_r(a, " ", &save);
		for (; t && n < 11; t = strtok_r(NULL, " ", &save)) v[n++] = t;
		v[n] = NULL;
		job_run(v, removed, 1);
	}
	params_redraw();
	return true;
}
static void ask_remove(void) {
	char t[300];
	snprintf(t, sizeof t, pending.id[0] ? "Désinstaller %s ?\nVos documents et réglages sont gardés." : "Désinstaller %s ?\nSon désinstalleur va s'ouvrir.", pending.name);
	Dialog d = {.title = "Désinstaller", .icon = I_APPS, .progress = -1, .text = t, .ok = "Désinstaller", .cancel = "Annuler", .done = confirmed};
	dialog_open(&d);
}

static const App *const *native(int *n) {
	const App *const *l;
	*n = magasin_apps(&l);
	return l;
}
static bool is_windows(const App *a) { return a->run && a->run[0] && a->run[0][0] == '/'; }
static const App *shortcut_of(const char *name) { // le raccourci du menu qui porte ce nom : son icone
	int n;
	const App *const *l = native(&n);
	for (int i = 0; i < n; i++) if (is_windows(l[i]) && (strcasestr(name, l[i]->name) || strcasestr(l[i]->name, name))) return l[i];
	return NULL;
}
static void entry(Page *p, const App *a, const char *name, const char *sub, int remove) { // remove : 0 aucun
	Rect r = p_card(p, a ? -2 : I_APP, name, sub, 0, 0, 0);
	if (!p_shown(p, r)) return;
	if (a) app_tile(a, r.x + 28, r.y + r.h / 2, 28);
	if (remove) p_button(r, 0, "Désinstaller", B_NORMAL, !busy, ZP_UNINSTALL, remove);
}
void applis_draw(Page *p) {
	char t[128], size[24];
	int n, shown = 0;
	const App *const *l = native(&n);
	if (busy) { snprintf(t, sizeof t, "Désinstallation de %s en cours", doing); p_note(p, t); }
	p_title(p, "Installées par le Magasin");
	for (int i = 0; i < n; i++) if (!is_windows(l[i])) { entry(p, l[i], l[i]->name, "Application BeretOS", i + 1); shown++; }
	if (!shown) p_note(p, "Aucune pour l'instant.");
	p_title(p, "Programmes Windows");
	for (int i = 0; i < nwin; i++) {
		fmt_bytes(size, sizeof size, win[i].kb * 1024.0);
		snprintf(t, sizeof t, "%s%s%s", win[i].version[0] ? win[i].version : "Version inconnue", win[i].kb ? "  ·  " : "", win[i].kb ? size : "");
		entry(p, shortcut_of(win[i].name), win[i].name, t, win[i].cmd[0] ? 1000 + i : 0);
	}
	shown = nwin;
	for (int i = 0; i < n; i++) { // ceux qui n'ont pas ecrit de desinstalleur
		if (!is_windows(l[i])) continue;
		bool known = false;
		for (int k = 0; k < nwin; k++) known |= strcasestr(win[k].name, l[i]->name) || strcasestr(l[i]->name, win[k].name);
		if (!known) { entry(p, l[i], l[i]->name, "Sans désinstalleur", 0); shown++; }
	}
	if (!shown) p_note(p, "Aucun programme installé.");
	p_title(p, "Livrées avec BeretOS");
	static const App *const builtin[] = {&app_fichiers, &app_terminal, &app_editeur, &app_calculatrice, &app_visionneuse, &app_firefox, &app_suivi, &app_conteneurs, &app_journal, &app_magasin};
	for (int i = 0; i < 10; i++) entry(p, builtin[i], builtin[i]->name, "Fait partie du système", 0);
}
void applis_action(int id, int arg) {
	if (id != ZP_UNINSTALL || busy) return;
	memset(&pending, 0, sizeof pending);
	if (arg >= 1000) {
		int i = arg - 1000;
		if (i >= nwin) return;
		snprintf(pending.name, sizeof pending.name, "%s", win[i].name);
		if (!resolve(win[i].cmd, pending.exe, sizeof pending.exe, pending.args, sizeof pending.args)) {
			toast(I_APPS, "Désinstallation impossible", "Son désinstalleur ne peut pas être lancé ici.");
			return;
		}
	} else {
		int n;
		const App *const *l = native(&n);
		if (arg < 1 || arg > n || !l[arg - 1]->run || !l[arg - 1]->run[3]) return;
		snprintf(pending.name, sizeof pending.name, "%s", l[arg - 1]->name);
		snprintf(pending.id, sizeof pending.id, "%s", l[arg - 1]->run[3]);
	}
	ask_remove();
}
void applis_enter(void) { reg_at.tv_sec = 0; read_registry(); }
void applis_close(void) { nwin = 0; reg_at.tv_sec = 0; }
void applis_tick(void) { read_registry(); } // un desinstalleur finit souvent apres son lanceur
