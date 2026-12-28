// Parametres rapides, calendrier et centre de notifications, notifications qui passent, barre de volume.
#include "shell_int.h"
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <time.h>

static const char *const months[] = {"janvier", "février", "mars", "avril", "mai", "juin", "juillet", "août", "septembre", "octobre", "novembre", "décembre"};
static const char *const days[] = {"dimanche", "lundi", "mardi", "mercredi", "jeudi", "vendredi", "samedi"};

// --- luminosite et Wi-Fi : seulement si le materiel existe --------------------------------------------------------
static char light_dir[300];
static int light_max;
static bool has_wifi;
static int light_pct(void) {
	char p[340], b[32];
	snprintf(p, sizeof p, "%s/brightness", light_dir);
	read_file(p, b, sizeof b);
	return light_max ? atoi(b) * 100 / light_max : 0;
}
static void light_set(int pct) {
	char p[340], b[32];
	snprintf(p, sizeof p, "%s/brightness", light_dir);
	int fd = open(p, O_WRONLY | O_CLOEXEC);
	if (fd < 0) return;
	int n = snprintf(b, sizeof b, "%d", imax(1, light_max * iclamp(pct, 0, 100) / 100));
	if (write(fd, b, n) < 0) perror(p);
	close(fd);
}
static void probe(void) {
	light_max = 0; has_wifi = false;
	DIR *d = opendir("/sys/class/backlight");
	for (struct dirent *e; d && !light_max && (e = readdir(d));) {
		if (e->d_name[0] == '.') continue;
		char p[340], b[32];
		snprintf(light_dir, sizeof light_dir, "/sys/class/backlight/%.200s", e->d_name);
		snprintf(p, sizeof p, "%s/max_brightness", light_dir);
		read_file(p, b, sizeof b);
		light_max = atoi(b);
	}
	if (d) closedir(d);
	d = opendir("/sys/class/net");
	for (struct dirent *e; d && !has_wifi && (e = readdir(d));) {
		char p[340];
		struct stat st;
		snprintf(p, sizeof p, "/sys/class/net/%.200s/wireless", e->d_name);
		has_wifi = e->d_name[0] != '.' && !stat(p, &st);
	}
	if (d) closedir(d);
}

