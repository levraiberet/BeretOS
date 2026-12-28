// Conteneurs : etat, consommation lue dans les cgroups, demarrer, arreter, journal, console, supprimer ; images.
#include "app_commun.h"
#include <ctype.h>
#include <xkbcommon/xkbcommon-keysyms.h>

enum { Z_ROW = 1, Z_STARTSTOP, Z_RESTART, Z_LOGS, Z_REMOVE, Z_BACK, Z_TAB, Z_ADD, Z_FIELD, Z_RESTART_OPT, Z_LAUNCH, Z_IMG, Z_IMG_RUN, Z_IMG_DEL, Z_SHELL, Z_PULL, Z_PULL_FIELD, Z_COPY_LOG, Z_MENU, Z_ASK };
enum { M_TOGGLE = 1, M_RESTART, M_LOGS, M_SHELL, M_REMOVE, M_RUN, M_RMI };
#define MAXC 64
#define ROW 54
typedef struct { char id[16], name[64], state[16], image[128], ports[96], cg[256]; int pid; float cpu; uint64_t usec, mem; } Box;
static Box box[MAXC];
static int nbox = -1, busy; // -1 : premiere lecture en cours
static char sel[16], err[200], doing[80];
static bool logs, loading, absent;
static int log_serial;
static char pull[200];
static Menu menu;
static Ask ask;
static char victim[160]; // ce que la question en cours va supprimer
static char *log_text;
static double t_last;
static int page, focus; // page : 0 conteneurs, 1 images, 2 creation ; focus : champ actif
static struct { char id[16], name[160], size[24]; } img[MAXC];
static int nimg = -1, isel;
#define NF 5
static char form[NF][200]; // image, nom, ports, volumes, variables
static int always = 1;
static void list_images(void);

static Box *find(const char *id) { for (int i = 0; i < nbox; i++) if (!strcmp(box[i].id, id)) return &box[i]; return NULL; }
static bool running(const Box *b) { return !strcmp(b->state, "running"); }

