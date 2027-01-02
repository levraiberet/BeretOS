// Le bureau en bibliotheque (beretos.h) : remplace main, plat, wayland, son, gel, job et distant. Tout le reste est le meme code.
#include "beretos.h"
#include "../app_commun.h"
#include "../acces.h"
#include "../gel.h"
#include <xkbcommon/xkbcommon-keysyms.h>

// --- temps : celui du jeu, jamais celui de la machine ------------------------------------
static double temps, suivante;
double now(void) { return temps; }

// --- ecran ---------------------------------------------------------------------------
int W = 1280, H = 720;
uint32_t *screen_px;
static Rect sale;
static bool change;
static int forme;
void plat_present(const Rect *d, int n) { for (int i = 0; i < n; i++) sale = empty(sale) ? d[i] : unite(sale, d[i]); change |= n > 0; }
bool plat_ready(void) { return true; }
bool plat_live(void) { return true; }
bool plat_screen(void) { return true; }
void plat_cursor(int k) { forme = k; }
void plat_cursor_image(const uint32_t *px, int w, int h, int hx, int hy) { (void)px; (void)w; (void)h; (void)hx; (void)hy; }
void plat_cursor_move(int x, int y) { (void)x; (void)y; }
void plat_power(bool on) { (void)on; }

// --- clavier : deux dispositions, sans fichier ni bibliotheque ------------------------------
static int disposition, tenus, morte, repete;
static bool verr_maj;
static double repete_a;
// codes evdev 2 a 13, 16 a 27, 30 a 41, 43, 44 a 53 et 86 ; trois niveaux : seul, Maj, AltGr (0 : rien)
static const struct { uint8_t code; uint16_t fr[3], us[2]; } touches[] = {
	{41, {0xb2}, {'`', '~'}}, {2, {'&', '1'}, {'1', '!'}}, {3, {0xe9, '2', '~'}, {'2', '@'}}, {4, {'"', '3', '#'}, {'3', '#'}}, {5, {'\'', '4', '{'}, {'4', '$'}},
	{6, {'(', '5', '['}, {'5', '%'}}, {7, {'-', '6', '|'}, {'6', '^'}}, {8, {0xe8, '7', '`'}, {'7', '&'}}, {9, {'_', '8', '\\'}, {'8', '*'}}, {10, {0xe7, '9', '^'}, {'9', '('}},
	{11, {0xe0, '0', '@'}, {'0', ')'}}, {12, {')', 0xb0, ']'}, {'-', '_'}}, {13, {'=', '+', '}'}, {'=', '+'}},
	{16, {'a', 'A'}, {'q', 'Q'}}, {17, {'z', 'Z'}, {'w', 'W'}}, {18, {'e', 'E', 0x20ac}, {'e', 'E'}}, {19, {'r', 'R'}, {'r', 'R'}}, {20, {'t', 'T'}, {'t', 'T'}},
	{21, {'y', 'Y'}, {'y', 'Y'}}, {22, {'u', 'U'}, {'u', 'U'}}, {23, {'i', 'I'}, {'i', 'I'}}, {24, {'o', 'O'}, {'o', 'O'}}, {25, {'p', 'P'}, {'p', 'P'}},
	{26, {1, 2}, {'[', '{'}}, {27, {'$', 0xa3, 0xa4}, {']', '}'}},
	{30, {'q', 'Q'}, {'a', 'A'}}, {31, {'s', 'S'}, {'s', 'S'}}, {32, {'d', 'D'}, {'d', 'D'}}, {33, {'f', 'F'}, {'f', 'F'}}, {34, {'g', 'G'}, {'g', 'G'}},
	{35, {'h', 'H'}, {'h', 'H'}}, {36, {'j', 'J'}, {'j', 'J'}}, {37, {'k', 'K'}, {'k', 'K'}}, {38, {'l', 'L'}, {'l', 'L'}}, {39, {'m', 'M'}, {';', ':'}},
	{40, {0xf9, '%'}, {'\'', '"'}}, {43, {'*', 0xb5}, {'\\', '|'}}, {86, {'<', '>'}, {'<', '>'}},
	{44, {'w', 'W'}, {'z', 'Z'}}, {45, {'x', 'X'}, {'x', 'X'}}, {46, {'c', 'C'}, {'c', 'C'}}, {47, {'v', 'V'}, {'v', 'V'}}, {48, {'b', 'B'}, {'b', 'B'}},
	{49, {'n', 'N'}, {'n', 'N'}}, {50, {',', '?'}, {'m', 'M'}}, {51, {';', '.'}, {',', '<'}}, {52, {':', '/'}, {'.', '>'}}, {53, {'!', 0xa7}, {'/', '?'}},
	{57, {' ', ' ', ' '}, {' ', ' '}}, {55, {'*', '*'}, {'*', '*'}}, {74, {'-', '-'}, {'-', '-'}}, {78, {'+', '+'}, {'+', '+'}}, {98, {'/', '/'}, {'/', '/'}}, {83, {'.', '.'}, {'.', '.'}},
	{71, {'7', '7'}, {'7', '7'}}, {72, {'8', '8'}, {'8', '8'}}, {73, {'9', '9'}, {'9', '9'}}, {75, {'4', '4'}, {'4', '4'}}, {76, {'5', '5'}, {'5', '5'}}, {77, {'6', '6'}, {'6', '6'}},
	{79, {'1', '1'}, {'1', '1'}}, {80, {'2', '2'}, {'2', '2'}}, {81, {'3', '3'}, {'3', '3'}}, {82, {'0', '0'}, {'0', '0'}}};