// --- parametres rapides -------------------------------------------------------------------------------------------
typedef struct { enum Icon i; const char *l; bool on; int z, arg; } Tile;
static int qsel = -1; // clavier : les tuiles, puis les curseurs, puis la roue dentee
static int tiles(Tile *t) {
	static const char *const modes[] = {"Silencieux", "Équilibré", "Performance"};
	int n = 0;
	if (has_wifi) t[n++] = (Tile){I_WIFI, sys.wifi[0] ? sys.wifi : "Wi-Fi", sys.wifi[0] != 0, Z_WIFITOG, 0};
	t[n++] = (Tile){power_mode ? I_BOLT : I_LEAF, modes[power_mode % 3], power_mode == 2, Z_MODE, (power_mode + 1) % 3};
	t[n++] = (Tile){I_MOON, "Mode sombre", !theme_light, Z_THEME, !theme_light};
	t[n++] = (Tile){I_CAMERA, "Capture d'écran", false, Z_SHOT, 0};
	t[n++] = (Tile){I_SYSTEM, "Écran éteint", false, Z_NAP, 0};
	t[n++] = (Tile){I_EDIT, kbd_us ? "Clavier QWERTY" : "Clavier AZERTY", false, Z_FILTER, 0};
	if (!has_wifi) t[n++] = (Tile){I_NET, sys.online ? "Réseau" : "Hors ligne", sys.online, Z_WIFI, 0};
	return n;
}
static int sliders(void) { return (light_max != 0) + 1; }
void quick_reset(void) { qsel = -1; probe(); }
static int battery(void) { // pourcentage, -1 sans batterie (celles des souris et claviers ne comptent pas)
	DIR *d = opendir("/sys/class/power_supply");
	int pct = -1;
	for (struct dirent *e; d && pct < 0 && (e = readdir(d));) {
		char p[320], b[32];
		if (e->d_name[0] == '.') continue;
		snprintf(p, sizeof p, "/sys/class/power_supply/%s/type", e->d_name);
		if (read_file(p, b, sizeof b) <= 0 || strncmp(b, "Battery", 7)) continue;
		snprintf(p, sizeof p, "/sys/class/power_supply/%s/scope", e->d_name);
		if (read_file(p, b, sizeof b) > 0 && !strncmp(b, "Device", 6)) continue;
		snprintf(p, sizeof p, "/sys/class/power_supply/%s/capacity", e->d_name);
		if (read_file(p, b, sizeof b) > 0) pct = iclamp(atoi(b), 0, 100);
	}
	if (d) closedir(d);
	return pct;
}
Rect quick_rect(void) {
	Tile t[8];
	int rows = (tiles(t) + 2) / 3, h = 20 + rows * 84 + sliders() * 40 + 12 + 48;
	return rect(W - 360 - 12, H - BAR - 12 - h, 360, h);
}
static void slider(Rect r, enum Icon i, int pct, bool dim, int id, bool focus) { // icone, rail, pouce rond
	int x = r.x + 36, w = r.w - 36 - 40, y = r.y + r.h / 2, on = w * iclamp(pct, 0, 100) / 100;
	for (int k = 0; k <= 20; k++) ui_zone(rect(x + w * k / 20 - w / 40, r.y, w / 20 + 1, r.h), id, k * 5);
	if (id == Z_BRIGHT) { // un soleil dessine
		ring(r.x + 10, y, 4, 1.4f, T.text);
		for (int k = 0; k < 8; k++) { float a = k * 0.785398f; line(r.x + 10 + cosf(a) * 6.5f, y + sinf(a) * 6.5f, r.x + 10 + cosf(a) * 9, y + sinf(a) * 9, 1.4f, T.text); }
	} else icon(i, r.x + 10, y, 16, dim ? T.dim : T.text);
	fill_round(rect(x, y - 2, w, 4), 2, C_ALL, T.line);
	if (on > 4) fill_round(rect(x, y - 2, on, 4), 2, C_ALL, dim ? T.dim : T.accent);
	ring(x + on, y + 1, 10, 0, 0x30000000);
	ring(x + on, y, 9, 0, T.raised);
	ring(x + on, y, focus ? 6 : 5, 0, dim ? T.dim : T.accent);
	if (focus) ring(x + on, y, 11, 1.5f, T.accent);
}
void quick_draw(Rect m) {
	Tile t[8];
	int n = tiles(t), rows = (n + 2) / 3;
	for (int i = 0; i < n; i++) {
		Rect r = rect(m.x + 20 + i % 3 * 112, m.y + 20 + i / 3 * 84, 96, 46);
		bool split = t[i].z == Z_WIFITOG; // moitie interrupteur, moitie liste, comme sous Windows
		Rect a = split ? rect(r.x, r.y, 48, r.h) : r, b = rect(r.x + 48, r.y, 48, r.h);
		bool h = ui_zone(a, t[i].z, t[i].arg), h2 = split && ui_zone(b, Z_WIFI, 0), on = t[i].on;
		fill_round(r, 4, C_ALL, on ? T.accent : T.raised);
		if (h) fill_round(a, 4, split ? C_TL | C_BL : C_ALL, on ? theme_light ? 0x26ffffff : 0x1f000000 : T.hover);
		if (h2) fill_round(b, 4, C_TR | C_BR, on ? theme_light ? 0x26ffffff : 0x1f000000 : T.hover);
		stroke_round(r, 4, T.edge);
		Color c = on ? T.on_accent : T.text;
		icon(t[i].i, a.x + a.w / 2, r.y + r.h / 2, 18, c);
		if (split) { fill(rect(r.x + 48, r.y + 1, 1, r.h - 2), on ? (c & 0xffffff) | 0x50000000 : T.line); icon(I_RIGHT, b.x + 24, r.y + r.h / 2, 14, c); }
		if (qsel == i) { stroke_round(inset(r, -3), 7, T.text); stroke_round(inset(r, -2), 6, T.text); }
		text(rect(r.x - 6, r.y + 50, r.w + 12, 20), CENTER, F_REG, 12, T.text, t[i].l);
	}
	int y = m.y + 20 + rows * 84, k = n;
	if (light_max) { slider(rect(m.x + 24, y, m.w - 48, 32), I_SYSTEM, light_pct(), false, Z_BRIGHT, qsel == k); k++; y += 40; }
	if (sound_on()) {
		bool mute = sound_mute || !sound_volume;
		slider(rect(m.x + 24, y, m.w - 48, 32), mute ? I_MUTE : I_SOUND, sound_volume, mute, Z_VOL, qsel == k);
		if (ui_zone(rect(m.x + 20, y, 30, 32), Z_MUTE, 0)) { fill_round(rect(m.x + 20, y + 1, 30, 30), 4, C_ALL, T.soft); }
		ui_icon_button(rect(m.x + m.w - 52, y, 32, 32), I_RIGHT, true, Z_OUT, 0); // sortie suivante
	} else {
		icon(I_MUTE, m.x + 34, y + 16, 16, T.dim);
		text(rect(m.x + 60, y, 220, 32), LEFT, F_REG, 12, T.dim, "Aucune sortie son");
	}
	int by = m.y + m.h - 48;
	fill_round(rect(m.x + 1, by, m.w - 2, 47), 7, C_BL | C_BR, T.soft);
	fill(rect(m.x + 1, by, m.w - 2, 1), T.edge);
	int bat = battery(); // un PC sans batterie n'affiche rien
	if (bat >= 0) {
		char info[32];
		snprintf(info, sizeof info, "Batterie %d %%", bat);
		icon(I_BOLT, m.x + 28, by + 24, 16, T.dim);
		text(rect(m.x + 42, by, 200, 48), LEFT, F_REG, 12, T.dim, info);
	}
	Rect g = rect(m.x + m.w - 50, by + 8, 32, 32);
	ui_icon_button(g, I_TUNE, true, Z_SETTINGS, 0);
	if (qsel == n + sliders()) stroke_round(g, 5, T.accent);
}
bool quick_action(int id, int arg) {
	switch (id) {
	case Z_WIFITOG: {
		static const char *const off[] = {"wifi", "coupe", NULL}, *const on[] = {"wifi", "liste", NULL};
		if (sys.wifi[0]) job_run(off, NULL, 0);
		else { job_run(on, NULL, 0); wm_launch(&app_reseau); }
		return true;
	}
	case Z_FILTER: kbd_us = !kbd_us; plat_layout(kbd_us); config_save(); break;
	case Z_BRIGHT: light_set(arg); break;
	default: return false;
	}
	pop_damage();
	return true;
}
void quick_key(Key k) {
	Tile t[8];
	int n = tiles(t), ns = sliders(), total = n + ns + 1;
	bool tab = k.sym == XKB_KEY_Tab || k.sym == XKB_KEY_ISO_Left_Tab, enter = k.sym == XKB_KEY_Return || k.sym == XKB_KEY_KP_Enter || k.sym == XKB_KEY_space;
	int slide = qsel >= n && qsel < n + ns ? (light_max && qsel == n ? Z_BRIGHT : Z_VOL) : 0;
	if (tab) qsel = (qsel + ((k.mods & M_SHIFT) ? total - 1 : 1) + (qsel < 0 && (k.mods & M_SHIFT))) % total;
	else if (k.sym == XKB_KEY_Down) qsel = qsel < 0 ? 0 : qsel + 3 < n ? qsel + 3 : qsel < n ? n : imin(qsel + 1, total - 1);
	else if (k.sym == XKB_KEY_Up) qsel = qsel >= n ? (qsel == n ? n - 1 : qsel - 1) : imax(0, qsel - 3);
	else if (slide && (k.sym == XKB_KEY_Left || k.sym == XKB_KEY_Right)) {
		int d = k.sym == XKB_KEY_Left ? -5 : 5;
		if (slide == Z_VOL) sound_set(sound_volume + d, false); else light_set(light_pct() + d);
	} else if (k.sym == XKB_KEY_Left) qsel = imax(0, qsel - 1);
	else if (k.sym == XKB_KEY_Right) qsel = imin(total - 1, qsel + 1);
	else if (enter && qsel >= 0 && qsel < n) shell_action(t[qsel].z, t[qsel].arg);
	else if (enter && slide == Z_VOL) sound_set(sound_volume, !sound_mute);
	else if (enter && qsel == n + ns) shell_action(Z_SETTINGS, 0);
	pop_damage();
}