static void usage(void) {
	double t = now(), dt = t - t_last;
	t_last = t;
	for (int i = 0; i < nbox; i++) {
		Box *b = &box[i];
		char p[320], s[1024], *q;
		if (!running(b) || b->pid <= 0) { b->cpu = 0; b->mem = 0; b->usec = 0; continue; }
		if (!b->cg[0]) {
			snprintf(p, sizeof p, "/proc/%d/cgroup", b->pid);
			read_file(p, s, sizeof s);
			if ((q = strstr(s, "0::"))) snprintf(b->cg, sizeof b->cg, "%.*s", (int)strcspn(q + 3, "\n"), q + 3);
		}
		snprintf(p, sizeof p, "/sys/fs/cgroup%s/cpu.stat", b->cg);
		read_file(p, s, sizeof s);
		uint64_t u = (q = strstr(s, "usage_usec ")) ? strtoull(q + 11, NULL, 10) : 0;
		b->cpu = b->usec && u >= b->usec && dt > 0 ? (u - b->usec) / dt / 1e4 : 0;
		b->usec = u;
		snprintf(p, sizeof p, "/sys/fs/cgroup%s/memory.current", b->cg);
		read_file(p, s, sizeof s);
		b->mem = strtoull(s, NULL, 10);
	}
}
static void listed(char *out, int status, int arg) {
	(void)arg;
	loading = false;
	absent = status == 127;
	if (status) { snprintf(err, sizeof err, "Podman ne répond pas : %.120s", out); if (nbox < 0) nbox = 0; wm_damage_app(&app_conteneurs); return; }
	static Box old[MAXC];
	int nold = imax(0, nbox);
	memcpy(old, box, sizeof box);
	nbox = 0;
	for (char *l = out, *e; *l && nbox < MAXC; l = e + (*e != 0)) {
		e = l + strcspn(l, "\n");
		char *f[6] = {0}, *p = l;
		int n = 0;
		while (n < 6 && p <= e) { f[n++] = p; p += strcspn(p, "\t\n"); if (p >= e) break; *p++ = 0; }
		char keep = *e;
		*e = 0;
		if (n >= 5) {
			Box *b = &box[nbox++];
			memset(b, 0, sizeof *b);
			snprintf(b->id, sizeof b->id, "%.12s", f[0]);
			snprintf(b->name, sizeof b->name, "%s", f[1]);
			snprintf(b->state, sizeof b->state, "%s", f[2]);
			snprintf(b->image, sizeof b->image, "%s", f[3]);
			b->pid = atoi(f[4]);
			if (f[5]) { // "0.0.0.0:80->80/tcp" devient "80->80/tcp"
				char *o = b->ports, *end = b->ports + sizeof b->ports - 1;
				for (char *q = f[5]; *q && o < end;) if (!strncmp(q, "0.0.0.0:", 8)) q += 8; else *o++ = *q++;
			}
			for (int i = 0; i < nold; i++)
				if (!strcmp(old[i].id, b->id) && old[i].pid == b->pid) { b->usec = old[i].usec; b->cpu = old[i].cpu; b->mem = old[i].mem; strcpy(b->cg, old[i].cg); }
		}
		*e = keep;
	}
	if (!find(sel)) snprintf(sel, sizeof sel, "%s", nbox ? box[0].id : "");
	wm_damage_app(&app_conteneurs);
}
static void refresh(void) {
	if (loading) return;
	loading = true;
	static const char *const a[] = {"podman", "ps", "-a", "--format", "{{.ID}}\t{{.Names}}\t{{.State}}\t{{.Image}}\t{{.Pid}}\t{{.Ports}}", NULL};
	job_run(a, listed, 0);
}
static void finished(char *out, int status, int arg) {
	(void)arg;
	busy--;
	doing[0] = 0;
	if (status) { // derniere ligne utile du message de podman
		out[strcspn(out, "\n")] = 0;
		char *m = !strncmp(out, "Error: ", 7) ? out + 7 : out;
		snprintf(err, sizeof err, "%.190s", *m ? m : "La commande a échoué.");
	}
	refresh();
	if (page == 1) list_images();
	wm_damage_app(&app_conteneurs);
}
static void got_logs(char *out, int status, int arg) {
	(void)status;
	if (arg != log_serial) return; // celui d'un conteneur quitte entre-temps
	free(log_text);
	log_text = strdup(out);
	wm_damage_app(&app_conteneurs);
}
static void got_images(char *out, int status, int arg) {
	(void)arg;
	nimg = 0;
	for (char *l = strtok(out, "\n"); l && !status && nimg < MAXC; l = strtok(NULL, "\n"))
		if (sscanf(l, "%15[^\t]\t%159[^\t]\t%23[^\n]", img[nimg].id, img[nimg].name, img[nimg].size) == 3) { char *b = strchr(img[nimg].size, 'B'); if (b) *b = 'o'; nimg++; } // Mo, Go
	isel = iclamp(isel, 0, imax(0, nimg - 1));
	wm_damage_app(&app_conteneurs);
}
static void list_images(void) {
	static const char *const a[] = {"podman", "images", "--format", "{{.ID}}\t{{.Repository}}:{{.Tag}}\t{{.Size}}", NULL};
	job_run(a, got_images, 0);
}
static void launched(char *out, int status, int arg) {
	if (status) { // la cause est sur la derniere ligne, apres le journal du telechargement
		size_t n = strlen(out);
		while (n && out[n - 1] == '\n') out[--n] = 0;
		char *l = strrchr(out, '\n');
		if (l) memmove(out, l + 1, strlen(l));
	} else { page = 0; memset(form, 0, sizeof form); }
	finished(out, status, arg);
}
static void pulled(char *out, int status, int arg) {
	if (status) { size_t n = strlen(out); while (n && out[n - 1] == '\n') out[--n] = 0; char *l = strrchr(out, '\n'); if (l) memmove(out, l + 1, strlen(l)); }
	else pull[0] = 0;
	finished(out, status, arg);
}
static void download(void) {
	static char name[200];
	snprintf(name, sizeof name, "%s", pull + strspn(pull, " "));
	name[strcspn(name, " ")] = 0;
	if (!*name || *name == '-') { snprintf(err, sizeof err, "Indiquez le nom d'une image."); focus = 0; return; }
	const char *const a[] = {"podman", "pull", name, NULL};
	busy++; err[0] = 0;
	snprintf(doing, sizeof doing, "Téléchargement de %.60s…", name);
	job_run(a, pulled, 0);
}
// Chaque valeur est un argument separe : aucun shell, donc rien a echapper.
static void launch(void) {
	static char f[NF][200];
	const char *a[64] = {"podman", "run", "-d", "--restart", always ? "always" : "no"};
	int n = 5;
	memcpy(f, form, sizeof f);
	err[0] = 0;
	for (int i = 0; i < NF; i++) {
		char *s = f[i] + strspn(f[i], " ");
		if (*s == '-') { snprintf(err, sizeof err, "Une valeur ne peut pas commencer par un tiret."); return; }
		if (i == 1 && *s) { s[strcspn(s, " ")] = 0; a[n++] = "--name"; a[n++] = s; }
		if (i >= 2) for (char *t = strtok(s, " "); t && n < 60; t = strtok(NULL, " ")) { a[n++] = i == 2 ? "-p" : i == 3 ? "-v" : "-e"; a[n++] = t; }
	}
	char *image = f[0] + strspn(f[0], " ");
	image[strcspn(image, " ")] = 0;
	if (busy) return;
	if (!*image) { snprintf(err, sizeof err, "Indiquez l'image à lancer."); focus = 0; return; }
	a[n++] = image;
	busy++;
	snprintf(doing, sizeof doing, "Téléchargement et lancement en cours…");
	job_run(a, launched, 0);
}
static void run(const char *verb, const char *what) {
	const char *const a[] = {"podman", verb, sel, NULL};
	busy++;
	err[0] = 0;
	snprintf(doing, sizeof doing, "%s", what);
	job_run(a, finished, 0);
}
static void read_logs(void) { const char *const a[] = {"podman", "logs", "--tail", "400", sel, NULL}; job_run(a, got_logs, log_serial); }
static void open_logs(Win *w) { if (!find(sel)) return; logs = true; log_serial++; free(log_text); log_text = NULL; w->scroll = w->scroll_max = 0; read_logs(); }
static void shell_in(void) { // console dans le conteneur, dans un onglet du Terminal
	Box *b = find(sel);
	if (!b || !running(b)) return;
	for (const char *c = b->id; *c; c++) if (!isxdigit((unsigned char)*c)) return;
	char cmd[60];
	snprintf(cmd, sizeof cmd, "podman exec -it %s sh", b->id);
	terminal_run(cmd);
}
static void ask_remove(void) {
	Box *b = find(sel);
	if (!b || busy) return;
	if (running(b)) { snprintf(err, sizeof err, "Arrêtez le conteneur avant de le supprimer."); return; }
	char t[300];
	snprintf(t, sizeof t, "« %s » et ce qu'il contient hors volumes seront perdus.", b->name);
	snprintf(victim, sizeof victim, "%s", b->id);
	ask_open(&ask, 1, "Supprimer le conteneur ?", t, "Supprimer", true);
}
static void ask_rmi(void) {
	if (busy || isel >= nimg) return;
	char t[300];
	snprintf(t, sizeof t, "%.150s (%s)", img[isel].name, img[isel].size);
	snprintf(victim, sizeof victim, "%s", img[isel].id);
	ask_open(&ask, 2, "Supprimer l'image ?", t, "Supprimer", true);
}
static void confirmed(int kind) {
	const char *const a[] = {"podman", kind == 1 ? "rm" : "rmi", victim, NULL};
	busy++; err[0] = 0;
	snprintf(doing, sizeof doing, "Suppression en cours…");
	job_run(a, finished, 0);
}

