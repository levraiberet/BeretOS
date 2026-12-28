// Partage entre les morceaux de l'habillage : shell.c (panneaux, bureau, menus, actions), barre.c (barre des taches,
// apercus, Alt+Tab, vue des taches), demarrer.c (menu Demarrer et recherche), panneaux.c (reglages rapides,
// calendrier, notifications).
#pragma once
#include "app_commun.h"
#include "app_parametres.h"
#include <xkbcommon/xkbcommon-keysyms.h>

// --- shell.c
extern int sel;                 // element choisi au clavier dans le panneau ouvert
extern Menu ctx;                // menu contextuel, pose par-dessus tout
void panel(Rect r, int rad, int spread);
void pop_damage(void);
Rect pop_rect(void);
void chosen(Rect r, int rad, bool selected, bool hover);
void app_pic(const App *a, int cx, int cy, int size); // tailles 16 et 24 comprises
void close_mark(Rect r, bool hover);                  // la croix rouge des apercus
void wall_mini(Rect r);
void ctx_begin(int x, int y);   // puis menu_add, puis ctx_show
void ctx_show(void);
enum { M_OPEN = 1, M_MIN, M_MAX, M_CLOSE, M_TERM, M_FILES, M_SETTINGS, M_MONITOR, M_SHOT, M_THEME, M_DESKTOP,
	M_DOPEN, M_NEWDIR, M_TRASH, M_REFRESH, M_DISPLAY, M_STORE, M_JOURNAL, M_NET, M_SEARCH, M_RUN, M_NAP, M_REBOOT, M_OFF, M_PERSO, M_APPS, M_VIEW0, M_SORT0 = M_VIEW0 + 3, M_SHOWICONS = M_SORT0 + 4, M_PASTE, M_PASTE_IN, M_CUT, M_COPY, M_RENAME, M_DEL, M_EMPTY, M_NEWTXT, M_PROPS,
	M_PIN_START, M_PIN_BAR, M_PIN_TOP, M_TASKVIEW, M_CLOSEALL, M_SNAP_L, M_SNAP_R, M_NEWDESK, M_LOCATE, M_DND,
	M_DESK0 = 100, M_PATH0 = 120 };
extern Win *ctx_win;            // ce que vise le menu contextuel
extern const App *ctx_app;
extern char ctx_paths[8][1024];

// --- epingles : Demarrer et barre des taches, gardees dans /data/beretos/epingles
enum { PIN_START, PIN_BAR };
#define MAXPIN 72
bool pinned(int list, const App *a);
void pin_toggle(int list, const App *a);
void pin_first(int list, const App *a);
int pin_apps(int list, const App **out);

// --- barre.c
#define TASKW 8
typedef struct { const App *app; Win *win[TASKW]; int n; bool pin; Rect r; } Task;
void bar_draw(void);
int bar_start_x(void); // Win+X s'ouvre au-dessus du bouton Demarrer
void bar_tip(void);
void preview_draw(void);
void tab_draw(void);
void view_draw(void);
bool bar_hit(int x, int y);
void bar_hover(int id, int arg);
bool bar_action(int id, int arg);
void bar_context(int id, int arg, int x);
void bar_forget(const Win *w);
bool bar_animate(void);
void bar_key(Key k);
bool bar_focused(void);
void bar_unfocus(void);
void view_open(void);
void view_close(void);
void view_key(Key k);
void view_context(int arg, int x, int y);
void view_refresh(void);

// --- demarrer.c
void start_reset(bool search);
#define BAR_FIELD (W >= 1600) // la barre a la place d'un champ de recherche, et pas d'un simple bouton
bool start_in_bar(void); // la saisie va dans le champ de la barre
bool start_to_bar(void);
void start_bar_field(Rect r);
bool start_searching(void);
Rect start_rect(void);
void start_draw(Rect m);
bool start_action(int id, int arg);
void start_key(Key k);
void start_wheel(int d);
void start_context(int id, int arg, int x, int y);
bool start_escape(void); // vrai si Echap a seulement referme une partie

// --- panneaux.c
Rect quick_rect(void);
Rect cal_rect(void);
void quick_draw(Rect m);
void cal_draw(Rect m);
void cal_reset(void);
bool quick_action(int id, int arg);
void quick_key(Key k);
void cal_key(Key k);
void quick_reset(void);
void toasts_draw(void);
bool toasts_hit(int x, int y);
bool toasts_animate(void);
void toasts_tick(void);
void toasts_hover(int id, int arg);
void volume_draw(void);
void volume_tick(void);
bool panels_action(int id, int arg);
int notes_unseen(void);
bool notes_dnd(void);

// --- surface.c : les icones du bureau
void surface_draw(void);   // avec le fond
void surface_over(void);   // ce que l'on tire, au-dessus de tout
void surface_zones(void);
void surface_hover(int item);
void surface_context(int item, int x, int y); // -1 : le fond
bool surface_command(int cmd);
void surface_key(Key k);