// --- notifications : passees (dans le panneau) et qui passent (en bas a droite) -----------------------------------
#define HIST_MAX 8
#define NOTE_H 72
typedef struct { enum Icon icon; char title[48], body[128], at[8]; } Past;
static Past hist[HIST_MAX];
static int nhist, unseen;
static bool dnd, folded;
#define TOAST_H 98
#define TOAST_W 364
typedef struct { enum Icon icon; char title[48], body[128]; double until, born; int dx; } Toast; // dx : decalage d'arrivee
static Toast toasts[3];
static int ntoast, toast_hot = -1, cal_off;

int notes_unseen(void) { return unseen; }
bool notes_dnd(void) { return dnd; }
static const App *source(enum Icon i) {
	for (int k = 0; k < NAPPS; k++) if (apps[k]->icon == i && i != I_APP) return apps[k];
	return NULL;
}
static void source_mark(enum Icon i, int cx, int cy) { // petite icone de qui parle
	const App *a = source(i);
	if (a) app_pic(a, cx, cy, 16); else icon(i, cx, cy, 16, T.text);
}
static Rect toast_rect(int i) { return rect(W - TOAST_W - 12 + toasts[i].dx, H - BAR - 12 - (ntoast - i) * (TOAST_H + 12) + 12, TOAST_W, TOAST_H); }
static void toast_damage(void) { wm_damage(rect(W - TOAST_W - 12 - SHADOW, H - BAR - 3 * (TOAST_H + 12) - SHADOW - 12, TOAST_W + 12 + SHADOW, 3 * (TOAST_H + 12) + 2 * SHADOW)); }

