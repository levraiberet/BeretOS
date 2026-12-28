// Horloge : minuteur, chronometre, alarmes. Au repos, un seul reveil est arme dans le noyau : aucun processeur.
#include "acces.h"
#include <errno.h>
#include <stdint.h>
#include <sys/epoll.h>
#include <sys/stat.h>
#include <sys/timerfd.h>
#include <time.h>
#include <xkbcommon/xkbcommon-keysyms.h>

enum { Z_PAGE = 1, Z_STEP, Z_PRESET, Z_GO, Z_RESET, Z_LAP, Z_ADD, Z_DEL, Z_ONOFF, Z_DAILY, Z_HM, Z_OK, Z_NO };
#define NA 12
typedef struct { int h, m; bool on, daily; time_t next; } Alarm;
static Alarm al[NA];
static int nal, page, dur = 300, edit_h = 7, edit_m;
static bool editing;
static time_t tend;          // fin du minuteur en cours (heure reelle), 0 : arrete
static int left_;            // secondes restantes du minuteur arrete ou en pause, 0 : la duree choisie
static double sw_start, sw_acc; // chronometre : depart (0 : arrete) et temps cumule
static double laps[50];
static int nlaps;
static int ep = -1, wake = -1, beat = -1, beat_ms;

static void arm_beat(int ms) { // rafraichissement de l'affichage, seulement pendant qu'il change a l'ecran
	if (beat < 0 || ms == beat_ms) return;
	beat_ms = ms;
	struct itimerspec t = {.it_value = {ms / 1000, ms % 1000 * 1000000L}, .it_interval = {ms / 1000, ms % 1000 * 1000000L}};
	timerfd_settime(beat, 0, &t, NULL);
}
static time_t next_of(const Alarm *a, time_t from) {
	struct tm t;
	localtime_r(&from, &t);
	t.tm_hour = a->h; t.tm_min = a->m; t.tm_sec = 0; t.tm_isdst = -1;
	time_t n = mktime(&t);
	if (n <= from) { t.tm_mday++; t.tm_hour = a->h; t.tm_min = a->m; t.tm_isdst = -1; n = mktime(&t); }
	return n;
}
static void arm_wake(void) { // le prochain evenement, ou rien
	time_t n = tend;
	for (int i = 0; i < nal; i++) if (al[i].on && (!n || al[i].next < n)) n = al[i].next;
	struct itimerspec t = {.it_value = {n, 0}};
	if (wake >= 0) timerfd_settime(wake, TFD_TIMER_ABSTIME | TFD_TIMER_CANCEL_ON_SET, &t, NULL);
}
static const char *conf(void) { return access("/data", W_OK) ? "/tmp/beretos-horloge.conf" : "/data/beretos/horloge.conf"; }
static void store(void) {
	char b[1024];
	int n = snprintf(b, sizeof b, "minuteur %lld %d %d\n", (long long)tend, left_, dur);
	for (int i = 0; i < nal; i++) n += snprintf(b + n, sizeof b - n, "alarme %d %d %d %d\n", al[i].h, al[i].m, al[i].on, al[i].daily);
	if (!access("/data", W_OK)) mkdir("/data/beretos", 0755);
	if (!write_atomic(conf(), b, n)) toast(I_TUNE, "Horloge", "Les réglages n'ont pas pu être enregistrés.");
	arm_wake();
}
void horloge_init(void) {
	ep = epoll_create1(EPOLL_CLOEXEC);
	wake = timerfd_create(CLOCK_REALTIME, TFD_CLOEXEC | TFD_NONBLOCK);
	beat = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
	if (ep < 0) return;
	epoll_ctl(ep, EPOLL_CTL_ADD, wake, &(struct epoll_event){.events = EPOLLIN, .data.fd = wake});
	epoll_ctl(ep, EPOLL_CTL_ADD, beat, &(struct epoll_event){.events = EPOLLIN, .data.fd = beat});
	char b[1024];
	if (read_file(conf(), b, sizeof b) <= 0) return;
	for (char *l = strtok(b, "\n"); l; l = strtok(NULL, "\n")) {
		long long e;
		int left, d, h, m, on, daily;
		if (sscanf(l, "minuteur %lld %d %d", &e, &left, &d) == 3) { tend = e; left_ = left; dur = iclamp(d, 1, 359999); }
		if (sscanf(l, "alarme %d %d %d %d", &h, &m, &on, &daily) == 4 && nal < NA) {
			al[nal] = (Alarm){iclamp(h, 0, 23), iclamp(m, 0, 59), on, daily, 0};
			al[nal].next = next_of(&al[nal], time(NULL));
			nal++;
		}
	}
	arm_wake();
}
int horloge_fd(void) { return ep; }
static void ring_(const char *title, const char *body) { // une vraie fenetre, qui attend qu'on la voie
	Dialog d = {.title = title, .img = "horloge", .icon = I_TUNE, .text = body, .progress = -1, .ok = "OK"};
	if (!dialog_open(&d)) toast(I_TUNE, title, body);
}
void horloge_fire(void) {
	uint64_t ticks;
	bool moved = read(wake, &ticks, sizeof ticks) < 0 && errno == ECANCELED; // l'heure a ete changee
	if (read(beat, &ticks, sizeof ticks) > 0) {
		if (!wm_visible(&app_horloge)) arm_beat(0);
		else wm_damage_app(&app_horloge);
	}
	time_t now_ = time(NULL);
	bool changed = false;
	if (tend && now_ >= tend) {
		tend = 0; left_ = 0;
		ring_("Minuteur", "Le temps est écoulé.");
		changed = true;
	}
	for (int i = 0; i < nal; i++) {
		if (moved) al[i].next = next_of(&al[i], now_ - 1);
		if (!al[i].on || now_ < al[i].next) continue;
		char b[64];
		snprintf(b, sizeof b, "Il est %02d:%02d.", al[i].h, al[i].m);
		ring_("Alarme", b);
		if (al[i].daily) al[i].next = next_of(&al[i], now_); else al[i].on = false;
		changed = true;
	}
	if (changed) { store(); wm_damage_app(&app_horloge); }
	else if (moved) arm_wake();
}
static int timer_left(void) { return tend ? imax(0, tend - time(NULL)) : left_ ? left_ : dur; }
static double sw_now(void) { return sw_acc + (sw_start ? now() - sw_start : 0); }
static void clock_text(char *o, size_t n, double s, bool cents) {
	long t = s;
	if (cents) snprintf(o, n, "%02ld:%02ld:%02ld,%02d", t / 3600, t / 60 % 60, t % 60, (int)((s - t) * 100));
	else snprintf(o, n, "%02ld:%02ld:%02ld", t / 3600, t / 60 % 60, t % 60);
}
static void timer_go(void) {
	if (tend) { left_ = imax(1, timer_left()); tend = 0; }
	else { tend = time(NULL) + timer_left(); left_ = 0; }
	store();
}
static void sw_go(void) {
	if (sw_start) { sw_acc += now() - sw_start; sw_start = 0; }
	else sw_start = now();
}
static void stepper(int x, int y, int value, int which, const char *unit) { // « + », deux chiffres, « - »
	Rect up = rect(x + 14, y, 56, 28), dn = rect(x + 14, y + 100, 56, 28);
	if (ui_zone(up, Z_STEP, which * 2)) fill_round(up, 5, C_ALL, T.hover);
	if (ui_zone(dn, Z_STEP, which * 2 + 1)) fill_round(dn, 5, C_ALL, T.hover);
	icon(I_ADD, up.x + 28, up.y + 14, 16, T.text);
	icon(I_MIN, dn.x + 28, dn.y + 14, 16, T.text);
	char b[8];
	snprintf(b, sizeof b, "%02d", value);
	fill_round(rect(x, y + 34, 84, 60), 8, C_ALL, T.panel);
	text(rect(x, y + 34, 84, 60), CENTER, F_BOLD, 40, T.text, b);
	text(rect(x, y + 130, 84, 20), CENTER, F_REG, 12, T.dim, unit);
}
static void draw(Win *w, Rect r) {
	(void)w;
	fill_round(r, 8, C_BL | C_BR, T.surface);
	static const char *const pages[] = {"Minuteur", "Chronomètre", "Alarmes"};
	int total = 6;
	for (int i = 0; i < 3; i++) total += text_w(F_BOLD, 14, pages[i]) + 24;
	ui_segment(r.x + (r.w - total) / 2, r.y + 10, pages, 3, page, Z_PAGE);
	int cx = r.x + r.w / 2, y = r.y + 62, beat_want = 0;
	char b[64];
	if (page == 0) {
		int left = timer_left();
		bool idle = !tend && !left_;
		if (idle) {
			stepper(cx - 138, y, dur / 3600, 0, "heures"); stepper(cx - 42, y, dur / 60 % 60, 1, "minutes"); stepper(cx + 54, y, dur % 60, 2, "secondes");
			static const int preset[] = {1, 3, 5, 10, 30};
			int wide = -6;
			for (int i = 0; i < 5; i++) { snprintf(b, sizeof b, "%d min", preset[i]); wide += ui_button_w(b) + 6; }
			for (int i = 0, x = cx - wide / 2; i < 5; i++) {
				snprintf(b, sizeof b, "%d min", preset[i]);
				x += ui_button(x, y + 166, b, B_NORMAL, true, Z_PRESET, preset[i] * 60) + 6;
			}
		} else {
			int cy = y + 100;
			ring(cx, cy, 88, 7, T.track);
			float frac = (float)left / imax(1, dur);
			for (int i = 0; i < 120 * frac; i++) { float a = -(float)M_PI / 2 + i * (float)M_PI / 60; line(cx + 88 * cosf(a), cy + 88 * sinf(a), cx + 88 * cosf(a + .055f), cy + 88 * sinf(a + .055f), 7, T.accent); }
			clock_text(b, sizeof b, left, false);
			text(rect(cx - 80, cy - 20, 160, 40), CENTER, F_BOLD, 32, T.text, b);
			if (tend) beat_want = 1000;
		}
		int by = y + 220;
		ui_button(cx - 104, by, tend ? "Pause" : left_ ? "Reprendre" : "Démarrer", B_PRIMARY, dur > 0, Z_GO, 0);
		ui_button(cx + 12, by, "Réinitialiser", B_NORMAL, !idle, Z_RESET, 0);
		if (tend) { char h[16]; struct tm t; localtime_r(&tend, &t); strftime(h, sizeof h, "%H:%M", &t); snprintf(b, sizeof b, "Fin à %s", h); text(rect(r.x, by + 40, r.w, 24), CENTER, F_REG, 13, T.dim, b); }
	} else if (page == 1) {
		clock_text(b, sizeof b, sw_now(), true);
		text(rect(r.x, y + 20, r.w, 60), CENTER, F_BOLD, 46, T.text, b);
		int by = y + 100;
		ui_button(cx - 160, by, sw_start ? "Pause" : sw_acc ? "Reprendre" : "Démarrer", B_PRIMARY, true, Z_GO, 0);
		ui_button(cx - 40, by, "Tour", B_NORMAL, sw_start, Z_LAP, 0);
		ui_button(cx + 40, by, "Réinitialiser", B_NORMAL, sw_start || sw_acc, Z_RESET, 0);
		int ly = by + 48;
		for (int i = nlaps - 1; i >= 0 && ly + 24 < r.y + r.h; i--, ly += 26) {
			char t[32], d[32];
			clock_text(t, sizeof t, laps[i], true);
			clock_text(d, sizeof d, laps[i] - (i ? laps[i - 1] : 0), true);
			snprintf(b, sizeof b, "Tour %d", i + 1);
			text(rect(cx - 150, ly, 80, 24), LEFT, F_REG, 14, T.dim, b);
			text(rect(cx - 70, ly, 100, 24), RIGHT, F_REG, 14, T.text, d);
			text(rect(cx + 40, ly, 110, 24), RIGHT, F_REG, 14, T.dim, t);
		}
		if (sw_start) beat_want = 100;
	} else if (editing) {
		text(rect(r.x, y, r.w, 28), CENTER, F_BOLD, 16, T.text, "Nouvelle alarme");
		stepper(cx - 90, y + 36, edit_h, 3, "heures"); stepper(cx + 6, y + 36, edit_m, 4, "minutes");
		ui_button(cx - 90, y + 214, "Enregistrer", B_PRIMARY, true, Z_OK, 0);
		ui_button(cx + 20, y + 214, "Annuler", B_NORMAL, true, Z_NO, 0);
	} else {
		for (int i = 0; i < nal && y + 56 < r.y + r.h - 44; i++, y += 62) {
			Rect l = rect(r.x + 12, y, r.w - 24, 56);
			fill_round(l, 8, C_ALL, T.panel);
			snprintf(b, sizeof b, "%02d:%02d", al[i].h, al[i].m);
			text(rect(l.x + 16, l.y, 90, l.h), LEFT, F_BOLD, 26, al[i].on ? T.text : T.dim, b);
			ui_button(l.x + 110, l.y + 12, al[i].daily ? "Tous les jours" : "Une fois", B_GHOST, true, Z_DAILY, i);
			Rect sw = rect(l.x + l.w - 92, l.y + 18, 40, 20); // interrupteur
			ui_zone(sw, Z_ONOFF, i);
			if (al[i].on) { fill_round(sw, 10, C_ALL, T.accent); ellipse(sw.x + 30, sw.y + 10, 6, 6, T.on_accent); }
			else { stroke_round(sw, 10, T.dim); ellipse(sw.x + 10, sw.y + 10, 6, 6, T.dim); }
			ui_icon_button(rect(l.x + l.w - 40, l.y + 13, 30, 30), I_TRASH, true, Z_DEL, i);
		}
		if (!nal) text(rect(r.x, y + 40, r.w, 24), CENTER, F_REG, 14, T.dim, "Aucune alarme.");
		ui_button(cx - 70, r.y + r.h - 44, "Ajouter une alarme", B_PRIMARY, nal < NA, Z_ADD, 0);
	}
	if (beat_want != beat_ms) arm_beat(beat_want);
}
static void step(int which) {
	int way = which & 1 ? -1 : 1, f = which / 2;
	if (f <= 2) {
		int h = dur / 3600, m = dur / 60 % 60, s = dur % 60;
		if (f == 0) h = (h + way + 100) % 100; else if (f == 1) m = (m + way + 60) % 60; else s = (s + way * (s % 5 ? 1 : 5) + 60) % 60;
		dur = h * 3600 + m * 60 + s;
		store();
	} else if (f == 3) edit_h = (edit_h + way + 24) % 24;
	else edit_m = (edit_m + way * (held_mods() & M_SHIFT ? 10 : 1) + 60) % 60;
}
static void action(Win *w, int id, int arg) {
	(void)w;
	if (id == Z_PAGE) { page = arg; editing = false; }
	else if (id == Z_STEP) step(arg);
	else if (id == Z_PRESET) { dur = arg; timer_go(); }
	else if (id == Z_GO) { if (page == 0) timer_go(); else sw_go(); }
	else if (id == Z_RESET) { if (page == 0) { tend = 0; left_ = 0; store(); } else { sw_start = sw_acc = 0; nlaps = 0; } }
	else if (id == Z_LAP && nlaps < 50) laps[nlaps++] = sw_now();
	else if (id == Z_ADD) { editing = true; }
	else if (id == Z_NO) editing = false;
	else if (id == Z_OK && nal < NA) { al[nal] = (Alarm){edit_h, edit_m, true, false, 0}; al[nal].next = next_of(&al[nal], time(NULL)); nal++; editing = false; store(); }
	else if (id == Z_DEL && arg < nal) { memmove(al + arg, al + arg + 1, (--nal - arg) * sizeof *al); store(); }
	else if (id == Z_ONOFF && arg < nal) { al[arg].on = !al[arg].on; al[arg].next = next_of(&al[arg], time(NULL)); store(); }
	else if (id == Z_DAILY && arg < nal) { al[arg].daily = !al[arg].daily; store(); }
}
static bool key(Win *w, Key k) {
	bool enter = k.sym == XKB_KEY_Return || k.sym == XKB_KEY_KP_Enter;
	if ((k.cp == ' ' || enter) && page < 2 && w->focus < 0) { if (page) sw_go(); else if (dur > 0) timer_go(); }
	else if ((k.cp == 't' || k.cp == 'l') && page == 1 && sw_start) action(w, Z_LAP, 0);
	else if (editing && enter) action(w, Z_OK, 0);
	else if (editing && k.sym == XKB_KEY_Escape) editing = false;
	else return false;
	wm_damage(w->r);
	return true;
}
static void closed(Win *w) { (void)w; arm_beat(0); }
const App app_horloge = {.img = "horloge", .name = "Horloge", .words = "minuteur chronometre alarme reveil temps", .icon = I_TUNE, .tile = 0xff2f6f8f,
	.w = 420, .h = 440, .min_w = 400, .min_h = 420, .draw = draw, .action = action, .key = key, .close = closed};