static const char *state_name(const Box *b) {
	static const struct { const char *a, *b; } t[] = {{"running", "En marche"}, {"exited", "Arrêté"}, {"created", "Prêt"}, {"paused", "En pause"}, {"stopping", "Arrêt en cours"}, {"stopped", "Arrêté"}, {"configured", "Prêt"}};
	for (size_t i = 0; i < sizeof t / sizeof *t; i++) if (!strcmp(b->state, t[i].a)) return t[i].b;
	return b->state;
}
// Texte brut a chasse fixe, partage avec Journal.
void draw_log(Win *w, Rect v, const char *s, bool follow) {
	int n = 0, lh = 19;
	for (const char *p = s; *p; p++) n += *p == '\n' || !p[1];
	bool bottom = follow && w->scroll >= w->scroll_max;
	w->scroll_max = imax(0, n * lh + 16 - v.h);
	if (bottom) w->scroll = w->scroll_max;
	fill_round(v, 8, C_ALL, T.panel);
	Rect old = gfx_clip(v);
	int y = v.y + 8 - w->scroll;
	for (const char *p = s; *p; y += lh) {
		size_t len = strcspn(p, "\n");
		if (y + lh > v.y && y < v.y + v.h) {
			char l[400];
			int k = 0;
			for (size_t i = 0; i < len && k < 390; i++) {
				if (p[i] == 27) { while (i < len && !(p[i] >= '@' && p[i] <= '~' && p[i] != '[')) i++; continue; } // couleurs ANSI
				if (p[i] == '\t') { l[k++] = ' '; l[k++] = ' '; } else if ((unsigned char)p[i] >= 32) l[k++] = p[i];
			}
			l[k] = 0;
			Color c = strcasestr(l, "error") || strcasestr(l, "erreur") || strcasestr(l, "fail") || strcasestr(l, "panic") ? T.danger : strcasestr(l, "warn") ? T.warn : T.text;
			text(rect(v.x + 12, y, v.w - 28, lh), LEFT, F_MONO, 13, c, l);
		}
		p += len + (p[len] == '\n');
	}
	ui_scroll(w, v, n * lh + 16);
	gfx_unclip(old);
}