static const struct { uint8_t code; uint16_t cp; uint32_t sym; } speciales[] = {
	{1, 27, XKB_KEY_Escape}, {14, 8, XKB_KEY_BackSpace}, {15, 9, XKB_KEY_Tab}, {28, 13, XKB_KEY_Return}, {96, 13, XKB_KEY_KP_Enter}, {111, 127, XKB_KEY_Delete},
	{102, 0, XKB_KEY_Home}, {103, 0, XKB_KEY_Up}, {104, 0, XKB_KEY_Page_Up}, {105, 0, XKB_KEY_Left}, {106, 0, XKB_KEY_Right}, {107, 0, XKB_KEY_End},
	{108, 0, XKB_KEY_Down}, {109, 0, XKB_KEY_Page_Down}, {110, 0, XKB_KEY_Insert}, {99, 0, XKB_KEY_Print}, {127, 0, XKB_KEY_Menu},
	{42, 0, XKB_KEY_Shift_L}, {54, 0, XKB_KEY_Shift_R}, {29, 0, XKB_KEY_Control_L}, {97, 0, XKB_KEY_Control_R}, {56, 0, XKB_KEY_Alt_L}, {100, 0, XKB_KEY_ISO_Level3_Shift},
	{125, 0, XKB_KEY_Super_L}, {126, 0, XKB_KEY_Super_R}, {58, 0, XKB_KEY_Caps_Lock}};
