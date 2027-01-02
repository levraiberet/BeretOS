// Magasin : la boutique d'applications natives (commande "magasin" des logiciels du SSD), leur place dans le menu,
// leurs icones, et la fenetre d'installation d'un .exe ou .msi ouvert depuis l'explorateur. Rien ne tourne au repos.
#include "app_commun.h"
#include <stdarg.h>
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#define MAXC 224 // applications du catalogue
#define MAXI 64  // installees
#define ROW 64
static const char *base_dir(void) { return getenv("MAGASIN") ?: "/data/magasin"; }

// --- applications installees : un .desktop et une icone .bico par application -------------------------
static struct { App app; char id[24], name[48], words[160], wm[48], img[200], lnk[400]; const char *run[5]; bool seen, tried, hidden; } inst[MAXI];
static const App *list[MAXI];
static int ninst;
static struct timespec seen_at;

static void line_of(const char *text, const char *key, char *out, size_t n) {
	out[0] = 0;
	size_t k = strlen(key);
	for (const char *l = text; l; l = strchr(l, '\n'), l = l ? l + 1 : NULL)
		if (!strncmp(l, key, k) && l[k] == '=') { snprintf(out, n, "%.*s", (int)strcspn(l + k + 1, "\n"), l + k + 1); return; }
}
// --- programmes Windows installes : les raccourcis que leurs installateurs posent dans le menu Demarrer de C: --------
// Ces dossiers appartiennent aux programmes eux-memes : aucun lien suivi, tailles et profondeur bornees.
static const char *win_root(void) { return getenv("BUREAU_WINDOWS") ?: "/data/windows"; }
static uint64_t mix(uint64_t h, const void *p, size_t n) { for (const uint8_t *b = p; n--; b++) h = (h ^ *b) * 0x100000001b3; return h; }
static int slot(const char *id) { // la meme case d'une fois sur l'autre : les pointeurs restent bons
	for (int i = 0; i < MAXI; i++) if (!strcmp(inst[i].id, id)) return i;
	for (int i = 0; i < MAXI; i++) if (!inst[i].id[0]) return i;
	return -1;
}
static void shortcut(int dir, const char *path, const char *file) {
	char text[4096], target[400], id[24];
	int fd = openat(dir, file, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	struct stat st;
	ssize_t n = fd >= 0 && !fstat(fd, &st) && S_ISREG(st.st_mode) ? read(fd, text, sizeof text - 1) : -1;
	if (fd >= 0) close(fd);
	if (n < 9 || memcmp(text, "BERETLNK", 8)) return;
	text[n] = 0;
	line_of(text, "cible", target, sizeof target);
	size_t t = strlen(target);
	if (t < 5 || strcasecmp(target + t - 4, ".exe")) return; // aides, pages et dossiers : hors du menu
	snprintf(id, sizeof id, "w%016llx", (unsigned long long)mix(0xcbf29ce484222325, path, strlen(path)));
	int at = slot(id);
	if (at < 0 || strlen(path) >= sizeof inst->lnk) return;
	const char *exe = strrchr(target, '\\');
	exe = exe ? exe + 1 : target;
	if (strcmp(inst[at].id, id)) inst[at].tried = false;
	snprintf(inst[at].id, sizeof inst[at].id, "%s", id);
	snprintf(inst[at].lnk, sizeof inst[at].lnk, "%s", path);
	snprintf(inst[at].name, sizeof inst[at].name, "%.*s", (int)strlen(file) - 4, file);
	snprintf(inst[at].words, sizeof inst[at].words, "windows programme %.100s", exe);
	snprintf(inst[at].wm, sizeof inst[at].wm, "%s", exe); // la passerelle nomme ses fenetres ainsi
	snprintf(inst[at].img, sizeof inst[at].img, "%.150s/windows/%s.bico", base_dir(), id);
	inst[at].run[0] = "/usr/bin/passerelle"; inst[at].run[1] = inst[at].lnk; inst[at].run[2] = NULL;
	inst[at].app = (App){.name = inst[at].name, .words = inst[at].words, .icon = I_APP, .tile = 0xff586b72, .run = inst[at].run, .id = inst[at].wm, .img = inst[at].img};
	inst[at].seen = true;
}
static uint64_t start_menu(int up, const char *name, const char *path, int depth, uint64_t h, bool take) { // empreinte, et lecture si take
	struct stat st;
	int fd = openat(up, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (fd < 0) return h;
	if (!fstat(fd, &st)) h = mix(h, &st.st_mtim, sizeof st.st_mtim);
	DIR *d = fdopendir(fd);
	if (!d) { close(fd); return h; }
	int left = 200;
	for (struct dirent *e; left-- && (e = readdir(d));) {
		if (e->d_name[0] == '.') continue;
		char sub[600];
		if (snprintf(sub, sizeof sub, "%s/%s", path, e->d_name) >= (int)sizeof sub) continue;
		size_t n = strlen(e->d_name);
		if (e->d_type == DT_DIR && depth) h = start_menu(fd, e->d_name, sub, depth - 1, h, take);
		else if (take && e->d_type == DT_REG && n > 4 && !strcasecmp(e->d_name + n - 4, ".lnk")) shortcut(fd, sub, e->d_name);
	}
	closedir(d);
	return h;
}
static uint64_t windows_apps(bool take) {
	static const char *const at[] = {"Users/beret/AppData/Roaming/Microsoft/Windows/Start Menu", "ProgramData/Microsoft/Windows/Start Menu"};
	uint64_t h = 0xcbf29ce484222325;
	for (int i = 0; i < 2; i++) {
		int fd = open(win_root(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
		char part[200], path[400];
		snprintf(part, sizeof part, "%s", at[i]);
		snprintf(path, sizeof path, "%.150s/%s", win_root(), at[i]);
		char *last = strrchr(part, '/');
		*last++ = 0;
		for (char *s = part, *p; fd >= 0 && (p = strsep(&s, "/"));) { // un dossier a la fois, sans suivre de lien
			int next = openat(fd, p, O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
			close(fd);
			fd = next;
		}
		if (fd < 0) continue;
		h = start_menu(fd, last, path, 4, h, take);
		close(fd);
	}
	return h;
}
static void win_icons(char *out, int status, int arg) { // une a la fois, une seule tentative chacune
	(void)out; (void)status;
	static bool on;
	if (arg) { on = false; wm_damage_all(); }
	for (int i = 0; i < MAXI && !on; i++) {
		if (!inst[i].seen || !inst[i].lnk[0] || inst[i].tried) continue;
		inst[i].tried = true;
		if (!access(inst[i].img, F_OK)) continue;
		static const char script[] = "mkdir -p \"${2%/*}\"; p=$(mktemp -u /run/beretos/icone-XXXXXX).png; passerelle --inspect \"$1\" \"$p\" >/dev/null 2>&1; "
			"[ -s \"$p\" ] && atelier python3 -I /usr/local/share/magasin/icone.py \"$p\" \"$2\" >/dev/null 2>&1; rm -f \"$p\"";
		const char *const c[] = {"sh", "-c", script, "sh", inst[i].lnk, inst[i].img, NULL};
		on = true;
		job_run(c, win_icons, 1);
	}
}
static void scan(void) {
	char dir[256], path[520], text[2048];
	snprintf(dir, sizeof dir, "%s/applis", base_dir());
	struct stat st;
	if (stat(dir, &st)) st.st_mtim = (struct timespec){0};
	static uint64_t win_at;
	uint64_t w = windows_apps(false);
	if (st.st_mtim.tv_sec == seen_at.tv_sec && st.st_mtim.tv_nsec == seen_at.tv_nsec && w == win_at) return;
	seen_at = st.st_mtim; win_at = w;
	for (int i = 0; i < MAXI; i++) inst[i].seen = false;
	DIR *d = opendir(dir);
	for (struct dirent *e; d && (e = readdir(d));) {
		char *dot = strrchr(e->d_name, '.');
		if (!dot || strcmp(dot, ".desktop") || dot - e->d_name >= (int)sizeof inst->id) continue;
		char id[24];
		snprintf(id, sizeof id, "%.*s", (int)(dot - e->d_name), e->d_name);
		int at = slot(id);
		snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
		if (at < 0 || read_file(path, text, sizeof text) <= 0) continue;
		snprintf(inst[at].id, sizeof inst[at].id, "%s", id);
		inst[at].lnk[0] = 0;
		line_of(text, "Name", inst[at].name, sizeof inst[at].name);
		line_of(text, "Keywords", inst[at].words, sizeof inst[at].words);
		line_of(text, "StartupWMClass", inst[at].wm, sizeof inst[at].wm);
		snprintf(inst[at].img, sizeof inst[at].img, "%.180s/%s.bico", dir, id);
		const char *const run[] = {"atelier", "magasin", "lancer", inst[at].id, NULL};
		memcpy(inst[at].run, run, sizeof run);
		inst[at].app = (App){.name = inst[at].name, .words = inst[at].words, .icon = I_APP, .tile = 0xff586b72, .run = inst[at].run,
			.id = inst[at].wm[0] ? inst[at].wm : inst[at].id, .img = inst[at].img};
		char hide[8];
		line_of(text, "NoDisplay", hide, sizeof hide);
		inst[at].hidden = !strcmp(hide, "true"); // un composant (.NET) : installe, mais rien a lancer
		inst[at].seen = inst[at].name[0] != 0;
	}
	if (d) closedir(d);
	windows_apps(true);
	win_icons(NULL, 0, 0);
	ninst = 0;
	for (int i = 0; i < MAXI; i++) { // par nom
		if (!inst[i].seen) { inst[i].id[0] = 0; continue; }
		if (inst[i].hidden) continue;
		int k = ninst++;
		while (k && strcasecmp(list[k - 1]->name, inst[i].name) > 0) { list[k] = list[k - 1]; k--; }
		list[k] = &inst[i].app;
	}
}
int magasin_apps(const App *const **out) { // appelee a chaque dessin du menu : un stat par seconde au plus
	static double next;
	if (now() >= next) { next = now() + 1; scan(); }
	*out = list;
	return ninst;
}
static const App *installed(const char *id) {
	for (int i = 0; i < MAXI; i++) if (inst[i].id[0] && !strcmp(inst[i].id, id)) return &inst[i].app;
	return NULL;
}
bool magasin_installe(const char *id) { scan(); return installed(id) != NULL; }

static struct { char path[200]; uint32_t *px; size_t n; } c[MAXC + MAXI];
static void pictures_drop(void) { // fenetre fermee : les icones du catalogue ne restent pas en memoire
	for (int i = 0; i < MAXC + MAXI; i++) if (strstr(c[i].path, "/icones/")) { free(c[i].px); c[i].px = NULL; c[i].path[0] = 0; }
}
bool magasin_picture(const char *path, int cx, int cy, int size) { // meme format qu'icones.bin, une seule image
	static int turn;
	struct stat st;
	int k = -1;
	for (int i = 0; i < MAXC + MAXI; i++) if (!strcmp(c[i].path, path)) { k = i; break; }
	if (k < 0 || !c[k].px) {
		if (stat(path, &st) || st.st_size < 40 || st.st_size > 1 << 20) return false;
		if (k < 0) k = turn++ % (MAXC + MAXI);
		free(c[k].px);
		c[k].px = malloc(st.st_size + 4);
		int fd = open(path, O_RDONLY | O_CLOEXEC);
		bool ok = fd >= 0 && c[k].px && read(fd, c[k].px, st.st_size) == st.st_size && !memcmp(c[k].px, "BICO", 4);
		if (fd >= 0) close(fd);
		if (!ok) { free(c[k].px); c[k].px = NULL; c[k].path[0] = 0; return false; }
		c[k].n = st.st_size / 4;
		snprintf(c[k].path, sizeof c[k].path, "%s", path);
	}
	const uint32_t *h = c[k].px;
	uint32_t ns = h[2];
	if (ns > 16 || 3 + ns > c[k].n) return false;
	size_t at = 3 + ns + 4; // entete, tailles, nom sur 16 octets
	for (uint32_t i = 0; i < ns; i++) {
		if ((int)h[3 + i] == size) {
			if (at + (size_t)size * size > c[k].n) return false;
			blit(h + at, size, size, cx - size / 2, cy - size / 2, true);
			return true;
		}
		at += (size_t)h[3 + i] * h[3 + i];
	}
	return false;
}


// --- catalogue ------------------------------------------------------------------------------------
enum { OP_INSTALL, OP_REMOVE, OP_UPDATE, OP_UPDATE_ALL, OP_CHECK };
typedef struct {
	char id[24], name[64], rem[96], cat[48], desc[256], words[200], editor[64], lic[96], ver[32], err[200];
	int mo, dl;
	bool deb, upd;
} Entry;
static Entry cat[MAXC];
static int ncat;
static bool loaded;
static char note[240]; // erreur qui ne tient a aucune application

static const char *const APPCATS[] = {"Productivité", "Internet", "Communication", "Photo et design", "Vidéo et son", "Développement", "Utilitaires", "Éducation", "Composants"};
static const char *const GAMECATS[] = {"Action", "Course et plateforme", "Stratégie", "Réflexion et cartes", "Rôle et aventure", "Émulateurs"};
#define NAPPCATS 9
#define NGAMECATS 6
#define GAME "Jeux / "
static bool is_game(const Entry *e) { return !strncmp(e->cat, GAME, strlen(GAME)); }
static const char *cat_name(const Entry *e) { return is_game(e) ? e->cat + strlen(GAME) : e->cat; }
static int find(const char *id) { for (int i = 0; i < ncat; i++) if (!strcmp(cat[i].id, id)) return i; return -1; }
static bool present(int i) { return installed(cat[i].id) != NULL; }
static bool component(const char *id) { return !strncmp(id, "dotnet", 6) || !strcmp(id, "aspnet"); } // .NET : rien a ouvrir

static void parse(char *out) { // la sortie de "magasin liste" : 14 champs separes par des tabulations
	int n = 0;
	for (char *s = out; s && *s && n < MAXC;) {
		char *next = strchr(s, '\n'), *f[14];
		if (next) *next++ = 0;
		int k = 0;
		while (k < 14 && s) f[k++] = strsep(&s, "\t");
		s = next;
		if (k < 14) continue;
		Entry *e = &cat[n++];
		char err[200] = "";
		if (!strcmp(e->id, f[0])) memcpy(err, e->err, sizeof err); // l'erreur reste affichee apres relecture
		memset(e, 0, sizeof *e);
		memcpy(e->err, err, sizeof err);
		snprintf(e->id, sizeof e->id, "%s", f[0]);
		e->upd = !strcmp(f[1], "maj");
		snprintf(e->name, sizeof e->name, "%s", f[2]);
		snprintf(e->rem, sizeof e->rem, "%s", f[3]);
		snprintf(e->cat, sizeof e->cat, "%s", f[4]);
		e->mo = atoi(f[5]);
		snprintf(e->desc, sizeof e->desc, "%s", f[6]);
		snprintf(e->words, sizeof e->words, "%s", f[8]);
		snprintf(e->editor, sizeof e->editor, "%s", f[9]);
		snprintf(e->lic, sizeof e->lic, "%s", f[10]);
		e->dl = atoi(f[11]);
		snprintf(e->ver, sizeof e->ver, "%s", f[12]);
		e->deb = !strcmp(f[13], "deb");
	}
	if (n) ncat = n;
}

// --- file d'attente : une operation a la fois, la suivante part toute seule ------------------------
typedef struct { int op; char id[24]; bool quiet; } Task;
static Task queue[32];
static int nq, pct, gen;
static bool running, cancelling, msi_busy; // msi_busy : une copie .msi en cours
static char step[120];
static void store_changed(void);
static void task_over(const Task *t, bool ok, bool cancelled, const char *why);
static void load(void);
static void next_task(void);

static int queued(const char *id) { // place dans la file, ou -1
	for (int i = 0; i < nq; i++) if (!strcmp(queue[i].id, id) && queue[i].op != OP_CHECK) return i;
	return -1;
}
static bool checking(void) { for (int i = 0; i < nq; i++) if (queue[i].op == OP_CHECK) return true; return false; }
static void follow(char *out, int status, int g);
static void follow_on(void) { // l'avancement, une fois par seconde, seulement pendant une operation
	char cmd[300];
	snprintf(cmd, sizeof cmd, "sleep 1; cat %.200s/avancement 2>/dev/null", base_dir());
	const char *const c[] = {"sh", "-c", cmd, NULL};
	job_run(c, follow, gen);
}
static void follow(char *out, int status, int g) {
	(void)status;
	if (g != gen || !running) return;
	char *m = strchr(out, ' ');
	if (m) {
		out[strcspn(out, "\n")] = 0;
		pct = iclamp(atoi(out), 0, 100);
		snprintf(step, sizeof step, "%s", m + 1);
		store_changed();
	}
	follow_on();
}
static void task_done(char *out, int status, int g) {
	if (g != gen || !running) return;
	Task t = queue[0];
	bool cancelled = cancelling;
	const char *why = "L'opération a échoué. Le détail est dans /data/magasin/journal.log.";
	for (char *s = out; s; s = strchr(s, '\n'), s = s ? s + 1 : NULL) if (s[0] == '!' && s[1] == ' ') why = s + 2;
	char reason[200];
	snprintf(reason, sizeof reason, "%.*s", (int)strcspn(why, "\n"), why);
	memmove(queue, queue + 1, --nq * sizeof *queue);
	running = cancelling = false; step[0] = 0; pct = 0;
	seen_at.tv_sec = -1; // relire tout de suite
	scan();
	task_over(&t, !status, cancelled, reason);
	load();
	next_task();
	store_changed();
	wm_damage_all(); // le menu et la barre changent
}
static void next_task(void) {
	static const char *const verb[] = {"installer", "retirer", "maj", "maj", "verifier"};
	if (running || !nq) return;
	Task *t = &queue[0];
	const char *c[] = {"atelier", "magasin", verb[t->op], t->id[0] ? t->id : NULL, NULL};
	running = true; cancelling = false; pct = 0; gen = (gen + 1) & 0xffff;
	snprintf(step, sizeof step, t->op == OP_CHECK ? "Recherche de mises à jour" : "Préparation");
	char p[256];
	snprintf(p, sizeof p, "%s/avancement", base_dir());
	unlink(p); // celui de la fois d'avant
	job_run(c, task_done, gen);
	follow_on();
}
static bool enqueue(int op, const char *id, bool quiet) {
	int i = find(id);
	if (op != OP_REMOVE && !sys.online) {
		if (!quiet) toast(I_APP, "Hors connexion", "Choisissez un réseau Wi-Fi, puis réessayez.");
		return false;
	}
	if ((id[0] && queued(id) >= 0) || (op == OP_CHECK && checking()) || nq >= (int)(sizeof queue / sizeof *queue)) return false;
	if (i >= 0) cat[i].err[0] = 0;
	note[0] = 0;
	queue[nq] = (Task){.op = op, .quiet = quiet};
	snprintf(queue[nq++].id, sizeof queue->id, "%s", id);
	next_task();
	store_changed();
	return true;
}
static void cancel_task(int at) {
	if (at < 0 || at >= nq) return;
	if (at == 0 && running) { // elle s'arrete ; task_done fera le reste
		if (queue[0].op == OP_REMOVE || cancelling) return;
		static const char *const c[] = {"atelier", "magasin", "annuler", NULL};
		cancelling = true;
		snprintf(step, sizeof step, "Annulation");
		job_run(c, NULL, 0);
	} else {
		memmove(queue + at, queue + at + 1, (nq - at - 1) * sizeof *queue);
		nq--;
	}
	store_changed();
}

// --- chargement ------------------------------------------------------------------------------------
static bool icons_done, icons_busy;
static void icons_ready(char *out, int status, int arg) {
	(void)out; (void)arg;
	icons_busy = false; icons_done = !status;
	store_changed();
}
static void icons_load(void) {
	if (icons_done || icons_busy) return;
	static const char *const c[] = {"atelier", "magasin", "icones", NULL};
	icons_busy = true;
	job_run(c, icons_ready, 0);
}
static void loaded_list(char *out, int status, int arg) {
	(void)arg;
	loaded = true;
	parse(out);
	if (status == 3) snprintf(note, sizeof note, "Les logiciels sont absents du SSD. Installez-les depuis le PC.");
	else if (!ncat) snprintf(note, sizeof note, "Catalogue illisible.");
	else icons_load();
	store_changed();
}
static void load(void) {
	static const char *const c[] = {"atelier", "magasin", "liste", NULL};
	job_run(c, loaded_list, 0);
}

// --- dessin commun ---------------------------------------------------------------------------------
static Rect view; // zone de defilement en cours : les clics hors d'elle ne comptent pas
static bool zone(Rect r, int id, int arg) {
	Rect c = empty(view) ? r : intersect(r, view);
	return !empty(c) && ui_zone(c, id, arg);
}
static bool seen_rect(Rect r) { return empty(view) || !empty(intersect(r, view)); }

// Texte sur plusieurs lignes ; renvoie le nombre de lignes. draw faux : on mesure.
static int wrap(int x, int y, int w, int lh, int font, int size, Color c, int max, const char *p, bool draw) {
	int n = 0;
	while (*p && n < max) {
		int end = 0, cut = 0;
		char l[320];
		while (p[end] && p[end] != '\n' && end < 300) {
			do end++; while ((p[end] & 0xc0) == 0x80);
			snprintf(l, sizeof l, "%.*s", end, p);
			if (text_w(font, size, l) > w) { do end--; while (end > 0 && (p[end] & 0xc0) == 0x80); break; }
			if (!p[end] || p[end] == ' ' || p[end] == '\n') cut = end;
		}
		if (p[end] && p[end] != '\n' && cut) end = cut;
		if (end < 1) end = 1;
		snprintf(l, sizeof l, "%.*s", n == max - 1 && p[end] ? (int)strlen(p) : end, p); // derniere ligne : coupee par text()
		if (draw) text(rect(x, y + n * lh, w, lh), LEFT, font, size, c, l);
		p += end; p += *p == ' ' || *p == '\n'; n++;
	}
	return n;
}
static void size_text(char *out, size_t n, int mo) {
	if (mo >= 1000) snprintf(out, n, "%d,%d Go", mo / 1000, mo % 1000 / 100);
	else snprintf(out, n, "%d Mo", mo);
}
// L'icone d'une application du catalogue, installee ou non ("magasin icones" les prepare).
static void icon_of(const char *id, char *out, size_t n) { snprintf(out, n, "%.200s/icones/%.23s.bico", base_dir(), id); }
static void logo(int i, int cx, int cy, int size) {
	char img[256];
	icon_of(cat[i].id, img, sizeof img);
	const App *a = installed(cat[i].id);
	if (magasin_picture(img, cx, cy, size) || (a && magasin_picture(a->img, cx, cy, size))) return;
	char first[2] = {(char)toupper((unsigned char)cat[i].name[cat[i].name[0] == '.']), 0}; // en gris : la couleur est aux vraies icones ; ".NET" : N
	fill_round(rect(cx - size / 2, cy - size / 2, size, size), size / 4, C_ALL, T.track);
	text(rect(cx - size / 2, cy - size / 2, size, size), CENTER, F_BOLD, size / 2, T.text, first);
}
static void progress_bar(Rect r, int percent, bool busy) {
	fill_round(r, r.h / 2, C_ALL, T.line);
	if (busy && percent > 0) fill_round(rect(r.x, r.y, imax(r.h, r.w * percent / 100), r.h), r.h / 2, C_ALL, T.accent);
}
// Un bouton de largeur choisie ; eteint : dessine mais sans clic.
static void pill(Rect r, const char *label, int style, bool on, int id, int arg) {
	bool h = on && zone(r, id, arg), down = on && ui_pressed(intersect(r, empty(view) ? r : view), id, arg);
	Color bg = T.raised, fg = T.text;
	if (style == B_PRIMARY) { bg = T.accent; fg = T.on_accent; }
	if (style == B_DANGER) { bg = T.danger; fg = T.on_danger; }
	if (style == B_GHOST) bg = h ? T.hover : 0;
	if (!on) { bg = T.track; fg = T.dim; }
	if (style == B_NORMAL && h) bg = T.hover;
	if (bg) fill_round(r, 5, C_ALL, bg);
	if (h && (style == B_PRIMARY || style == B_DANGER)) fill_round(r, 5, C_ALL, theme_light ? 0x26ffffff : 0x22000000);
	if (down) fill_round(r, 5, C_ALL, 0x26000000);
	if (on && style == B_NORMAL) stroke_round(r, 5, T.edge);
	text(rect(r.x + 4, r.y + down, r.w - 8, r.h), CENTER, F_BOLD, 14, fg, label);
}

// --- la fenetre de la boutique ---------------------------------------------------------------------
enum { ZM_NAV = 1, ZM_BACK, ZM_SEARCH, ZM_SUGG, ZM_CLEAR, ZM_CARD, ZM_GET, ZM_OPEN, ZM_UPD, ZM_CANCEL, ZM_CHIP, ZM_MORE, ZM_DOTS, ZM_SLIDE, ZM_DETMENU,
	ZM_MENU, ZM_ASK, ZM_UPDALL, ZM_CHECK, ZM_BROWSE, ZM_ROWMENU, ZM_BG };
enum { P_HOME, P_APPS, P_GAMES, P_LIB, P_SEARCH, P_DETAIL, P_LIST };
enum { C_OPEN = 1, C_UPDATE, C_REMOVE };
typedef struct { int page, arg, chip, scroll; } Page;
static Page now_, hist[24];
static int nhist, slide, sugg_hi = -1, menu_for = -1, ask_for = -1;
static bool typing, sugg;
static char query[48];
static Menu menu;
static Ask ask;
static Win *store;

// Les rangees choisies a la main de la page d'accueil.
static const struct { const char *title, *ids; } PICKS[] = {
	{"Les essentiels", "libreoffice chromium vlc thunderbird gimp keepassxc fileroller telegram discord spotify vscode"},
	{"À la place de vos logiciels Windows", "libreoffice gimp inkscape geany fileroller okular kdenlive audacity thunderbird baobab remmina"},
	{"Jeux à découvrir", "supertuxkart luanti openttd wesnoth xonotic supertux freeciv aisleriot openrct2 flare hyperrogue"},
	{"Créer", "krita blender obs kdenlive inkscape darktable audacity musescore freecad lmms scribus"},
};
#define NPICKS 4
static const struct { const char *id, *line; } SLIDES[] = {
	{"libreoffice", "Texte, tableur et présentations, compatibles avec Word, Excel et PowerPoint."},
	{"gimp", "Retouchez vos photos avec des calques, des masques et des filtres."},
	{"supertuxkart", "Des courses de karts en 3D, seul ou entre amis."},
	{"blender", "Modélisez, animez et rendez des scènes en 3D."},
};
#define NSLIDES 4

static int picks(const char *ids, int *out, int max) {
	int n = 0;
	for (const char *s = ids; *s && n < max;) {
		char id[24];
		int k = strcspn(s, " ");
		snprintf(id, sizeof id, "%.*s", k, s);
		int i = find(id);
		if (i >= 0) out[n++] = i;
		s += k; s += *s == ' ';
	}
	return n;
}
// Minuscules et sans accents, pour chercher "video" et trouver "Vidéo".
static void fold(const char *s, char *out, size_t n) {
	static const char *const from[] = {"é", "è", "ê", "ë", "à", "â", "î", "ï", "ô", "ö", "û", "ù", "ü", "ç", "É", "È", "µ"};
	static const char to[] = "eeeeaaiioouuuceeu";
	size_t k = 0;
	while (*s && k + 1 < n) {
		int hit = -1;
		for (int i = 0; i < 17 && hit < 0; i++) if (!strncmp(s, from[i], strlen(from[i]))) hit = i;
		if (hit >= 0) { out[k++] = to[hit]; s += strlen(from[hit]); }
		else out[k++] = tolower((unsigned char)*s++);
	}
	out[k] = 0;
}
static int rank(int i, const char *q) { // 0 : ne convient pas ; sinon le nom compte plus que les mots
	const Entry *e = &cat[i];
	char t[260];
	fold(e->name, t, sizeof t);
	if (!strncmp(t, q, strlen(q))) return 5;
	if (strstr(t, q)) return 4;
	fold(e->rem, t, sizeof t);
	if (strstr(t, q)) return 3;
	fold(e->words, t, sizeof t);
	if (strstr(t, q)) return 2;
	char u[200];
	snprintf(u, sizeof u, "%s %s", e->cat, e->editor);
	fold(u, t, sizeof t);
	return strstr(t, q) ? 1 : 0;
}
static int results(int *out, int max) {
	char q[96];
	int n = 0;
	fold(query, q, sizeof q);
	if (!q[0]) return 0;
	for (int r = 5; r > 0; r--) for (int i = 0; i < ncat && n < max; i++) if (rank(i, q) == r) out[n++] = i;
	return n;
}
static int updates(void) { int n = 0; for (int i = 0; i < ncat; i++) n += cat[i].upd && present(i); return n; }

static void go(int page, int arg) {
	menu.on = ask.on = false; sugg = typing = false;
	if (now_.page == page && now_.arg == arg && page != P_SEARCH) { if (store) store->scroll = 0; return; }
	if (nhist == 24) memmove(hist, hist + 1, --nhist * sizeof *hist);
	now_.scroll = store ? store->scroll : 0;
	if (!(now_.page == P_SEARCH && page == P_SEARCH)) hist[nhist++] = now_;
	now_ = (Page){.page = page, .arg = arg};
	if (store) store->scroll = 0;
}
static void back(void) {
	menu.on = ask.on = false; sugg = typing = false;
	if (!nhist) return;
	now_ = hist[--nhist];
	if (store) store->scroll = now_.scroll;
	if (now_.page != P_SEARCH) query[0] = 0;
}

// Le bouton d'une application, selon son etat : Obtenir, Ouvrir, Mettre a jour, ou l'avancement.
static void state_button(int i, Rect r, bool primary) {
	int q = queued(cat[i].id);
	if (q >= 0) {
		bool run = q == 0 && running;
		char s[48];
		if (!run) snprintf(s, sizeof s, "En attente");
		else if (queue[0].op == OP_REMOVE) snprintf(s, sizeof s, "Désinstallation…");
		else snprintf(s, sizeof s, "%s %d %%", cancelling ? "Annulation" : queue[0].op == OP_INSTALL ? "Installation" : "Mise à jour", pct);
		text(rect(r.x, r.y + r.h / 2 - 17, r.w, 22), CENTER, F_REG, 13, T.text, s);
		progress_bar(rect(r.x + 4, r.y + r.h / 2 + 9, r.w - 8, 4), pct, run);
		return;
	}
	if (present(i) && cat[i].upd) pill(r, "Mettre à jour", B_PRIMARY, sys.online, ZM_UPD, i);
	else if (present(i) && component(cat[i].id)) pill(r, "Installé", B_NORMAL, false, ZM_CARD, i);
	else if (present(i)) pill(r, "Ouvrir", primary ? B_PRIMARY : B_NORMAL, true, ZM_OPEN, i);
	else pill(r, cat[i].err[0] ? "Réessayer" : "Obtenir", primary ? B_PRIMARY : B_NORMAL, sys.online, ZM_GET, i);
}

#define CARD_W 164
#define CARD_H 204
static void card(int i, Rect r) {
	if (!seen_rect(r)) return;
	bool h = zone(r, ZM_CARD, i);
	fill_round(rect(r.x, r.y + 1, r.w, r.h), 8, C_ALL, 0x18000000);
	fill_round(r, 8, C_ALL, h ? T.hover : T.surface);
	stroke_round(r, 8, T.edge);
	logo(i, r.x + r.w / 2, r.y + 52, 64);
	text(rect(r.x + 10, r.y + 94, r.w - 20, 22), CENTER, F_BOLD, 14, T.text, cat[i].name);
	text(rect(r.x + 10, r.y + 118, r.w - 20, 20), CENTER, F_REG, 12, cat[i].err[0] ? T.warn : T.dim, cat[i].err[0] ? "Échec" : cat_name(&cat[i]));
	if (present(i) && !cat[i].upd && !component(cat[i].id) && queued(cat[i].id) < 0) text(rect(r.x + 10, r.y + 138, r.w - 20, 18), CENTER, F_REG, 12, T.dim, "Installé");
	state_button(i, rect(r.x + 14, r.y + r.h - 44, r.w - 28, 32), false);
}
// Grille qui remplit la largeur ; renvoie le bas.
static int grid(const int *list, int n, int x, int y, int w) {
	int cols = imax(1, (w + 12) / (CARD_W + 12)), cw = (w - (cols - 1) * 12) / cols;
	for (int k = 0; k < n; k++) card(list[k], rect(x + k % cols * (cw + 12), y + k / cols * (CARD_H + 12), cw, CARD_H));
	return y + (n + cols - 1) / cols * (CARD_H + 12);
}
// Une rangee titree, autant de cartes qu'il en tient, et "Voir tout".
static int row(const char *title, const int *list, int n, int x, int y, int w, int more) {
	int cols = imax(1, (w + 12) / (CARD_W + 12));
	if (!n) return y;
	Rect head = rect(x, y, w, 34);
	if (seen_rect(head)) {
		text(rect(x, y, w - 120, 30), LEFT, F_BOLD, 18, T.text, title);
		if (n > cols && more >= 0) pill(rect(x + w - 104, y, 104, 30), "Voir tout  ›", B_GHOST, true, ZM_MORE, more);
	}
	return grid(list, imin(n, cols), x, y + 38, w) + 14;
}

static void banner(Rect r) {
	int list[1], i;
	slide = iclamp(slide, 0, NSLIDES - 1);
	if (!picks(SLIDES[slide].id, list, 1)) return;
	i = list[0];
	if (!seen_rect(r)) return;
	bool h = zone(r, ZM_CARD, i);
	Color a = theme_light ? 0xfff6f7f8 : 0xff353a40, b = theme_light ? 0xffd9dde2 : 0xff1f2226;
	Rect old = gfx_clip(r);
	fill_round(r, 8, C_ALL, b);
	ellipse(r.x + r.w - 170, r.y + r.h / 2, 250, 190, theme_light ? 0xffe6e9ed : 0xff2a2e33);
	ellipse(r.x + r.w - 170, r.y + r.h / 2, 150, 120, a);
	gfx_unclip(old);
	if (h) stroke_round(r, 8, T.dim);
	else stroke_round(r, 8, T.edge);
	if (r.w > 560) logo(i, r.x + r.w - 170, r.y + r.h / 2, 96);
	int tw = r.w > 560 ? r.w - 380 : r.w - 56;
	text(rect(r.x + 28, r.y + 22, tw, 20), LEFT, F_BOLD, 12, T.dim, "À LA UNE");
	text(rect(r.x + 28, r.y + 46, tw, 40), LEFT, F_BOLD, 28, T.text, cat[i].name);
	wrap(r.x + 28, r.y + 92, tw, 22, F_REG, 15, T.text, 2, SLIDES[slide].line, true);
	state_button(i, rect(r.x + 28, r.y + 150, 148, 36), true);
	int dx = r.x + r.w / 2 - NSLIDES * 9;
	for (int k = 0; k < NSLIDES; k++) {
		Rect d = rect(dx + k * 18, r.y + r.h - 22, 16, 16);
		zone(d, ZM_DOTS, k);
		ellipse(d.x + 8, d.y + 8, k == slide ? 4.5f : 3, k == slide ? 4.5f : 3, k == slide ? T.text : T.dim);
	}
}

static int page_home(int x, int y, int w) {
	banner(rect(x, y, w, 236));
	y += 260;
	for (int p = 0; p < NPICKS; p++) {
		int list[16], n = picks(PICKS[p].ids, list, 16);
		y = row(PICKS[p].title, list, n, x, y, w, p);
	}
	return y;
}
static int of_category(const char *name, bool game, int *out) {
	int n = 0;
	for (int i = 0; i < ncat; i++) if (is_game(&cat[i]) == game && (!name || !strcmp(cat_name(&cat[i]), name))) out[n++] = i;
	return n;
}
static int page_cats(int x, int y, int w, bool game) {
	const char *const *names = game ? GAMECATS : APPCATS;
	int nn = game ? NGAMECATS : NAPPCATS, list[MAXC];
	char title[64];
	snprintf(title, sizeof title, "%s", game ? "Jeux" : "Applications");
	text(rect(x, y, w, 36), LEFT, F_BOLD, 24, T.text, title);
	y += 46;
	for (int k = -1, cx = x; k < nn; k++) { // les pastilles de categorie, sur une ou deux lignes
		const char *s = k < 0 ? "Tout" : names[k];
		int cw = text_w(F_BOLD, 14, s) + 28;
		if (cx + cw > x + w) { cx = x; y += 40; }
		pill(rect(cx, y, cw, 32), s, now_.chip == k + 1 ? B_PRIMARY : B_NORMAL, true, ZM_CHIP, k + 1);
		cx += cw + 8;
	}
	y += 52;
	if (now_.chip) {
		int n = of_category(names[now_.chip - 1], game, list);
		return grid(list, n, x, y, w);
	}
	for (int k = 0; k < nn; k++) {
		int n = of_category(names[k], game, list);
		y = row(names[k], list, n, x, y, w, 100 + k);
	}
	return y;
}
static int page_list(int x, int y, int w) { // "Voir tout" d'une rangee de l'accueil
	int list[MAXC], n = picks(PICKS[now_.arg].ids, list, MAXC);
	text(rect(x, y, w, 36), LEFT, F_BOLD, 24, T.text, PICKS[now_.arg].title);
	return grid(list, n, x, y + 50, w);
}
static int page_search(int x, int y, int w) {
	int list[MAXC], n = results(list, MAXC);
	char t[120];
	snprintf(t, sizeof t, n ? "Résultats pour « %s » (%d)" : "Aucun résultat pour « %s »", query, n);
	text(rect(x, y, w, 36), LEFT, F_BOLD, 22, T.text, t);
	if (!n) {
		wrap(x, y + 48, w, 22, F_REG, 14, T.dim, 3, "Essayez un autre mot, ou le nom du logiciel Windows que vous cherchez à remplacer (Word, Photoshop, WinRAR…).", true);
		return y + 130;
	}
	return grid(list, n, x, y + 50, w);
}

static void info_bar(Rect r, const char *s, bool warn) {
	fill_round(r, 6, C_ALL, T.surface);
	stroke_round(r, 6, warn ? T.warn : T.edge);
	ellipse(r.x + 22, r.y + 20, 8, 8, warn ? T.warn : T.dim);
	text(rect(r.x + 14, r.y + 12, 16, 16), CENTER, F_BOLD, 12, T.surface, "!");
	wrap(r.x + 42, r.y + 10, r.w - 54, 20, F_REG, 14, T.text, 2, s, true);
}

static int fact(int x, int y, int w, const char *label, const char *value) { // une tuile d'information
	Rect r = rect(x, y, w, 68);
	if (seen_rect(r)) {
		fill_round(r, 8, C_ALL, T.surface);
		stroke_round(r, 8, T.edge);
		text(rect(x + 12, y + 10, w - 24, 20), LEFT, F_REG, 12, T.dim, label);
		text(rect(x + 12, y + 34, w - 24, 22), LEFT, F_BOLD, 14, T.text, value);
	}
	return x + w + 12;
}
static bool base_present(bool deb) { for (int i = 0; i < ncat; i++) if (cat[i].deb == deb && present(i)) return true; return false; }
static int page_detail(Win *w, int x, int y, int wd) {
	int i = now_.arg;
	if (i < 0 || i >= ncat) return y;
	const Entry *e = &cat[i];
	bool in = present(i);
	logo(i, x + 52, y + 52, 96);
	int tx = x + 124, tw = wd - 124;
	text(rect(tx, y, tw, 40), LEFT, F_BOLD, 28, T.text, e->name);
	text(rect(tx, y + 42, tw, 20), LEFT, F_REG, 14, T.text, e->editor);
	char s[200];
	snprintf(s, sizeof s, "%s%s%s", is_game(e) ? "Jeu · " : "", cat_name(e), e->rem[0] ? "" : "");
	text(rect(tx, y + 64, tw, 20), LEFT, F_REG, 13, T.dim, s);
	Rect b = rect(tx, y + 92, 168, 36);
	state_button(i, b, true);
	int q = queued(e->id), bx = tx + 180;
	if (q >= 0 && !(q == 0 && running && queue[0].op == OP_REMOVE)) { pill(rect(bx, y + 92, 96, 36), "Annuler", B_NORMAL, true, ZM_CANCEL, i); bx += 108; }
	if (in && q < 0) {
		Rect m = rect(bx, y + 92, 40, 36);
		bool h = zone(m, ZM_DETMENU, i);
		fill_round(m, 5, C_ALL, h ? T.hover : T.raised);
		stroke_round(m, 5, T.edge);
		icon(I_MORE, m.x + 20, m.y + 18, 18, T.text);
		bx += 52;
	}
	if (q == 0 && running) text(rect(bx, y + 92, imax(0, x + wd - bx), 36), LEFT, F_REG, 13, T.dim, step);
	y += 148;
	if (e->err[0]) { info_bar(rect(x, y, wd, 56), e->err, true); y += 68; }
	if (!in && !sys.online) { info_bar(rect(x, y, wd, 40), "Hors connexion : l'installation demande Internet.", false); y += 52; }
	char size[32], dl[32];
	size_text(size, sizeof size, e->mo);
	size_text(dl, sizeof dl, e->dl);
	snprintf(s, sizeof s, e->deb ? "Environ %s" : "%s au plus", size);
	int cols = wd >= 720 ? 4 : 2, fw = (wd - (cols - 1) * 12) / cols, fx = x;
	fx = fact(fx, y, fw, "Place sur le disque", s);
	fx = fact(fx, y, fw, "Téléchargement", e->deb ? "Selon l'éditeur" : dl);
	if (cols == 2) { y += 80; fx = x; }
	fx = fact(fx, y, fw, "Version", e->ver[0] ? e->ver : "La dernière de l'éditeur");
	fact(fx, y, fw, "Licence", e->lic);
	y += 92;
	text(rect(x, y, wd, 28), LEFT, F_BOLD, 18, T.text, "Description");
	y += 36;
	y += 22 * wrap(x, y, imin(wd, 760), 22, F_REG, 14, T.text, 8, e->desc, true) + 8;
	if (e->rem[0]) {
		snprintf(s, sizeof s, "Peut remplacer : %s.", e->rem);
		y += 22 * wrap(x, y, imin(wd, 760), 22, F_REG, 14, T.dim, 3, s, true) + 8;
	}
	y += 14;
	text(rect(x, y, wd, 28), LEFT, F_BOLD, 18, T.text, "Informations");
	y += 36;
	const char *info[][2] = {
		{"Éditeur", e->editor}, {"Catégorie", cat_name(e)},
		{"Provenance", !e->deb ? "Dépôts signés d'Alpine Linux" : !strcmp(e->id, "discord") || !strcmp(e->id, "obsidian") ? "Paquet de l'éditeur, téléchargé chez lui" : "Dépôt signé de l'éditeur"},
		{"Taille comptée", e->deb ? "Estimation" : "Composants partagés compris, lue dans l'index du dépôt"},
		{"Première installation", base_present(e->deb) ? NULL : e->deb ? "Ajoute aussi la base de compatibilité Debian" : "Ajoute aussi la base commune (environ 390 Mo)"},
	};
	for (int k = 0; k < 5; k++) {
		if (!info[k][1] || (in && k == 4)) continue;
		text(rect(x, y, 190, 24), LEFT, F_REG, 14, T.dim, info[k][0]);
		text(rect(x + 196, y, wd - 196, 24), LEFT, F_REG, 14, T.text, info[k][1]);
		y += 28;
	}
	y += 20;
	int list[MAXC], n = of_category(cat_name(e), is_game(e), list), m = 0;
	for (int k = 0; k < n; k++) if (list[k] != i) list[m++] = list[k];
	(void)w;
	return row(is_game(e) ? "Dans le même genre" : "Dans la même catégorie", list, m, x, y, wd, -1);
}

static int lib_line(int i, int x, int y, int w, int kind) { // kind : 0 file d'attente, 1 mise a jour, 2 installee
	Rect r = rect(x, y, w, 68);
	if (!seen_rect(r)) return y + 76;
	bool h = zone(r, ZM_CARD, i);
	fill_round(r, 8, C_ALL, h ? T.hover : T.surface);
	stroke_round(r, 8, T.edge);
	logo(i, x + 38, y + 34, 40);
	int right = x + w - 12, q = queued(cat[i].id);
	char sub[160], size[32];
	size_text(size, sizeof size, cat[i].mo);
	snprintf(sub, sizeof sub, "%s · %s%s%s", cat[i].editor, cat_name(&cat[i]), cat[i].ver[0] ? " · " : "", cat[i].ver);
	if (kind == 0) {
		bool run = q == 0 && running;
		if (!(run && (queue[0].op == OP_REMOVE || cancelling))) { pill(rect(right - 96, y + 18, 96, 32), "Annuler", B_NORMAL, true, ZM_CANCEL, i); right -= 108; }
		int bw = imin(260, w / 3);
		char p[16] = "";
		if (run && queue[0].op != OP_REMOVE) snprintf(p, sizeof p, "%d %%", pct);
		text(rect(right - bw, y + 12, bw - 48, 22), LEFT, F_REG, 13, T.dim, run ? step : "En attente");
		text(rect(right - 48, y + 12, 48, 22), RIGHT, F_REG, 13, T.text, p);
		progress_bar(rect(right - bw, y + 44, bw, 4), pct, run && queue[0].op != OP_REMOVE);
		right -= bw + 16;
	} else {
		Rect m = rect(right - 36, y + 18, 36, 32);
		bool mh = zone(m, ZM_ROWMENU, i);
		if (mh) fill_round(m, 5, C_ALL, T.track);
		icon(I_MORE, m.x + 18, m.y + 16, 18, T.text);
		right -= 48;
		state_button(i, rect(right - 132, y + 18, 132, 32), false);
		right -= 144;
	}
	text(rect(x + 72, y + 10, right - x - 80, 24), LEFT, F_BOLD, 15, T.text, cat[i].name);
	text(rect(x + 72, y + 36, right - x - 80, 20), LEFT, F_REG, 13, cat[i].err[0] ? T.warn : T.dim, cat[i].err[0] ? cat[i].err : sub);
	return y + 76;
}
static int page_library(int x, int y, int w) {
	int up = updates(), nin = 0, idle = 0; // idle : a jour et rien en cours, pour le titre "Installees"
	for (int i = 0; i < ncat; i++) nin += present(i), idle += present(i) && !cat[i].upd && queued(cat[i].id) < 0;
	text(rect(x, y, w, 36), LEFT, F_BOLD, 24, T.text, "Bibliothèque");
	y += 48;
	bool chk = checking();
	pill(rect(x, y, 232, 34), chk ? "Recherche en cours…" : "Rechercher des mises à jour", B_NORMAL, !chk && sys.online && nin, ZM_CHECK, 0);
	if (nin) pill(rect(x + 244, y, 164, 34), "Tout mettre à jour", up ? B_PRIMARY : B_NORMAL, sys.online && nq == 0, ZM_UPDALL, 0);
	y += 50;
	bool all = running && queue[0].op == OP_UPDATE_ALL;
	if (all) {
		text(rect(x, y, w, 22), LEFT, F_REG, 14, T.text, step);
		progress_bar(rect(x, y + 28, w - 108, 4), pct, true);
		pill(rect(x + w - 96, y + 12, 96, 32), "Annuler", B_NORMAL, !cancelling, ZM_CANCEL, -1);
		y += 56;
	}
	int n = 0;
	for (int k = 0; k < nq; k++) if (find(queue[k].id) >= 0) n++;
	if (n) {
		text(rect(x, y, w, 28), LEFT, F_BOLD, 16, T.text, "En cours");
		y += 36;
		for (int k = 0; k < nq; k++) if (find(queue[k].id) >= 0) y = lib_line(find(queue[k].id), x, y, w, 0);
		y += 8;
	}
	if (up) {
		char t[64];
		snprintf(t, sizeof t, "Mises à jour disponibles (%d)", up);
		text(rect(x, y, w, 28), LEFT, F_BOLD, 16, T.text, t);
		y += 36;
		for (int i = 0; i < ncat; i++) if (cat[i].upd && present(i) && queued(cat[i].id) < 0) y = lib_line(i, x, y, w, 1);
		y += 8;
	}
	if (idle) {
		text(rect(x, y, w, 28), LEFT, F_BOLD, 16, T.text, "Installées");
		y += 36;
		for (int i = 0; i < ncat; i++) if (present(i) && !cat[i].upd && queued(cat[i].id) < 0) y = lib_line(i, x, y, w, 2);
	} else if (!nin && !n) {
		text(rect(x, y + 30, w, 26), CENTER, F_BOLD, 16, T.text, "Aucune application installée ici");
		text(rect(x, y + 60, w, 22), CENTER, F_REG, 14, T.dim, "Ce que vous installez depuis la boutique apparaîtra dans cette page.");
		pill(rect(x + w / 2 - 100, y + 96, 200, 34), "Parcourir les applications", B_PRIMARY, true, ZM_BROWSE, 0);
		y += 150;
	}
	return y;
}

// Les pictogrammes du rail, dessines : maison, carres, manette, livres.
static void nav_icon(int k, int cx, int cy, Color c) {
	if (k == 0) {
		line(cx - 9, cy - 1, cx, cy - 9, 1.6f, c); line(cx, cy - 9, cx + 9, cy - 1, 1.6f, c);
		line(cx - 6.5f, cy - 2, cx - 6.5f, cy + 8, 1.6f, c); line(cx + 6.5f, cy - 2, cx + 6.5f, cy + 8, 1.6f, c);
		line(cx - 6.5f, cy + 8, cx + 6.5f, cy + 8, 1.6f, c);
	} else if (k == 1) {
		for (int i = 0; i < 4; i++) stroke_round(rect(cx - 9 + i % 2 * 10, cy - 9 + i / 2 * 10, 8, 8), 2, c);
		for (int i = 0; i < 4; i++) stroke_round(rect(cx - 8 + i % 2 * 10, cy - 8 + i / 2 * 10, 6, 6), 1, c);
	} else if (k == 2) {
		stroke_round(rect(cx - 11, cy - 6, 22, 14), 7, c);
		stroke_round(rect(cx - 10, cy - 5, 20, 12), 6, c);
		fill(rect(cx - 7, cy, 6, 2), c); fill(rect(cx - 5, cy - 2, 2, 6), c);
		ellipse(cx + 4, cy + 2, 1.5f, 1.5f, c); ellipse(cx + 7, cy - 1, 1.5f, 1.5f, c);
	} else {
		stroke_round(rect(cx - 10, cy - 9, 5, 18), 1, c); stroke_round(rect(cx - 3, cy - 9, 5, 18), 1, c);
		line(cx + 4.5f, cy - 8, cx + 8.5f, cy + 8, 1.6f, c); line(cx + 8, cy - 9, cx + 12, cy + 7, 1.6f, c);
		line(cx + 4.5f, cy - 8, cx + 8, cy - 9, 1.6f, c); line(cx + 8.5f, cy + 8, cx + 12, cy + 7, 1.6f, c);
	}
}
#define RAIL 76
#define TOP 56
static void rail(Rect r) {
	static const char *const name[] = {"Accueil", "Applications", "Jeux", "Bibliothèque"};
	static const int page[] = {P_HOME, P_APPS, P_GAMES, P_LIB};
	for (int k = 0; k < 4; k++) {
		Rect b = rect(r.x + 3, k < 3 ? r.y + 6 + k * 62 : r.y + r.h - 66, RAIL - 6, 58);
		bool on = now_.page == page[k], h = ui_zone(b, ZM_NAV, page[k]);
		if (on || h) fill_round(b, 6, C_ALL, T.hover);
		if (on) fill_round(rect(b.x, b.y + 16, 3, 26), 1, C_ALL, T.accent);
		nav_icon(k, b.x + b.w / 2, b.y + 21, on ? T.text : T.dim);
		text(rect(b.x - 4, b.y + 36, b.w + 8, 18), CENTER, on ? F_BOLD : F_REG, 11, on ? T.text : T.dim, name[k]);
		int up = k == 3 ? updates() : 0;
		if (up) {
			char t[8];
			snprintf(t, sizeof t, "%d", imin(up, 99));
			fill_round(rect(b.x + b.w - 26, b.y + 3, 22, 17), 8, C_ALL, T.accent);
			text(rect(b.x + b.w - 26, b.y + 3, 22, 17), CENTER, F_BOLD, 11, T.on_accent, t);
		}
	}
}
static void top_bar(Win *w, Rect r) {
	if (nhist) ui_icon_button(rect(r.x + 8, r.y + 11, 36, 34), I_BACK, true, ZM_BACK, 0);
	int sw = imin(460, r.w - 120);
	Rect f = rect(r.x + (r.w - sw) / 2, r.y + 11, sw, 34);
	ui_field(f, "", "", typing && w->focus < 0, ZM_SEARCH, 0);
	icon(I_SEARCH, f.x + 18, f.y + 17, 16, T.dim);
	int tw = text_w(F_REG, 14, query);
	Rect old = gfx_clip(rect(f.x + 34, f.y, f.w - 68, f.h));
	int tx = f.x + 34 - imax(0, tw + 4 - (f.w - 68));
	if (query[0]) text_at(F_REG, 14, tx, f.y + 22, T.text, query);
	else text(rect(f.x + 34, f.y, f.w - 44, f.h), LEFT, F_REG, 14, T.dim, "Rechercher des applications et des jeux");
	if (typing && w->focus < 0) fill(rect(tx + (query[0] ? tw + 1 : 0), f.y + 8, 1, 18), T.accent);
	gfx_unclip(old);
	if (query[0]) ui_icon_button(rect(f.x + f.w - 32, f.y + 3, 28, 28), I_CLOSE, true, ZM_CLEAR, 0);
}
static void suggestions(Win *w, Rect r) {
	int list[6], n = sugg && typing ? results(list, 6) : 0;
	if (!n) return;
	int sw = imin(460, r.w - 120);
	Rect m = rect(r.x + (r.w - sw) / 2, r.y + 49, sw, n * 46 + 12);
	(void)w;
	shadow(m, 8, 18, T.shadow);
	fill_round(m, 8, C_ALL, T.surface);
	stroke_round(m, 8, T.line);
	for (int k = 0; k < n; k++) {
		Rect l = rect(m.x + 6, m.y + 6 + k * 46, m.w - 12, 46);
		bool h = ui_zone(l, ZM_SUGG, list[k]);
		if (h || sugg_hi == k) fill_round(l, 5, C_ALL, T.hover);
		logo(list[k], l.x + 24, l.y + 23, 32);
		text(rect(l.x + 50, l.y + 3, l.w - 60, 22), LEFT, F_BOLD, 14, T.text, cat[list[k]].name);
		text(rect(l.x + 50, l.y + 23, l.w - 60, 18), LEFT, F_REG, 12, T.dim, cat_name(&cat[list[k]]));
	}
}

static void draw(Win *w, Rect r) {
	store = w;
	scan();
	view = rect(0, 0, 0, 0);
	Rect body = rect(r.x + RAIL, r.y + TOP, r.w - RAIL, r.h - TOP);
	fill_round(body, 8, C_TL | C_BR, T.panel);
	fill(rect(body.x, body.y, body.w, 1), T.line);
	fill(rect(body.x, body.y, 1, body.h), T.line);
	Rect clip = rect(body.x + 1, body.y + 1, body.w - 2, body.h - 2);
	if (!loaded) text(clip, CENTER, F_REG, 14, T.dim, "Lecture du catalogue…");
	else {
		view = clip;
		Rect old = gfx_clip(clip);
		int cw = imin(clip.w - 48, 1180), x = clip.x + (clip.w - cw) / 2, top = clip.y + 20 - w->scroll, y = top;
		if (note[0]) { info_bar(rect(x, y, cw, 48), note, true); y += 62; }
		if (!sys.online && now_.page != P_DETAIL) { info_bar(rect(x, y, cw, 48), "Vous êtes hors connexion. Les applications installées restent utilisables ; installer ou mettre à jour demande Internet.", false); y += 62; }
		if (now_.page == P_HOME) y = page_home(x, y, cw);
		else if (now_.page == P_APPS || now_.page == P_GAMES) y = page_cats(x, y, cw, now_.page == P_GAMES);
		else if (now_.page == P_LIB) y = page_library(x, y, cw);
		else if (now_.page == P_LIST) y = page_list(x, y, cw);
		else if (now_.page == P_SEARCH) y = page_search(x, y, cw);
		else y = page_detail(w, x, y, imin(cw, 1000));
		gfx_unclip(old);
		ui_scroll(w, clip, y - top + 32);
		view = rect(0, 0, 0, 0);
	}
	rail(rect(r.x, r.y, RAIL, r.h));
	top_bar(w, rect(r.x + RAIL, r.y, r.w - RAIL, TOP));
	suggestions(w, rect(r.x + RAIL, r.y, r.w - RAIL, TOP));
	menu_draw(&menu, r, ZM_MENU);
	ask_draw(&ask, r, ZM_ASK);
}

static void open_app(int i) { if (installed(cat[i].id)) wm_launch(installed(cat[i].id)); }
static void app_menu(Win *w, int i) {
	menu_open(&menu, mouse_x - 8, mouse_y + 12);
	menu_for = i;
	if (!component(cat[i].id)) menu_add(&menu, "Ouvrir", C_OPEN, true);
	if (cat[i].upd) menu_add(&menu, "Mettre à jour", C_UPDATE, sys.online);
	if (menu.n) menu_add(&menu, NULL, 0, false);
	menu_add(&menu, "Désinstaller", C_REMOVE, true);
	(void)w;
}
static void command(int cmd) {
	int i = menu_for;
	if (i < 0 || i >= ncat) return;
	if (cmd == C_OPEN) open_app(i);
	if (cmd == C_UPDATE) enqueue(OP_UPDATE, cat[i].id, false);
	if (cmd == C_REMOVE) {
		char t[96];
		snprintf(t, sizeof t, "Désinstaller %s ?", cat[i].name);
		ask_for = i;
		ask_open(&ask, 0, t, "L'application sera retirée de ce PC.\nVos documents et vos réglages sont conservés.", "Désinstaller", true);
	}
}
static void action(Win *w, int id, int arg) {
	if (id == ZM_ASK) { if (ask_pick(&ask, arg) == A_OK && ask_for >= 0) enqueue(OP_REMOVE, cat[ask_for].id, false); return; }
	if (id == ZM_MENU) { if (arg >= 0) command(menu_pick(&menu, arg)); else menu.on = false; return; }
	if (id != ZM_SEARCH && id != ZM_CLEAR) typing = sugg = false;
	if (id == ZM_NAV) { query[0] = 0; go(arg, 0); }
	if (id == ZM_BACK) back();
	if (id == ZM_SEARCH) { typing = true; sugg = query[0] != 0; sugg_hi = -1; w->focus = -1; }
	if (id == ZM_CLEAR) { query[0] = 0; sugg = false; typing = true; if (now_.page == P_SEARCH) back(), typing = true; }
	if (id == ZM_SUGG || id == ZM_CARD) go(P_DETAIL, arg);
	if (id == ZM_GET) enqueue(OP_INSTALL, cat[arg].id, false);
	if (id == ZM_UPD) enqueue(OP_UPDATE, cat[arg].id, false);
	if (id == ZM_OPEN) open_app(arg);
	if (id == ZM_CANCEL) cancel_task(arg < 0 ? 0 : queued(cat[arg].id));
	if (id == ZM_CHIP) { now_.chip = arg; w->scroll = 0; }
	if (id == ZM_DOTS) slide = arg;
	if (id == ZM_MORE) {
		if (arg >= 100) { now_.chip = arg - 99; w->scroll = 0; }
		else go(P_LIST, arg);
	}
	if (id == ZM_DETMENU || id == ZM_ROWMENU) app_menu(w, arg);
	if (id == ZM_UPDALL) enqueue(OP_UPDATE_ALL, "", false);
	if (id == ZM_CHECK) enqueue(OP_CHECK, "", false);
	if (id == ZM_BROWSE) go(P_APPS, 0);
}
static bool key(Win *w, Key k) {
	if (ask.on) { if (ask_key(&ask, k) == A_OK && ask_for >= 0) enqueue(OP_REMOVE, cat[ask_for].id, false); wm_damage_app(&app_magasin); return true; }
	if (menu.on) { int c = menu_key(&menu, k); if (c > 0) command(c); wm_damage_app(&app_magasin); return true; }
	if ((k.mods & M_ALT) && k.sym == XKB_KEY_Left) { back(); wm_damage_app(&app_magasin); return true; }
	if (w->focus >= 0) return false;
	int list[6], n = typing && sugg ? results(list, 6) : 0;
	if (k.sym == XKB_KEY_Escape) {
		if (sugg) sugg = false;
		else if (query[0]) { query[0] = 0; typing = false; if (now_.page == P_SEARCH) back(); }
		else if (nhist) back();
		else return false;
	} else if (n && (k.sym == XKB_KEY_Down || k.sym == XKB_KEY_Up)) {
		sugg_hi = (sugg_hi + (k.sym == XKB_KEY_Down ? 1 : sugg_hi < 0 ? 0 : n - 1) + (k.sym == XKB_KEY_Down ? 0 : 0) + n) % n;
	} else if ((k.sym == XKB_KEY_Return || k.sym == XKB_KEY_KP_Enter) && typing && query[0]) {
		int at = sugg_hi;
		if (at >= 0 && at < n) go(P_DETAIL, list[at]);
		else go(P_SEARCH, 0);
	} else if ((k.mods & M_CTRL) && (k.sym == XKB_KEY_f || k.sym == XKB_KEY_e)) {
		typing = true;
	} else if (field_key(query, sizeof query, k)) {
		typing = true; sugg = query[0] != 0; sugg_hi = -1;
		if (now_.page == P_SEARCH) w->scroll = 0;
	} else return false;
	wm_damage_app(&app_magasin);
	return true;
}
static void reset_view(void) {
	now_ = (Page){.page = P_HOME}; nhist = 0; slide = 0; query[0] = 0; typing = sugg = false; menu.on = ask.on = false;
}
static void opened(Win *w) {
	static double checked;
	store = w;
	reset_view();
	note[0] = 0;
	load();
	// Une recherche de mises a jour discrete, au plus une par heure, et seulement boutique ouverte.
	if (sys.online && (!checked || now() - checked > 3600)) {
		bool any = false;
		scan();
		for (int i = 0; i < MAXI; i++) any |= inst[i].id[0] && !inst[i].lnk[0];
		if (any) { checked = now(); enqueue(OP_CHECK, "", true); }
	}
}
static void closed(Win *w) { (void)w; store = NULL; reset_view(); pictures_drop(); }

// --- un .exe, un .msi ou un document ouvert depuis Fichiers : la fenetre d'installation, comme Windows 11 ------
enum { E_RUN, E_INSTALL, E_OPEN, E_BUSY, E_DONE, E_FAIL, E_NONE, E_MSI, E_MSI_BUSY, E_STOPPED };
static struct {
	Win *w;
	int state, turn;
	char path[1024], name[96], id[24], img[256], who[128], size[32], version[32], title[160], body[640];
	bool console, file, runnable, launch; // file : path est un document a ouvrir avec l'application
} x;
enum { S_OK = 1, S_CANCEL, S_ALT, S_CHECK };
#define SET_W 520

// Le programme Windows est-il un de ceux du catalogue (le meme), ou remplace-t-on seulement son usage ?
static int match(const char *what, bool *exact) {
	// "~" : autre logiciel du meme usage, cherche n'importe ou dans le nom ; sinon le nom doit commencer ainsi.
	static const char *const alias[][2] = {
		{"vscode", "vscode"}, {"visualstudiocode", "vscode"}, {"obsidian", "obsidian"}, {"discord", "discord"}, {"spotify", "spotify"}, {"libreoffice", "libreoffice"},
		{"thunderbird", "thunderbird"}, {"mozillathunderbird", "thunderbird"}, {"vlc", "vlc"}, {"videolanvlc", "vlc"}, {"gimp", "gimp"}, {"inkscape", "inkscape"}, {"keepassxc", "keepassxc"},
		{"qbittorrent", "qbittorrent"}, {"filezilla", "filezilla"}, {"telegram", "telegram"}, {"tsetup", "telegram"}, {"audacity", "audacity"}, {"krita", "krita"}, {"blender", "blender"},
		{"obsstudio", "obs"}, {"handbrake", "handbrake"}, {"kdenlive", "kdenlive"}, {"shotcut", "shotcut"}, {"freecad", "freecad"}, {"openscad", "openscad"}, {"kicad", "kicad"},
		{"darktable", "darktable"}, {"stellarium", "stellarium"}, {"supertuxkart", "supertuxkart"}, {"openttd", "openttd"}, {"wesnoth", "wesnoth"}, {"mumble", "mumble"}, {"putty", "putty"},
		{"wireshark", "wireshark"}, {"chromium", "chromium"}, {"librewolf", "librewolf"}, {"musescore", "musescore"}, {"lmms", "lmms"}, {"mixxx", "mixxx"}, {"scummvm", "scummvm"},
		{"ppsspp", "ppsspp"}, {"meld", "meld"}, {"geany", "geany"},
		{"~photoshop", "gimp"}, {"~paint.net", "pinta"}, {"~illustrator", "inkscape"}, {"~microsoftoffice", "libreoffice"}, {"~officesetup", "libreoffice"}, {"~keepass", "keepassxc"},
		{"~winscp", "filezilla"}, {"~utorrent", "qbittorrent"}, {"~bittorrent", "qbittorrent"}, {"~outlook", "thunderbird"}, {"~chromesetup", "chromium"}, {"~googlechrome", "chromium"},
		{"~notepad++", "geany"}, {"~npp.", "geany"}, {"~winrar", "fileroller"}, {"~7zip", "fileroller"}, {"~whatsapp", "zapzap"}, {"~teamspeak", "mumble"}, {"~acrobat", "okular"},
		{"~acrordr", "okular"}, {"~premiere", "kdenlive"}, {"~itunes", "rhythmbox"}, {"~signal", "flare"}, {"~minecraft", "luanti"}, {"~ccleaner", "czkawka"}};
	char t[256];
	size_t n = 0;
	for (const char *s = what; *s && n < sizeof t - 1; s++) if (!strchr(" -_", *s)) t[n++] = tolower((unsigned char)*s);
	t[n] = 0;
	for (size_t a = 0; a < sizeof alias / sizeof *alias; a++) {
		bool near = alias[a][0][0] == '~';
		if (near ? !strstr(t, alias[a][0] + 1) : strncmp(t, alias[a][0], strlen(alias[a][0]))) continue;
		int i = find(alias[a][1]);
		if (i >= 0) { *exact = !near; return i; }
	}
	return -1;
}
// Un installateur, et non le programme lui-meme : c'est lui qu'on remplace par la version native.
static bool installer_like(const char *file, const char *product, int i) {
	static const char *const words[] = {"setup", "install", "win32", "win64", "windows"};
	for (int k = 0; k < 5; k++) if (strcasestr(file, words[k]) || strcasestr(product, words[k])) return true;
	const char *id = cat[i].id;
	return !strcmp(id, "discord") || !strcmp(id, "spotify") || !strcmp(id, "obsidian") || !strcmp(id, "vscode");
}

typedef struct { const char *ok, *cancel, *alt; bool check, bar; } Buttons;
static Buttons buttons(void) {
	static char alt[96];
	Buttons b = {0};
	int i = find(x.id);
	switch (x.state) {
	case E_RUN:
		b = (Buttons){.ok = "Exécuter", .cancel = "Annuler"};
		if (i >= 0) { snprintf(alt, sizeof alt, present(i) ? "Ouvrir la version native" : "Installer la version native"); b.alt = alt; }
		break;
	case E_INSTALL: b = (Buttons){.ok = "Installer", .cancel = "Annuler", .check = true, .alt = x.runnable ? "Exécuter le fichier quand même" : NULL}; break;
	case E_OPEN: b = (Buttons){.ok = "Ouvrir", .cancel = "Fermer", .alt = x.runnable ? "Exécuter le fichier quand même" : NULL}; break;
	case E_BUSY: b = (Buttons){.cancel = "Annuler", .ok = "Masquer", .bar = true}; break;
	case E_DONE: b = (Buttons){.ok = "Ouvrir", .cancel = "Fermer"}; break;
	case E_MSI: b = (Buttons){.ok = "Installer", .cancel = "Annuler"}; break;
	case E_MSI_BUSY: b = (Buttons){.cancel = "Masquer", .bar = true}; break;
	case E_FAIL: b = (Buttons){.ok = i >= 0 ? "Réessayer" : NULL, .cancel = "Fermer"}; break;
	default: b = (Buttons){.cancel = "Fermer"};
	}
	return b;
}
// Dessine (ou mesure seulement) la fenetre ; renvoie la hauteur voulue.
static int setup_layout(Rect r, bool draw_it) {
	Buttons b = buttons();
	int y = r.y + 24, px = r.x + 24, full = r.w - 48, tw = full - 88;
	int n = wrap(px, y, tw, 28, F_BOLD, 20, T.text, 3, x.title, draw_it);
	if (draw_it) {
		if (!x.img[0] || !magasin_picture(x.img, r.x + r.w - 56, r.y + 56, 64)) {
			if (!x.img[0] || !magasin_picture(x.img, r.x + r.w - 56, r.y + 56, 48)) {
				fill_round(rect(r.x + r.w - 88, r.y + 24, 64, 64), 12, C_ALL, T.raised);
				icon(I_APP, r.x + r.w - 56, r.y + 56, 34, T.text);
			}
		}
	}
	y += n * 28 + 6;
	char line_[200];
	const char *meta[3][2] = {{"Éditeur", x.who}, {"Version", x.version}, {"Taille", x.size}};
	for (int k = 0; k < 3; k++) {
		if (!meta[k][1][0]) continue;
		snprintf(line_, sizeof line_, "%s : %s", meta[k][0], meta[k][1]);
		if (draw_it) text(rect(px, y, tw, 20), LEFT, F_REG, 13, T.dim, line_);
		y += 20;
	}
	y = imax(y, r.y + 96) + 12;
	y += 21 * wrap(px, y, full, 21, F_REG, 14, T.text, 9, x.body, draw_it) + 8;
	if (b.check) {
		Rect c = rect(px, y + 6, 20, 20);
		if (draw_it) {
			bool h = ui_zone(rect(px, y, 280, 32), S_CHECK, 0);
			fill_round(c, 4, C_ALL, x.launch ? T.accent : h ? T.hover : T.field);
			if (!x.launch) stroke_round(c, 4, T.dim);
			else icon(I_CHECK, c.x + 10, c.y + 10, 16, T.on_accent);
			text(rect(px + 30, y, 260, 32), LEFT, F_REG, 14, T.text, "Lancer quand c'est prêt");
		}
		y += 40;
	}
	if (b.bar) {
		int q = queued(x.id);
		bool msi = x.state == E_MSI_BUSY, run = q == 0 && running;
		char p[16] = "";
		if (!msi && run) snprintf(p, sizeof p, "%d %%", pct);
		if (draw_it) {
			text(rect(px, y, full - 60, 22), LEFT, F_REG, 13, T.text, msi ? "Copie des fichiers" : run ? step : "En attente de la fin d'une autre opération");
			text(rect(px + full - 56, y, 56, 22), RIGHT, F_REG, 13, T.text, p);
			progress_bar(rect(px, y + 28, full, 6), msi ? 40 : pct, msi || run);
		}
		y += 46;
	}
	y += 14;
	Rect foot = rect(r.x, y, r.w, 68);
	if (draw_it) {
		fill_round(foot, 7, C_BL | C_BR, T.panel);
		fill(rect(foot.x, foot.y, foot.w, 1), T.line);
		int right = r.x + r.w - 24;
		if (b.cancel) { int w = imax(112, ui_button_w(b.cancel)); right -= w; pill(rect(right, y + 18, w, 32), b.cancel, b.ok ? B_NORMAL : B_PRIMARY, true, S_CANCEL, 0); right -= 8; }
		if (b.ok) { int w = imax(112, ui_button_w(b.ok)); right -= w; pill(rect(right, y + 18, w, 32), b.ok, B_PRIMARY, true, S_OK, 0); right -= 8; }
		if (b.alt) pill(rect(px - 8, y + 18, imin(right - px, ui_button_w(b.alt)), 32), b.alt, B_GHOST, true, S_ALT, 0);
	}
	return y + 68 - r.y;
}
static void setup_draw(Win *w, Rect r) {
	(void)w;
	view = rect(0, 0, 0, 0);
	setup_layout(r, true);
}
static void setup_answer(int what);
static void setup_action(Win *w, int id, int arg) {
	(void)w; (void)arg;
	if (id == S_CHECK) x.launch = !x.launch;
	else setup_answer(id);
	if (x.w) wm_damage(x.w->r);
}
static bool setup_key(Win *w, Key k) {
	if (k.sym == XKB_KEY_Escape) { // ferme ou annule ; une installation en cours continue, masquee
		if (x.state == E_BUSY || x.state == E_MSI_BUSY) wm_close(w);
		else setup_answer(S_CANCEL);
		return true;
	}
	if ((k.sym == XKB_KEY_Return || k.sym == XKB_KEY_KP_Enter) && w->focus < 0) {
		if (x.state != E_BUSY && buttons().ok) setup_answer(S_OK);
		if (x.w) wm_damage(x.w->r);
		return true;
	}
	return false;
}
static void setup_closed(Win *w) { if (x.w == w) x.w = NULL; }
static const App app_setup = {.name = "Installation", .icon = I_APP, .tile = 0xff6a6a6a, .draw = setup_draw, .action = setup_action, .key = setup_key, .close = setup_closed};
static void setup_hide(void) { if (x.w) wm_close(x.w); x.w = NULL; }
static void setup_show(void) {
	int h = setup_layout(rect(0, 0, SET_W - 2, 0), false) + 37;
	if (!x.w) { x.w = wm_free_open(&app_setup, "Programme d'installation", "magasin", SET_W, h); return; }
	wm_damage(inset(x.w->r, -48));
	x.w->r.h = h;
	wm_damage(inset(x.w->r, -48));
}
static void native_facts(int i) { // les lignes de la version native
	snprintf(x.who, sizeof x.who, "%s", cat[i].editor);
	snprintf(x.version, sizeof x.version, "%s", cat[i].ver);
	char s[24];
	size_text(s, sizeof s, cat[i].mo);
	snprintf(x.size, sizeof x.size, cat[i].deb ? "environ %s" : "%s au plus", s);
	icon_of(cat[i].id, x.img, sizeof x.img);
}
static void store_changed(void) {
	wm_damage_app(&app_magasin);
	if (x.w) wm_damage(x.w->r);
}
static void open_doc(void) {
	const char *const c[] = {"atelier", "magasin", "lancer", x.id, x.path, NULL};
	char t[120];
	int i = find(x.id);
	snprintf(t, sizeof t, "%s s'ouvre", i >= 0 ? cat[i].name : x.id);
	toast(I_FILE, t, "Un instant.");
	job_run(c, NULL, 0);
}
static void run_file(void);
static void start_native(int i) { // ouvre l'application, avec le document s'il y en a un
	if (x.file) open_doc();
	else open_app(i);
}
static void task_over(const Task *t, bool ok, bool cancelled, const char *why) {
	int i = find(t->id);
	bool mine = x.state == E_BUSY && !strcmp(t->id, x.id);
	if (t->op == OP_CHECK) {
		if (t->quiet) return;
		if (!ok && !cancelled) { snprintf(note, sizeof note, "%s", why); toast(I_APP, "Recherche de mises à jour impossible", why); }
		else toast(I_APP, "Recherche terminée", "La Bibliothèque montre les mises à jour disponibles.");
		return;
	}
	const char *name = i >= 0 ? cat[i].name : "Applications";
	char title[120];
	if (cancelled && !ok) {
		toast(I_APP, "Annulé", name);
		if (mine) setup_hide(), x.state = E_NONE;
		return;
	}
	if (!ok) {
		if (i >= 0) snprintf(cat[i].err, sizeof cat[i].err, "%s", why);
		else snprintf(note, sizeof note, "%s", why);
		snprintf(title, sizeof title, "%s : échec", name);
		toast(I_APP, title, why);
		if (mine) {
			x.state = E_FAIL;
			snprintf(x.title, sizeof x.title, "%s n'a pas pu être installé", name);
			snprintf(x.body, sizeof x.body, "%s", why);
			setup_show();
		}
		return;
	}
	if (i >= 0) cat[i].upd = false;
	if (t->op == OP_UPDATE_ALL) for (int k = 0; k < ncat; k++) cat[k].upd = false;
	snprintf(title, sizeof title, t->op == OP_REMOVE ? "%s est désinstallé" : t->op == OP_INSTALL ? "%s est installé" : "%s : mise à jour faite", name);
	const char *where = component(t->id) ? "Les programmes .NET peuvent se lancer." : "Disponible dans le menu Démarrer.";
	if (!mine) { toast(I_APP, title, t->op == OP_REMOVE ? "Vos documents et réglages sont conservés." : where); return; }
	x.state = E_DONE;
	if (!x.w || i < 0) { toast(I_APP, title, where); return; }
	if (component(x.id)) { // le composant est la : c'est le programme ouvert qu'on lance
		x.id[0] = 0;
		if (x.launch) { run_file(); return; }
		x.state = E_RUN;
		snprintf(x.title, sizeof x.title, "%s", title);
		snprintf(x.body, sizeof x.body, "Le programme %.90s peut être lancé.", x.name);
		setup_show();
		return;
	}
	if (x.launch) { setup_hide(); start_native(i); return; }
	snprintf(x.title, sizeof x.title, "%s", title);
	snprintf(x.body, sizeof x.body, x.file ? "Votre fichier peut être ouvert." : "Vous le trouverez dans le menu Démarrer.");
	setup_show();
}
static void msi_done(char *out, int status, int turn) {
	msi_busy = false;
	wm_damage_all();
	const char *why = strstr(out, "! ");
	if (turn != x.turn || !x.w) { toast(I_APP, status ? "Installation impossible" : "Installation terminée", x.name); return; }
	if (!status) {
		x.state = E_NONE;
		snprintf(x.title, sizeof x.title, "%s est installé", x.name);
		snprintf(x.body, sizeof x.body, "Ses programmes sont dans le menu Démarrer.");
	} else {
		x.state = E_FAIL; x.id[0] = 0;
		snprintf(x.title, sizeof x.title, "L'installation a échoué");
		snprintf(x.body, sizeof x.body, "%.*s", why ? (int)strcspn(why + 2, "\n") : 40, why ? why + 2 : "Le paquet n'a pas pu être lu.");
	}
	setup_show();
}
static void ran(char *out, int status, int turn) { // un programme a fenetre s'est termine : on ne parle que d'un echec
	if (!status || turn != x.turn) return;
	const char *why = strstr(out, "passerelle : ");
	setup_hide();
	x.state = E_STOPPED; x.id[0] = 0; x.version[0] = x.size[0] = x.who[0] = 0;
	snprintf(x.title, sizeof x.title, "%.80s s'est arrêté", x.name);
	snprintf(x.body, sizeof x.body, "Le programme n'a pas pu fonctionner ici (code %d).\n%.300s", status, why ? why + 13 : "");
	setup_show();
}
static void run_file(void) {
	const char *const c[] = {"/usr/bin/passerelle", x.path, NULL}; // sans interpreteur de commandes
	if (x.console) terminal_lance(c); // on y lit et on y tape ; l'onglet reste apres la fin
	else job_run(c, ran, x.turn);
	setup_hide();
}
static void begin_install(void) {
	int i = find(x.id);
	if (i < 0) return;
	if (!sys.online) {
		snprintf(x.body, sizeof x.body, "Vous êtes hors connexion : choisissez un réseau Wi-Fi, puis réessayez.");
		setup_show();
		return;
	}
	if (queued(x.id) < 0 && !enqueue(OP_INSTALL, x.id, true)) return;
	x.state = E_BUSY;
	snprintf(x.title, sizeof x.title, "Installation de %s", cat[i].name);
	snprintf(x.body, sizeof x.body, "Vous pouvez masquer cette fenêtre : l'installation continue, et la boutique montre son avancement.");
	setup_show();
}
static void ask_install(int i, bool doc) {
	const char *file = strrchr(x.path, '/');
	file = file ? file + 1 : x.path;
	x.state = E_INSTALL;
	native_facts(i);
	snprintf(x.title, sizeof x.title, "Installer %s ?", cat[i].name);
	if (doc) snprintf(x.body, sizeof x.body, "%.120s s'ouvre avec %s, gratuit.", file, cat[i].name);
	setup_show();
}
static void setup_answer(int what) {
	int i = find(x.id);
	if (what == S_CANCEL) {
		if (x.state == E_BUSY) { cancel_task(queued(x.id)); if (queued(x.id) < 0) setup_hide(), x.state = E_NONE; return; }
		setup_hide();
		return;
	}
	if (what == S_ALT) {
		if (x.state == E_RUN && i >= 0) {
			if (present(i)) { setup_hide(); start_native(i); }
			else {
				x.runnable = true;
				snprintf(x.body, sizeof x.body, "BeretOS installe l'application native %s. Le fichier .exe n'est pas exécuté.", cat[i].name);
				ask_install(i, false);
			}
		} else run_file();
		return;
	}
	// bouton principal
	if (x.state == E_BUSY) setup_hide(); // "Masquer"
	else if (x.state == E_RUN) run_file();
	else if (x.state == E_INSTALL || x.state == E_FAIL) begin_install();
	else if ((x.state == E_OPEN || x.state == E_DONE) && i >= 0) { setup_hide(); start_native(i); }
	else if (x.state == E_MSI) {
		const char *const c[] = {"atelier", "chroot", "--userspec=1000:1000", "--groups=1000", "--skip-chdir", "/", "/usr/local/bin/msi", "installer", x.path, NULL};
		if (msi_busy) return;
		msi_busy = true; x.state = E_MSI_BUSY;
		snprintf(x.title, sizeof x.title, "Installation de %.90s", x.name);
		x.body[0] = 0;
		job_run(c, msi_done, x.turn);
		setup_show();
	}
}
static void analysed(char *out, int status, int turn) {
	(void)status;
	if (turn != x.turn) return; // un autre fichier a ete ouvert depuis
	char verdict[24] = "", nom[96] = "", editeur[96] = "", size[24] = "", type[16] = "", version[32] = "";
	line_of(out, "verdict", verdict, sizeof verdict);
	line_of(out, "nom", nom, sizeof nom);
	line_of(out, "editeur", editeur, sizeof editeur);
	line_of(out, "version", version, sizeof version);
	line_of(out, "type", type, sizeof type);
	line_of(out, "taille", size, sizeof size);
	char *list_ = strstr(out, "\ncatalogue\n");
	if (list_) parse(list_ + 11);
	icons_load();
	scan();
	const char *file = strrchr(x.path, '/');
	file = file ? file + 1 : x.path;
	// Certains mettent une phrase entiere en guise de nom : on prend alors celui du fichier.
	if (nom[0] && strlen(nom) <= 40) snprintf(x.name, sizeof x.name, "%s", nom);
	else snprintf(x.name, sizeof x.name, "%.*s", (int)(strrchr(file, '.') ? strrchr(file, '.') - file : (long)strlen(file)), file);
	x.console = !strcmp(type, "console");
	char img[64];
	snprintf(img, sizeof img, "/tmp/magasin-%d-%d.bico", (int)getpid(), turn);
	x.img[0] = 0;
	if (!access(img, R_OK)) snprintf(x.img, sizeof x.img, "%s", img);
	fmt_bytes(x.size, sizeof x.size, strtod(size, NULL));
	snprintf(x.who, sizeof x.who, "%.80s%s", editeur[0] ? editeur : "inconnu", editeur[0] ? " (non vérifié)" : "");
	snprintf(x.version, sizeof x.version, "%s", version);
	// Ce que le fichier declare passe avant son nom ; s'ils se contredisent, pas de version native.
	bool exact = false, by_file = false;
	int i = match(file, &by_file);
	if (nom[0] || editeur[0]) {
		int d = match(nom, &exact);
		if (d < 0 && i >= 0 && !nom[0]) exact = by_file;
		else { i = i >= 0 && d >= 0 && i != d ? -1 : d; }
	} else exact = by_file;
	if (i >= 0) snprintf(x.id, sizeof x.id, "%s", cat[i].id);
	x.launch = true;
	bool executable = !strcmp(verdict, "executable");
	x.runnable = executable;
	if (!strcmp(verdict, "msi")) {
		char nb[16], pr[16];
		line_of(out, "fichiers", nb, sizeof nb); line_of(out, "perso", pr, sizeof pr);
		x.state = E_MSI; x.id[0] = 0;
		snprintf(x.title, sizeof x.title, "Installer %s ?", x.name);
		snprintf(x.body, sizeof x.body, "%s fichiers seront installés sur le disque C:.%s", nb, atoi(pr) ? " Certaines étapes propres à cet installateur ne seront pas jouées." : "");
	} else if (i >= 0 && exact && (!executable || installer_like(file, nom, i))) { // son installateur : la version native
		bool in = present(i);
		x.state = in ? E_OPEN : E_INSTALL;
		native_facts(i);
		snprintf(x.title, sizeof x.title, in ? "%s est déjà installé" : "Installer %s ?", cat[i].name);
		snprintf(x.body, sizeof x.body, "%.80s est le programme d'installation pour Windows. BeretOS %s l'application native %s, %s. Le fichier .exe n'est pas exécuté.",
			file, in ? "a déjà" : "installe à la place", cat[i].name, cat[i].deb ? "fournie par son éditeur" : "prise dans les dépôts signés d'Alpine Linux");
	} else if (executable && strstr(out, "\ndotnet=")) { // programme .NET : le moteur libre, a installer s'il manque
		char kind[40], need[24], ready[8], windows[8];
		line_of(out, "dotnet", kind, sizeof kind);
		line_of(out, "composant", need, sizeof need);
		line_of(out, "composant_pret", ready, sizeof ready);
		line_of(out, "natif", windows, sizeof windows);
		const char *limit = !strcmp(windows, "oui") ? " Il appelle aussi des fonctions propres à Windows : certaines parties peuvent échouer." : "";
		int k = find(need);
		if (!strcmp(ready, "oui") || k < 0) {
			x.state = E_RUN;
			if (i >= 0 && !exact) x.id[0] = 0;
			snprintf(x.title, sizeof x.title, "Exécuter %s ?", x.name);
			snprintf(x.body, sizeof x.body, "%.120s est un programme .NET (%s). Il devrait fonctionner ici, sans garantie.%s", file, kind, limit);
		} else {
			x.state = E_INSTALL; x.runnable = false;
			snprintf(x.id, sizeof x.id, "%s", cat[k].id);
			native_facts(k);
			snprintf(x.title, sizeof x.title, "Installer %s ?", cat[k].name);
			snprintf(x.body, sizeof x.body, "%.80s est un programme .NET (%s). Pour le lancer, installez « %s » (gratuit).%s", file, kind, cat[k].name, limit);
		}
	} else if (executable) {
		x.state = E_RUN;
		if (i >= 0 && !exact) x.id[0] = 0, i = -1; // il marche : inutile d'en proposer un autre
		snprintf(x.title, sizeof x.title, "Exécuter %s ?", x.name);
		snprintf(x.body, sizeof x.body, "%.120s est un programme Windows qui vient de ce PC. Il devrait fonctionner ici, sans garantie. N'exécutez que les fichiers dont vous connaissez la provenance.", file);
	} else if (i >= 0) { // il ne marche pas : un logiciel du meme usage
		bool in = present(i);
		x.state = in ? E_OPEN : E_INSTALL;
		native_facts(i);
		snprintf(x.title, sizeof x.title, in ? "Utiliser %s à la place" : "Installer %s à la place ?", cat[i].name);
		snprintf(x.body, sizeof x.body, "%.80s ne fonctionne pas sur BeretOS. %s est un autre logiciel, fait pour le même usage%s.", x.name, cat[i].name, in ? " ; il est déjà installé" : "");
	} else {
		x.state = E_NONE; x.id[0] = 0;
		snprintf(x.title, sizeof x.title, "%.90s ne fonctionne pas ici", x.name);
		snprintf(x.body, sizeof x.body, "Ce programme Windows ne fonctionne pas encore sur BeretOS. Rien n'a été installé. La boutique propose peut-être un logiciel équivalent.");
		char why_[300];
		line_of(out, "raison", why_, sizeof why_);
		if (strstr(out, "\ndotnet=") && why_[0]) snprintf(x.body, sizeof x.body, "%.240s", why_);
	}
	setup_show();
}
static void doc_ready(char *out, int status, int turn) { // le catalogue donne le nom de l'application
	(void)status;
	if (turn != x.turn) return;
	parse(out);
	icons_load();
	int i = find(x.id);
	if (i < 0) return;
	x.launch = true;
	ask_install(i, true);
}
static bool setup_reset(const char *path, bool file) {
	if (x.state == E_MSI_BUSY && x.w) { toast(I_APP, "Installation en cours", "Attendez qu'elle se termine."); return false; }
	setup_hide();
	x.turn = (x.turn + 1) & 0xffff; x.state = E_NONE; x.file = file; x.runnable = false; x.console = false;
	x.id[0] = x.img[0] = x.who[0] = x.size[0] = x.version[0] = x.name[0] = 0;
	snprintf(x.path, sizeof x.path, "%s", path);
	return true;
}
void magasin_document(const char *id, const char *path) {
	if (!setup_reset(path, true)) return;
	snprintf(x.id, sizeof x.id, "%s", id);
	if (magasin_installe(id)) { open_doc(); return; }
	static const char *const c[] = {"atelier", "magasin", "liste", NULL};
	job_run(c, doc_ready, x.turn);
}
void magasin_windows(const char *path) {
	if (!setup_reset(path, false)) return;
	// Analyse sans rien executer du fichier, icone extraite, puis le catalogue. Chemins passes en arguments.
	static const char script[] =
		"case $1 in *.[mM][sS][iI]) atelier chroot --userspec=1000:1000 --groups=1000 --skip-chdir / /usr/local/bin/msi analyser \"$1\" 2>/dev/null; echo \"taille=$(stat -c %s \"$1\")\"; echo catalogue; exec atelier magasin liste 2>/dev/null;; esac; "
		"png=/tmp/magasin-$2.png; rm -f \"$png\"; passerelle --inspect \"$1\" \"$png\" 2>/dev/null; echo \"taille=$(stat -c %s \"$1\")\"; "
		"[ -s \"$png\" ] && atelier python3 -I /usr/local/share/magasin/icone.py \"$png\" \"/tmp/magasin-$2.bico\" >/dev/null 2>&1; rm -f \"$png\"; "
		"echo catalogue; atelier magasin liste 2>/dev/null";
	char tag[32];
	snprintf(tag, sizeof tag, "%d-%d", (int)getpid(), x.turn);
	const char *const c[] = {"sh", "-c", script, "sh", x.path, tag, NULL};
	job_run(c, analysed, x.turn);
}
const App app_magasin = {.img = "magasin", .name = "Magasin", .words = "magasin boutique installer applications logiciels jeux store", .icon = I_APP, .tile = 0xff128a7e,
	.w = 1160, .h = 760, .min_w = 680, .min_h = 440, .open = opened, .draw = draw, .action = action, .key = key, .close = closed};