void toast(enum Icon i, const char *title, const char *body) {
	bool brief = !strcmp(body, "Un instant."); // un simple lancement ne se garde pas
	if (!dnd) {
		toast_damage();
		if (ntoast == 3) { memmove(toasts, toasts + 1, 2 * sizeof *toasts); ntoast = 2; }
		Toast *t = &toasts[ntoast++];
		t->icon = i; t->born = now(); t->until = t->born + 6; t->dx = 64;
		snprintf(t->title, sizeof t->title, "%s", title);
		snprintf(t->body, sizeof t->body, "%s", body);
		toast_damage();
	}
	if (brief) return;
	if (pop == POP_CAL) pop_damage();
	memmove(hist + 1, hist, sizeof hist - sizeof *hist);
	if (nhist < HIST_MAX) nhist++;
	Past *p = hist;
	p->icon = i;
	snprintf(p->title, sizeof p->title, "%s", title);
	snprintf(p->body, sizeof p->body, "%s", body);
	time_t at = time(NULL);
	struct tm tm;
	strftime(p->at, sizeof p->at, "%H:%M", localtime_r(&at, &tm));
	if (pop == POP_CAL) pop_damage();
	else { unseen++; shell_bar_damage(); }
}
static void drop_toast(int i) {
	toast_damage();
	for (; i < ntoast - 1; i++) toasts[i] = toasts[i + 1];
	ntoast--;
	toast_hot = -1;
	toast_damage();
}
void toast_end(enum Icon i) { for (int k = ntoast - 1; k >= 0; k--) if (toasts[k].icon == i) drop_toast(k); }
bool toasts_hit(int x, int y) {
	for (int i = 0; i < ntoast; i++) if (!pop && inside(toast_rect(i), x, y)) return true;
	return false;
}
void toasts_hover(int id, int arg) {
	int h = id == Z_TOAST || id == Z_TOASTX ? arg : -1;
	if (h != toast_hot) { toast_hot = h; toast_damage(); }
}
void toasts_draw(void) {
	for (int i = 0; i < ntoast; i++) {
		const Toast *t = &toasts[i];
		Rect r = toast_rect(i), x = rect(r.x + r.w - 36, r.y + 6, 28, 26);
		bool h = ui_zone(r, Z_TOAST, i), hx = ui_zone(x, Z_TOASTX, i);
		panel(r, 8, SHADOW);
		if (h) stroke_round(r, 8, T.dim);
		source_mark(t->icon, r.x + 24, r.y + 20);
		const App *a = source(t->icon);
		text(rect(r.x + 40, r.y + 10, r.w - 90, 20), LEFT, F_REG, 12, T.dim, a ? a->name : "BeretOS");
		if (hx) fill_round(x, 4, C_ALL, T.hover);
		if (h || hx) icon(I_CLOSE, x.x + 14, x.y + 13, 12, T.text);
		text(rect(r.x + 16, r.y + 38, r.w - 32, 22), LEFT, F_BOLD, 14, T.text, t->title);
		text(rect(r.x + 16, r.y + 64, r.w - 32, 22), LEFT, F_REG, 14, T.dim, t->body);
	}
}
bool toasts_animate(void) {
	bool busy = false;
	for (int i = 0; i < ntoast; i++) if (toasts[i].dx) {
		float k = 1 - fminf(1, (now() - toasts[i].born) / 0.17);
		toasts[i].dx = 64 * k * k * k;
		if (!pop) toast_damage();
		busy = true;
	}
	return busy;
}
void toasts_tick(void) { // survolee, elle reste
	for (int i = ntoast - 1; i >= 0; i--) {
		if (i == toast_hot) toasts[i].until = imax(toasts[i].until, now() + 3);
		else if (now() > toasts[i].until) drop_toast(i);
	}
}