enum { ALTGR = 1 << 16 };
static int modif(int code) { return code == 42 || code == 54 ? M_SHIFT : code == 29 || code == 97 ? M_CTRL : code == 56 ? M_ALT : code == 125 || code == 126 ? M_SUPER : code == 100 ? ALTGR : 0; }
static uint32_t symbole(uint32_t c) { return c < 0x100 ? c : 0x01000000 | c; }
static Key traduire(int code) {
	Key k = {.code = code, .mods = tenus & ~ALTGR};
	for (size_t i = 0; i < sizeof speciales / sizeof *speciales; i++) if (speciales[i].code == code) { k.sym = speciales[i].sym; k.cp = speciales[i].cp; return k; }
	if (code >= 59 && code <= 68) { k.sym = XKB_KEY_F1 + code - 59; return k; }
	if (code == 87 || code == 88) { k.sym = XKB_KEY_F11 + code - 87; return k; }
	for (size_t i = 0; i < sizeof touches / sizeof *touches; i++) {
		if (touches[i].code != code) continue;
		const uint16_t *t = disposition ? touches[i].us : touches[i].fr;
		int niv = tenus & ALTGR && !disposition ? 2 : (tenus & M_SHIFT) != 0;
		if (verr_maj && niv < 2 && t[0] >= 'a' && t[0] <= 'z') niv ^= 1;
		if (t[niv] == 1 || t[niv] == 2) { if (!disposition && code == 26) { k.sym = t[niv] == 1 ? XKB_KEY_dead_circumflex : XKB_KEY_dead_diaeresis; return k; } }
		k.cp = t[niv];
		k.sym = k.cp ? symbole(k.cp) : 0;
		if (k.cp && tenus & M_CTRL) k.cp = k.cp >= 'a' && k.cp <= 'z' ? k.cp - 96 : k.cp; // comme xkb
		return k;
	}
	return k;
}
static uint32_t accent(int m, uint32_t c) {
	static const char de[] = "aeiouAEIOU ";
	static const uint8_t cir[] = {0xe2, 0xea, 0xee, 0xf4, 0xfb, 0xc2, 0xca, 0xce, 0xd4, 0xdb, '^'}, tre[] = {0xe4, 0xeb, 0xef, 0xf6, 0xfc, 0xc4, 0xcb, 0xcf, 0xd6, 0xdc, 0xa8};
	const char *p = c && c < 128 ? strchr(de, (int)c) : NULL;
	return p ? (m == XKB_KEY_dead_circumflex ? cir : tre)[p - de] : c;
}
static void enfoncer(int code) {
	Key k = traduire(code);
	if (k.sym == XKB_KEY_dead_circumflex || k.sym == XKB_KEY_dead_diaeresis) { morte = k.sym; return; }
	if (morte && k.cp) { k.cp = accent(morte, k.cp); k.sym = symbole(k.cp); morte = 0; }
	if (k.sym) wm_key(k, true);
}
void plat_key_code(int code, bool bas) {
	int m = modif(code);
	if (bas) {
		enfoncer(code);
		tenus |= m;
		if (code == 58) verr_maj = !verr_maj;
		if (!m && code != 58) { repete = code; repete_a = temps + 0.4; }
	} else {
		if (code == repete) repete = 0;
		tenus &= ~m;
		Key k = traduire(code);
		k.cp = 0;
		if (k.sym) wm_key(k, false);
	}
}
void plat_mods(uint32_t *d, uint32_t *l, uint32_t *k, uint32_t *g) {
	*d = (tenus & M_SHIFT ? 1 : 0) | (tenus & M_CTRL ? 4 : 0) | (tenus & M_ALT ? 8 : 0) | (tenus & M_SUPER ? 64 : 0);
	*l = 0; *k = verr_maj ? 2 : 0; *g = disposition;
}
void plat_layout(int i) { disposition = i; }

// --- commandes : rien n'est lance, le jeu repond ------------------------------------------------
static BeretosCommand commande;
static void *commande_arg;
void job_run(const char *const argv[], void (*done)(char *, int, int), int arg) {
	char l[1024];
	size_t n = 0;
	l[0] = 0;
	for (int i = 0; argv[i] && n < sizeof l; i++) n += snprintf(l + n, sizeof l - n, "%s%s", i ? " " : "", argv[i]);
	const char *r = commande ? commande(l, commande_arg) : NULL;
	char vide[] = "", *s = r ? strdup(r) : NULL;
	if (done) done(s ? s : vide, r ? 0 : 127, arg);
	free(s);
}
void job_call(void (*fn)(void), void (*done)(char *, int, int), int arg) { (void)fn; char vide[] = ""; if (done) done(vide, 127, arg); }

// --- absents ici : applications Linux, son, mise en pause, acces a distance ------------------------
bool gel_on;
int gel_group(pid_t p) { (void)p; return -1; }
bool gel_frozen(int g) { (void)g; return false; }
bool gel_hidden(const Win *w) { return w->min; }
void gel_wake(const Win *w) { (void)w; }
void gel_wake_pid(pid_t p) { (void)p; }
static void rien(Win *w, Rect r) { (void)w; (void)r; }
const App way_app = {.name = "", .draw = rien};
pid_t way_pid(const Win *w) { (void)w; return 0; }
int way_group(const Win *w) { (void)w; return -1; }
void way_draw_popups(void) {}
Rect way_opaque(const Win *w) { (void)w; return rect(0, 0, 0, 0); }
Win *way_popup_win(int x, int y) { (void)x; (void)y; return NULL; }
bool way_motion(Win *w) { (void)w; return false; }
bool way_held(void) { return false; }
void way_forget_pointer(void) {}
bool way_button(int b, bool d) { (void)b; (void)d; return false; }
bool way_axis(int d, bool f) { (void)d; (void)f; return false; }
void way_resized(void) {}
void way_key(int c, bool d) { (void)c; (void)d; }
void way_mods(void) {}
bool way_focused(void) { return false; }
int sound_volume = 50, sound_want = -1;
bool sound_mute;
void sound_scan(void) {}
bool sound_on(void) { return false; }
const char *sound_name(void) { return ""; }
void sound_set(int p, bool m) { sound_volume = iclamp(p, 0, 100); sound_mute = m; }
void sound_next(void) {}
bool distant_on(void) { return false; }
void distant_damage(const Rect *d, int n) { (void)d; (void)n; }