static void draw_form(Rect m) {
	static const char *const l[] = {"Image", "Nom", "Ports", "Volumes", "Variables"}, *const hint[] = {"nginx, postgres:17, ghcr.io/moi/app", "Choisi par Podman si vide", "8080:80 443:443", "/data/site:/usr/share/nginx/html", "CLE=valeur AUTRE=valeur"};
	static const char *const yn[] = {"Non", "Oui"};
	int y = m.y, x = m.x + 170, step = iclamp((m.h - 110) / NF, 36, 46);
	for (int i = 0; i < NF; i++, y += step) {
		text(rect(m.x, y, 160, 34), LEFT, F_REG, 14, T.dim, l[i]);
		ui_field(rect(x, y, imin(460, m.x + m.w - x), 34), hint[i], form[i], focus == i, Z_FIELD, i);
	}
	text(rect(m.x, y, 160, 36), LEFT, F_REG, 14, T.dim, "Relancer au démarrage");
	ui_segment(x, y, yn, 2, always, Z_RESTART_OPT);
	y += 48;
	int b = ui_button(x, y, "Lancer le conteneur", B_PRIMARY, !busy, Z_LAUNCH, 0);
	ui_button(x + b + 8, y, "Annuler", B_GHOST, true, Z_TAB, 0);
	text(rect(x, y + 36, m.x + m.w - x, 22), LEFT, F_REG, 13, err[0] && !busy ? T.danger : T.dim, busy ? doing : err);
}
static void draw_images(Win *w, Rect m) {
	int pw = imin(420, m.w - ui_button_w("Télécharger") - 8);
	ui_field(rect(m.x, m.y, pw, BTN_H), "Image à télécharger : alpine, postgres:17…", pull, focus == 0, Z_PULL_FIELD, 0);
	ui_button(m.x + pw + 8, m.y, "Télécharger", B_NORMAL, !busy && pull[0], Z_PULL, 0);
	m.y += BTN_H + 10; m.h -= BTN_H + 10;
	text(rect(m.x, m.y + m.h - 22, m.w, 22), LEFT, F_REG, 13, err[0] && !busy ? T.danger : T.dim, busy ? doing : err);
	m.h -= 26;
	if (nimg <= 0) { text(m, CENTER, F_REG, 14, T.dim, nimg ? "Lecture des images…" : "Aucune image pour le moment."); return; }
	Rect v = rect(m.x, m.y, m.w, m.h - BTN_H - 12);
	ui_scroll(w, v, nimg * 44);
	Rect old = gfx_clip(v);
	for (int i = 0; i < nimg; i++) {
		Rect l = rect(m.x, v.y + i * 44 - w->scroll, m.w - (w->scroll_max ? 12 : 0), 40);
		if (l.y + 44 <= v.y || l.y >= v.y + v.h) continue;
		bool h = ui_zone(intersect(l, v), Z_IMG, i);
		if (i == isel) fill_round(l, 5, C_ALL, T.soft); else if (h) fill_round(l, 5, C_ALL, T.hover);
		icon(I_BOX, l.x + 20, l.y + 20, 18, i == isel ? T.accent : T.dim);
		text(rect(l.x + 40, l.y, l.w - 150, 40), LEFT, F_BOLD, 14, T.text, img[i].name);
		text(rect(l.x + l.w - 110, l.y, 98, 40), RIGHT, F_REG, 14, T.dim, img[i].size);
	}
	gfx_unclip(old);
	int y = m.y + m.h - BTN_H, x = m.x;
	x += ui_button(x, y, "Créer un conteneur", B_NORMAL, !busy, Z_IMG_RUN, 0) + 8;
	ui_button(x, y, "Supprimer", B_GHOST, !busy, Z_IMG_DEL, 0);
}
static void draw(Win *w, Rect r) {
	Rect m = rect(r.x + 16, r.y + 12, r.w - 32, r.h - 28);
	Box *s = find(sel);
	if (!logs) {
		static const char *const tabs[] = {"Conteneurs", "Images"};
		ui_segment(m.x, m.y, tabs, 2, page == 2 ? -1 : page, Z_TAB);
		if (page != 2) { int b = ui_button_w("Nouveau conteneur"); ui_button(m.x + m.w - b, m.y + 2, "Nouveau conteneur", B_PRIMARY, true, Z_ADD, 0); }
		m.y += 50; m.h -= 50;
		if (page == 2) { w->scroll_max = 0; draw_form(m); goto over; }
		if (page == 1) { draw_images(w, m); goto over; }
	}
	if (logs) {
		int bw = ui_button(m.x, m.y, "Retour", B_GHOST, true, Z_BACK, 0);
		int cw = ui_button_w("Copier");
		ui_button(m.x + m.w - cw, m.y, "Copier", B_GHOST, log_text && *log_text, Z_COPY_LOG, 0);
		text(rect(m.x + bw + 16, m.y, m.w - bw - cw - 24, BTN_H), LEFT, F_BOLD, 16, T.text, s ? s->name : "");
		Rect v = rect(m.x, m.y + BTN_H + 12, m.w, m.h - BTN_H - 12);
		if (!log_text) text(v, CENTER, F_REG, 14, T.dim, "Lecture du journal…");
		else if (!log_text[0]) text(v, CENTER, F_REG, 14, T.dim, "Ce conteneur n'a encore rien écrit.");
		else draw_log(w, v, log_text, true);
		goto over;
	}
	if (nbox < 0) { text(m, CENTER, F_REG, 14, T.dim, "Lecture des conteneurs…"); goto over; }
	if (absent) {
		icon(I_BOX, m.x + m.w / 2, m.y + m.h / 2 - 40, 44, T.dim);
		text(rect(m.x, m.y + m.h / 2, m.w, 24), CENTER, F_BOLD, 16, T.text, "Podman est introuvable");
		text(rect(m.x, m.y + m.h / 2 + 28, m.w, 22), CENTER, F_REG, 14, T.dim, "Cette version du système ne le contient pas.");
		goto over;
	}
	if (!nbox) {
		int y = m.y + m.h / 2 - 80;
		icon(I_BOX, m.x + m.w / 2, y, 44, T.dim);
		text(rect(m.x, y + 36, m.w, 28), CENTER, F_BOLD, 18, T.text, "Lancez votre premier conteneur");
		text(rect(m.x, y + 66, m.w, 22), CENTER, F_REG, 14, T.dim, "Avec le bouton Nouveau conteneur, ou une commande Docker dans le Terminal.");
		Rect c = rect(m.x + m.w / 2 - 210, y + 102, 420, 38);
		fill_round(c, 8, C_ALL, T.panel);
		text(c, CENTER, F_MONO, 14, T.text, "docker run -d --name web -p 80:80 nginx");
		if (err[0]) text(rect(m.x, m.y + m.h - 24, m.w, 24), CENTER, F_REG, 13, T.danger, err);
		goto over;
	}
	int c2 = m.x + m.w - 90, c1 = c2 - 90, c0 = c1 - 100, cp = m.w >= 760 ? c0 - 160 : c0;
	text(rect(m.x + 34, m.y, 200, 26), LEFT, F_BOLD, 13, T.dim, "Nom");
	text(rect(c0, m.y, 90, 26), LEFT, F_BOLD, 13, T.dim, "État");
	if (cp < c0) text(rect(cp, m.y, 150, 26), LEFT, F_BOLD, 13, T.dim, "Ports");
	text(rect(c1, m.y, 88, 26), RIGHT, F_BOLD, 13, T.dim, "Processeur");
	text(rect(c2, m.y, 88, 26), RIGHT, F_BOLD, 13, T.dim, "Mémoire");
	fill(rect(m.x, m.y + 28, m.w, 1), T.line);
	Rect v = rect(m.x, m.y + 32, m.w, m.h - 32 - BTN_H - 36);
	ui_scroll(w, v, nbox * ROW);
	Rect old = gfx_clip(v);
	for (int i = 0; i < nbox; i++) {
		Box *b = &box[i];
		Rect l = rect(m.x, v.y + i * ROW - w->scroll, m.w - (w->scroll_max ? 12 : 0), ROW - 4);
		if (l.y + ROW <= v.y || l.y >= v.y + v.h) continue;
		bool h = ui_zone(intersect(l, v), Z_ROW, i), on = running(b);
		if (b == s) fill_round(l, 5, C_ALL, T.soft); else if (h) fill_round(l, 5, C_ALL, T.hover);
		ring(l.x + 18, l.y + l.h / 2, on ? 5 : 4, on ? 0 : 1.6f, on ? T.accent : T.dim);
		text(rect(l.x + 34, l.y + 6, cp - l.x - 44, 21), LEFT, F_BOLD, 15, T.text, b->name);
		text(rect(l.x + 34, l.y + 27, cp - l.x - 44, 19), LEFT, F_REG, 13, T.dim, b->image);
		text(rect(c0, l.y, 96, l.h), LEFT, F_REG, 14, on ? T.text : T.dim, state_name(b));
		if (cp < c0) text(rect(cp, l.y, 150, l.h), LEFT, F_REG, 13, T.dim, b->ports);
		if (on) {
			char t[32];
			fmt_pct(t, sizeof t, b->cpu); text(rect(c1, l.y, 88, l.h), RIGHT, F_REG, 14, T.text, t);
			fmt_bytes(t, sizeof t, b->mem); text(rect(c2, l.y, 88, l.h), RIGHT, F_REG, 14, T.text, t);
		}
	}
	gfx_unclip(old);
	int y = m.y + m.h - BTN_H, x = m.x;
	bool ok = s && !busy, on = s && running(s);
	x += ui_button(x, y, on ? "Arrêter" : "Démarrer", B_NORMAL, ok, Z_STARTSTOP, 0) + 8;
	if (on) x += ui_button(x, y, "Redémarrer", B_NORMAL, ok, Z_RESTART, 0) + 8;
	x += ui_button(x, y, "Journal", B_NORMAL, s, Z_LOGS, 0) + 8;
	if (on) x += ui_button(x, y, "Console", B_NORMAL, s, Z_SHELL, 0) + 8;
	ui_button(x, y, "Supprimer", B_GHOST, ok && !on, Z_REMOVE, 0);
	text(rect(m.x, y - 26, m.w, 22), LEFT, F_REG, 13, err[0] && !busy ? T.danger : T.dim, busy ? doing : err);
over:
	menu_draw(&menu, r, Z_MENU);
	ask_draw(&ask, r, Z_ASK);
}
static void command(Win *w, int c) {
	Box *s = find(sel);
	if (c == M_TOGGLE && s && !busy) { if (running(s)) run("stop", "Arrêt en cours…"); else run("start", "Démarrage en cours…"); }
	if (c == M_RESTART && s && !busy) run("restart", "Redémarrage en cours…");
	if (c == M_LOGS) open_logs(w);
	if (c == M_SHELL) shell_in();
	if (c == M_REMOVE) ask_remove();
	if (c == M_RUN && isel < nimg) { page = 2; focus = 1; err[0] = 0; snprintf(form[0], sizeof form[0], "%s", img[isel].name); }
	if (c == M_RMI) ask_rmi();
}
static void action(Win *w, int id, int arg) {
	if (id == Z_ASK) { int kind = ask.kind; if (ask_pick(&ask, arg) == A_OK) confirmed(kind); return; }
	if (id == Z_MENU) { command(w, menu_pick(&menu, arg)); return; }
	switch (id) {
	case Z_TAB: page = arg; focus = 0; w->scroll = 0; err[0] = 0; if (page) list_images(); else refresh(); break;
	case Z_ADD: page = 2; focus = 0; err[0] = 0; break;
	case Z_FIELD: focus = arg; break;
	case Z_PULL_FIELD: focus = 0; break;
	case Z_PULL: download(); break;
	case Z_RESTART_OPT: always = arg; break;
	case Z_LAUNCH: launch(); break;
	case Z_IMG: isel = arg; err[0] = 0; break;
	case Z_IMG_RUN: command(w, M_RUN); break;
	case Z_IMG_DEL: ask_rmi(); break;
	case Z_ROW: {
		static double last;
		if (arg >= nbox) break;
		bool twice = !strcmp(sel, box[arg].id) && now() - last < 0.45;
		snprintf(sel, sizeof sel, "%s", box[arg].id); err[0] = 0; last = now();
		if (twice) open_logs(w);
		break;
	}
	case Z_STARTSTOP: command(w, M_TOGGLE); break;
	case Z_RESTART: command(w, M_RESTART); break;
	case Z_LOGS: open_logs(w); break;
	case Z_SHELL: shell_in(); break;
	case Z_BACK: logs = false; w->scroll = 0; break;
	case Z_COPY_LOG: if (log_text) { clip_set(log_text, strlen(log_text)); toast(I_LOG, "Journal copié", "Collez-le où vous voulez."); } break;
	case Z_REMOVE: ask_remove(); break;
	}
}
static void mouse(Win *w, int x, int y, int what) { // clic droit : menu de la ligne
	if (ask.on || (what != MS_DOWN && what != MS_RIGHT)) return;
	menu.on = false;
	Rect r = wm_content(w);
	int my = r.y + 12 + 50; // haut de la liste, comme dans draw
	if (what == MS_RIGHT && !logs && x > r.x + 16 && x < r.x + r.w - 16) {
		if (page == 0 && y >= my + 32 && y < r.y + r.h - 16 - BTN_H - 36) {
			int i = (y - my - 32 + w->scroll) / ROW;
			if (i >= 0 && i < nbox) {
				bool on = running(&box[i]);
				snprintf(sel, sizeof sel, "%s", box[i].id);
				menu_open(&menu, x, y);
				menu_add(&menu, on ? "Arrêter" : "Démarrer", M_TOGGLE, !busy);
				if (on) menu_add(&menu, "Redémarrer", M_RESTART, !busy);
				menu_add(&menu, "Voir le journal", M_LOGS, true);
				menu_add(&menu, "Ouvrir une console", M_SHELL, on);
				menu_add(&menu, NULL, 0, false);
				menu_add(&menu, "Supprimer", M_REMOVE, !on && !busy);
			}
		} else if (page == 1 && y >= my + BTN_H + 10) {
			int i = (y - my - BTN_H - 10 + w->scroll) / 44;
			if (i >= 0 && i < nimg) {
				isel = i;
				menu_open(&menu, x, y);
				menu_add(&menu, "Créer un conteneur", M_RUN, true);
				menu_add(&menu, "Supprimer l'image", M_RMI, !busy);
			}
		}
	}
	wm_damage(w->r);
}
static bool key(Win *w, Key k) {
	bool enter = k.sym == XKB_KEY_Return || k.sym == XKB_KEY_KP_Enter;
	if (ask.on) { int kind = ask.kind; if (ask_key(&ask, k) == A_OK) confirmed(kind); }
	else if (menu.on) { int c = menu_key(&menu, k); if (c > 0) command(w, c); }
	else if (logs) { if (k.sym == XKB_KEY_Escape || k.sym == XKB_KEY_BackSpace) logs = false, w->scroll = 0; else return false; }
	else if (page == 2) {
		if (k.sym == XKB_KEY_Tab) focus = (focus + 1) % NF;
		else if (k.sym == XKB_KEY_ISO_Left_Tab) focus = (focus + NF - 1) % NF;
		else if (enter) launch();
		else if (k.sym == XKB_KEY_Escape) page = 0;
		else if (!field_key(form[focus], sizeof form[0], k)) return false;
		else err[0] = 0; // le refus precedent ne concerne plus ce qui est saisi
	} else if (k.sym == XKB_KEY_F5) { err[0] = 0; if (page) list_images(); else refresh(); }
	else if (page == 1) {
		if (k.sym == XKB_KEY_Down) isel = imin(isel + 1, imax(0, nimg - 1));
		else if (k.sym == XKB_KEY_Up) isel = imax(0, isel - 1);
		else if (k.sym == XKB_KEY_Delete && !pull[0]) ask_rmi();
		else if (enter && w->focus < 0) { if (pull[0]) download(); else command(w, M_RUN); }
		else if (!field_key(pull, sizeof pull, k)) return false;
	} else {
		int i = 0;
		while (i < nbox && strcmp(box[i].id, sel)) i++;
		if (k.sym == XKB_KEY_Down || k.sym == XKB_KEY_Up) {
			i = iclamp(i + (k.sym == XKB_KEY_Down ? 1 : -1), 0, imax(0, nbox - 1));
			if (i < nbox) snprintf(sel, sizeof sel, "%s", box[i].id);
			int vh = w->r.h - 37 - 28 - 50 - 32 - BTN_H - 36;
			w->scroll = iclamp(w->scroll, (i + 1) * ROW - vh, i * ROW);
		} else if (k.sym == XKB_KEY_Delete) ask_remove();
		else if (enter && w->focus < 0) open_logs(w);
		else return false;
	}
	wm_damage(w->r);
	return true;
}
static void tick(Win *w) {
	(void)w;
	static int k;
	usage();
	if (++k % 3 == 0 && !busy) { if (logs) read_logs(); else if (!page) refresh(); } // podman coute cher : toutes les 6 s
	wm_damage_app(&app_conteneurs);
}
static void opened(Win *w) { (void)w; logs = menu.on = ask.on = false; page = 0; err[0] = 0; refresh(); }
static void closed(Win *w) { (void)w; free(log_text); log_text = NULL; log_serial++; }
const App app_conteneurs = {.img = "conteneurs", .name = "Conteneurs", .words = "docker podman images", .icon = I_BOX, .tile = 0xff2b74bd, .w = 900, .h = 580, .min_w = 640, .min_h = 420,
	.open = opened, .draw = draw, .action = action, .tick = tick, .key = key, .mouse = mouse, .close = closed};