// --- calendrier et centre de notifications : deux panneaux l'un sur l'autre ---------------------------------------
static int cal_h(void) { return folded ? 48 : 356; }
static int notes_shown(void) { return imin(nhist, iclamp((H - BAR - 36 - cal_h() - 56) / (NOTE_H + 8), 0, 5)); }
static int notes_h(void) { return 48 + (notes_shown() ? notes_shown() * (NOTE_H + 8) + 4 : 56); }
Rect cal_rect(void) {
	int h = notes_h() + 12 + cal_h();
	return rect(W - 360 - 12, H - BAR - 12 - h, 360, h);
}
void cal_reset(void) { cal_off = 0; unseen = 0; shell_bar_damage(); }
static void draw_notes(Rect m) {
	panel(m, 8, SHADOW);
	text(rect(m.x + 16, m.y + 8, 150, 32), LEFT, F_BOLD, 14, T.text, "Notifications");
	int right = m.x + m.w - 12;
	if (nhist) {
		int w = text_w(F_REG, 12, "Effacer tout") + 20;
		Rect c = rect(right - w, m.y + 11, w, 26);
		bool h = ui_zone(c, Z_CLEAR, 0);
		fill_round(c, 4, C_ALL, h ? T.hover : T.raised);
		stroke_round(c, 4, T.edge);
		text(c, CENTER, F_REG, 12, T.text, "Effacer tout");
		right = c.x - 8;
	}
	Rect d = rect(right - 30, m.y + 9, 30, 30);
	bool h = ui_zone(d, Z_DND, 0);
	if (h || dnd) fill_round(d, 4, C_ALL, dnd ? T.accent : T.hover);
	icon(I_MOON, d.x + 15, d.y + 15, 16, dnd ? T.on_accent : T.text);
	if (h) text(rect(m.x + 130, m.y + 9, d.x - m.x - 138, 30), RIGHT, F_REG, 12, T.dim, dnd ? "Réactiver les bannières" : "Ne pas déranger");
	if (!notes_shown()) text(rect(m.x, m.y + 48, m.w, 40), CENTER, F_REG, 14, T.dim, "Aucune nouvelle notification");
	for (int i = 0; i < notes_shown(); i++) {
		Rect r = rect(m.x + 8, m.y + 48 + i * (NOTE_H + 8), m.w - 16, NOTE_H), x = rect(r.x + r.w - 30, r.y + 6, 24, 22);
		bool hr = ui_zone(r, Z_NONE, 0), hx = ui_zone(x, Z_NOTEX, i);
		fill_round(r, 6, C_ALL, T.raised);
		stroke_round(r, 6, T.edge);
		source_mark(hist[i].icon, r.x + 18, r.y + 18);
		text(rect(r.x + 34, r.y + 8, r.w - 110, 20), LEFT, F_BOLD, 12, T.text, hist[i].title);
		if (hr || hx) { if (hx) fill_round(x, 4, C_ALL, T.hover); icon(I_CLOSE, x.x + 12, x.y + 11, 12, T.text); }
		else text(rect(r.x + r.w - 56, r.y + 8, 46, 20), RIGHT, F_REG, 12, T.dim, hist[i].at);
		text(rect(r.x + 12, r.y + 38, r.w - 24, 24), LEFT, F_REG, 12, T.dim, hist[i].body);
	}
}
static void chevron(int cx, int cy, bool up, Color c) {
	int d = up ? -3 : 3;
	line(cx - 5, cy - d / 2.f, cx, cy + d / 2.f + d / 3.f, 1.3f, c);
	line(cx, cy + d / 2.f + d / 3.f, cx + 5, cy - d / 2.f, 1.3f, c);
}
static void arrow_button(Rect r, bool up, int id) {
	if (ui_zone(r, id, 0)) fill_round(r, 4, C_ALL, ui_pressed(r, id, 0) ? T.line : T.hover);
	chevron(r.x + r.w / 2, r.y + r.h / 2, up, T.text);
}
void cal_draw(Rect m) {
	int nh = notes_h();
	draw_notes(rect(m.x, m.y, m.w, nh));
	Rect c = rect(m.x, m.y + nh + 12, m.w, cal_h());
	panel(c, 8, SHADOW);
	time_t t = time(NULL);
	struct tm today, f;
	localtime_r(&t, &today);
	f = today;
	f.tm_mday = 1; f.tm_mon += cal_off; f.tm_hour = 12; f.tm_isdst = -1;
	mktime(&f);
	char b[64];
	snprintf(b, sizeof b, "%s %d %s", days[today.tm_wday], today.tm_mday, months[today.tm_mon]);
	b[0] -= 32;
	text(rect(c.x + 20, c.y + 8, c.w - 70, 32), LEFT, F_REG, 14, T.text, b);
	arrow_button(rect(c.x + c.w - 44, c.y + 9, 30, 30), folded, Z_CALFOLD);
	if (folded) return;
	fill(rect(c.x + 1, c.y + 47, c.w - 2, 1), T.line);
	snprintf(b, sizeof b, "%s %d", months[f.tm_mon], f.tm_year + 1900);
	b[0] -= 32;
	Rect title = rect(c.x + 14, c.y + 56, 180, 30);
	if (ui_zone(title, Z_TODAY, 0) && cal_off) fill_round(title, 4, C_ALL, T.hover);
	text(rect(title.x + 6, title.y, title.w - 6, title.h), LEFT, F_BOLD, 14, T.text, b);
	arrow_button(rect(c.x + c.w - 80, c.y + 56, 30, 30), true, Z_PREV);
	arrow_button(rect(c.x + c.w - 44, c.y + 56, 30, 30), false, Z_NEXT);
	static const char *const d[] = {"lu", "ma", "me", "je", "ve", "sa", "di"};
	int x0 = c.x + 12, cw = (c.w - 24) / 7;
	for (int i = 0; i < 7; i++) text(rect(x0 + i * cw, c.y + 94, cw, 24), CENTER, F_BOLD, 12, T.text, d[i]);
	int first = (f.tm_wday + 6) % 7; // six semaines entieres, les jours voisins en pale
	for (int i = 0; i < 42; i++) {
		struct tm g = f;
		g.tm_mday = 1 - first + i; g.tm_isdst = -1;
		mktime(&g);
		int cx = x0 + i % 7 * cw + cw / 2, cy = c.y + 138 + i / 7 * 40;
		bool now_ = g.tm_year == today.tm_year && g.tm_yday == today.tm_yday, in = g.tm_mon == f.tm_mon;
		if (now_) ring(cx, cy, 16, 0, T.accent);
		snprintf(b, sizeof b, "%d", g.tm_mday);
		text(rect(cx - 20, cy - 15, 40, 30), CENTER, now_ ? F_BOLD : F_REG, 14, now_ ? T.on_accent : in ? T.text : T.dim, b);
	}
}
void cal_key(Key k) {
	if (k.sym == XKB_KEY_Left || k.sym == XKB_KEY_Up || k.sym == XKB_KEY_Page_Up) cal_off--;
	else if (k.sym == XKB_KEY_Right || k.sym == XKB_KEY_Down || k.sym == XKB_KEY_Page_Down) cal_off++;
	else if (k.sym == XKB_KEY_Home) cal_off = 0;
	else if (k.sym == XKB_KEY_Delete) { nhist = 0; wm_damage_all(); }
	pop_damage();
}
bool panels_action(int id, int arg) {
	switch (id) {
	case Z_CLEAR: pop_damage(); nhist = 0; break;
	case Z_NOTEX:
		pop_damage();
		if (arg < nhist) { memmove(hist + arg, hist + arg + 1, (nhist - 1 - arg) * sizeof *hist); nhist--; }
		break;
	case Z_DND: dnd = !dnd; while (dnd && ntoast) drop_toast(0); shell_bar_damage(); break;
	case Z_CALFOLD: pop_damage(); folded = !folded; break;
	case Z_PREV: cal_off--; break;
	case Z_NEXT: cal_off++; break;
	case Z_TODAY: cal_off = 0; break;
	case Z_TOAST: case Z_TOASTX:
		if (arg < ntoast) {
			bool net = toasts[arg].icon == I_WIFI && id == Z_TOAST;
			drop_toast(arg);
			if (net) wm_launch(&app_reseau);
		}
		return true;
	default: return false;
	}
	pop_damage();
	return true;
}