static void absente(Win *w, Rect r) { (void)w; text(r, CENTER, F_REG, 15, T.dim, "Pas encore disponible dans cette version."); }
#define ABSENTE(v, nom, ic, image) const App v = {.name = nom, .words = "", .icon = ic, .w = 520, .h = 260, .min_w = 320, .min_h = 160, .draw = absente, .img = image}
ABSENTE(app_terminal, "Terminal", I_VIM, "terminal");
ABSENTE(app_lecteur, "Lecteur multimédia", I_SOUND, "lecteur");
void terminal_run(const char *c) { (void)c; wm_launch(&app_terminal); }
void terminal_open_at(const char *d) { (void)d; wm_launch(&app_terminal); }
void terminal_lance(const char *const a[]) { (void)a; wm_launch(&app_terminal); }
bool lecteur_type(const char *n) { (void)n; return false; }
void lecteur_open(const char *p) { (void)p; }
void gfx_secours_absent(void) {}

// --- reglages ------------------------------------------------------------------------------
int sleep_min;
bool kbd_us, want_nap;
char compte[32] = "Administrateur";
void config_save(void) {}

// --- l'interface de beretos.h -----------------------------------------------------------------
static bool taille(int w, int h) {
	uint32_t *p = w < 1024 || h < 600 || w > 3840 || h > 2400 ? NULL : calloc((size_t)w * h, 4);
	if (!p) return false;
	free(screen_px);
	screen_px = p; W = w; H = h;
	return true;
}
int beretos_open(int w, int h) {
	if (screen_px || !taille(w, h)) return 0;
	theme_set(false);
	if (!gfx_init(getenv("BUREAU_DATA") ?: "/usr/share/beretos")) { free(screen_px); screen_px = NULL; return 0; }
	sys_sample();
	wm_init();
	horloge_init();
	suivante = temps + 0.5;
	return 1;
}
void beretos_close(void) { editor_flush(); paint_flush(); pensebete_flush(); free(screen_px); screen_px = NULL; }
int beretos_resize(int w, int h) { if (!screen_px || !taille(w, h)) return 0; wm_resized(); return 1; }
int beretos_tick(double s) {
	if (!screen_px) return 0;
	if (s > 0) temps += s;
	change = false; sale = rect(0, 0, 0, 0);
	if (repete && temps >= repete_a) { repete_a = temps + 0.033; enfoncer(repete); }
	if (temps >= suivante) { sys_sample(); wm_tick(); suivante = temps + 2; }
	wm_frame();
	sale = intersect(sale, rect(0, 0, W, H)); // l'ecran ignore l'opacite, pas une texture de jeu
	for (int y = sale.y; y < sale.y + sale.h; y++) for (uint32_t *p = screen_px + (size_t)y * W + sale.x, *e = p + sale.w; p < e; p++) *p |= 0xff000000;
	return change;
}
const uint32_t *beretos_pixels(void) { return screen_px; }
void beretos_dirty(int *x, int *y, int *w, int *h) { *x = sale.x; *y = sale.y; *w = sale.w; *h = sale.h; }
void beretos_mouse(int x, int y) { if (screen_px) wm_motion(iclamp(x, 0, W - 1), iclamp(y, 0, H - 1)); }
void beretos_button(int b, int bas) { if (screen_px && b >= 0 && b < 3) wm_button(b, bas); }
void beretos_wheel(int d) { if (screen_px) wm_wheel(d); }
void beretos_key(int code, int bas) { if (screen_px && code > 0 && code < 256) plat_key_code(code, bas); }
void beretos_text(uint32_t c) { if (screen_px && c >= 32) { wm_key((Key){.sym = symbole(c), .cp = c}, true); wm_key((Key){.sym = symbole(c)}, false); } }
void beretos_layout(int l) { kbd_us = l == 1; plat_layout(kbd_us); }
int beretos_cursor(void) { return forme; }
void beretos_launch(const char *a) { if (screen_px) for (int i = 0; i < NAPPS; i++) if (apps[i]->img && !strcmp(apps[i]->img, a)) wm_launch(apps[i]); }
void beretos_on_command(BeretosCommand f, void *u) { commande = f; commande_arg = u; }
