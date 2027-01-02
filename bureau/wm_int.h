// Partage entre wm.c (fenetres) et shell.c (barre, menu, panneaux). Les applications n'en ont pas besoin.
#pragma once
#include "bureau.h"
#define BAR 48     // barre des taches, collee en bas
#define SHADOW 32
#define NAPPS 20
#define NSTORE 64  // applications du Magasin montrees au plus
#define NPIN 9     // les premieres sont epinglees a la barre au premier demarrage
#define NEXT 16    // fenetres d'applications tierces
extern const App *const apps[NAPPS];
// bureaux virtuels : les fenetres des autres bureaux sont tenues pour reduites
#define NDESK 6
#define NSLOT (NAPPS + NEXT)
extern int wm_desk, wm_ndesk;
Win *wm_slot(int i);               // fenetre ouverte de la case i (0 a NSLOT - 1), ou NULL
const char *wm_id(const Win *w);   // identifiant Wayland, "" pour une application du bureau
bool wm_matches(const App *a, const Win *w);
void wm_desk_go(int d);
void wm_desk_new(void);
void wm_desk_del(int d);
void wm_desk_send(Win *w, int d);
int app_count(void);        // les integrees puis celles du Magasin
const App *app_at(int i);
void shell_wheel(int d);
extern Win *order[NAPPS + NEXT]; // du fond vers le dessus, fenetres ouvertes seulement
extern int nopen, mouse_x, mouse_y;
enum { Z_START = 1000, Z_TASK, Z_TEMP, Z_TRAY, Z_CLOCK, Z_APP, Z_REBOOT, Z_POWEROFF, Z_MODE, Z_THEME, Z_SHOT, Z_NAP,
	Z_PREV, Z_NEXT, Z_TODAY, Z_TOAST, Z_NET, Z_WIFI, Z_OUT, Z_MUTE, Z_VOL, Z_WMIN, Z_WMAX, Z_WCLOSE,
	Z_NONE, Z_SEARCHBOX, Z_DESKTOP, Z_ALL, Z_POWER, Z_ITEM, Z_SETTINGS, Z_CLEAR, Z_PREVIEW, Z_PVCLOSE, Z_SNAP, Z_DESK, Z_CLIP, Z_RECENT,
	Z_TASKVIEW, Z_ALTTAB, Z_ALTTABX, Z_TV, Z_TVX, Z_DESKSEL, Z_DESKNEW, Z_DESKDEL, Z_ACCOUNT, Z_PINPAGE, Z_LETTER, Z_LPICK, Z_FILTER, Z_FOUND, Z_ACT,
	Z_DND, Z_NOTEX, Z_TOASTX, Z_CALFOLD, Z_BRIGHT, Z_WIFITOG, Z_PWFORCE, Z_PWCANCEL };
Win *wm_top(void);
Win *wm_win(const App *a);
void wm_minimize(Win *w);
void wm_show(Win *w);
Win *wm_of(const App *a);  // sa fenetre ouverte, meme tierce
bool wm_hot(Rect *r, int *id, int *arg); // element de la barre survole
Rect wm_content(Win *w);
Win *wm_under(void);
bool wm_full(void);        // une application occupe tout l'ecran
bool wm_resizing(Win *w);
Win *wm_ext_open(const char *title, const char *id, int w, int h, bool bare, bool child, int minw, int minh, void *ext);
void wm_ext_close(Win *w);
void wm_ext_title(Win *w, const char *t);
void wm_ext_size(Win *w, int cw, int ch);
void wm_ext_drag(Win *w, int edge); // 0 : deplacer
enum { X_MAX, X_UNMAX, X_FULL, X_UNFULL, X_MIN };
void wm_ext_state(Win *w, int what);

// --- wayland.c
extern const App way_app;
void way_init(void);
pid_t way_pid(const Win *w);
int way_fd(void);
void way_handle(void);
void way_sync(void);
void way_draw_popups(void);
Rect way_opaque(const Win *w); // ecran : la partie de la fenetre que sa surface recouvre entierement
Win *way_popup_win(int x, int y);
bool way_motion(Win *w);
bool way_held(void);
void way_forget_pointer(void);
bool way_button(int b, bool down);
bool way_axis(int d, bool fine);
void way_resized(void);
void way_key(int code, bool down);
void way_mods(void);
bool way_focused(void);

enum { POP_NONE, POP_MENU, POP_QUICK, POP_CAL, POP_SNAP, POP_CLIP, POP_TASKVIEW, POP_POWER };
void shell_snap_hover(Win *w, Rect button); // souris sur Agrandir (w NULL : ailleurs)
void shell_snap_open(Win *w);               // Super+Z
void shell_motion(void);
void surface_press(int item);   // clic sur le bureau ; -1 : dans le vide
bool surface_dragging(void);
void surface_motion(void);
bool surface_release(void);     // vrai si le geste etait a lui
bool surface_focused(void);     // le clavier est au bureau
void surface_blur(void);
void surface_load(bool force);
void shell_clip_note(const char *s, size_t n);
void wm_place(Win *w, Rect r);
void shell_context(int zone, int arg, int x, int y); // zone 0 : le bureau ; -1 : la barre vide
void wm_zones_drop(int id);
bool shell_menu_open(void);  // un menu contextuel est ouvert
void shell_menu_close(void);
void shell_start(bool search); // Demarrer (ou la recherche) : ouvre, ou referme s'il est ouvert
void shell_winx(void);         // Win+X
void shell_run(void);          // Win+R
void shell_taskview(void);     // Win+Tab
void shell_taskbar_key(void);  // Win+T : le clavier sur la barre
void shell_taskbar_open(int i);// Win+1 a 9
bool shell_wants_keys(void);
bool shell_tabbing(void);
void shell_tab_key(Key k);
void shell_context_win(Win *w, int x, int y);
void wm_toggle_max(Win *w);
void wm_expect_exit(void);    // un programme va etre arrete expres : pas d'alerte
void power_ask(int what);      // 1 redemarrer, 2 arreter : demande seulement si du travail se perdrait
void wm_request_close(Win *w); // comme le bouton fermer : l'application peut demander avant
void wm_show_desktop(void);
uint32_t *wm_thumb(Win *w, int maxw, int maxh, int *tw, int *th); // sa miniature, a rendre par free
Win *wm_last_min(void);    // la derniere reduite, si elle l'est encore
void shell_hover(int id, int arg);  // le survol a change (id 0 : rien dans la barre)
void shell_preview_drop(void);      // cache l'apercu de la barre
void shell_forget(const Win *w);    // fenetre fermee : ses miniatures partent
bool dialog_animate(void);          // barre de progression sans fin
void wm_mesure(void);      // Super+Maj+M : temps d'une image, dans un fichier
Win *wm_free_open(const App *model, const char *title, const char *img, int w, int h); // fenetre fixe sans application
extern int pop;
void shell_open(int which); // POP_NONE ferme
bool shell_hit(int x, int y);
bool shell_action(int id, int arg);
void shell_key(Key k);
void shell_tab(int step);   // Alt+Tab
bool shell_tab_done(void);  // Alt relache
void shell_prepare(void);   // fond et verre a jour avant de dessiner
void shell_wall(void);
Rect shell_task_rect(const Win *w); // sa case dans la barre
bool wm_animate(void);      // avance les animations des fenetres
void shell_draw(void);
void shell_tick(void);
void shell_bar_damage(void);
void shell_volume(int step);   // touches du clavier ; 0 : couper