// --- volume : l'indicateur des touches du clavier -----------------------------------------------------------------
static double vol_until;
static Rect vol_rect(void) { return rect(W / 2 - 96, H - BAR - 60, 192, 48); }
void shell_volume(int step) {
	if (step) sound_set(sound_volume + step, false); else sound_set(sound_volume, !sound_mute);
	vol_until = now() + 1.5;
	shell_bar_damage();
	if (pop) pop_damage(); else wm_damage(inset(vol_rect(), -SHADOW - 8));
}
void volume_draw(void) {
	if (!vol_until || pop) return;
	Rect r = vol_rect();
	panel(r, 8, SHADOW);
	bool mute = sound_mute || !sound_volume;
	icon(mute ? I_MUTE : I_SOUND, r.x + 24, r.y + 24, 18, mute ? T.dim : T.text);
	int x = r.x + 46, w = r.w - 62;
	fill_round(rect(x, r.y + 22, w, 4), 2, C_ALL, T.line);
	if (!mute && w * sound_volume / 100 >= 4) fill_round(rect(x, r.y + 22, w * sound_volume / 100, 4), 2, C_ALL, T.accent);
}
void volume_tick(void) { if (vol_until && now() > vol_until) { vol_until = 0; wm_damage(inset(vol_rect(), -SHADOW - 8)); } }
