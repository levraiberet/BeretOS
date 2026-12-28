// Partage entre les applications : boite a outils « Windows 11 » (menus, dialogues, controles).
//
// MENU (dessine par-dessus tout, peut depasser la fenetre, ne sort jamais de l'ecran, clavier complet)
//   menu_open(&m, x, y) ; menu_add(&m, "Libelle", cmd, actif) ; menu_add(&m, NULL, 0, false) = separateur
//   sur la derniere entree : menu_icon(&m, I_x), menu_keys(&m, "Ctrl+X"), menu_check(&m, coche), menu_select(&m, choisi)
//   menu_sub(&m, "Libelle", actif) ... menu_end(&m) : sous-menu ; menu_top(&m, I_x, "Bulle", cmd, actif) : rangee d'icones
//   Sans rien demander : icone et raccourci selon le libelle (Copier, Renommer...), et Couper + Copier +
//   Les sous-menus s'ouvrent apres 200 ms et tolerent le trajet en diagonale.
//   Renommer ou corbeille montent dans la rangee d'icones. menu_draw en dernier dans draw(), menu_pick, menu_key.
// DIALOGUE dans la fenetre : ask_open/draw/pick/key. Fenetre a part : dialog_open (bureau.h).
// CONTROLES (id/arg = zone cliquable, rendent souvent leur largeur) : ui_button, ui_button_r, ui_icon_button,
//   ui_field (bureau.h) ; ui_check, ui_radio, ui_switch, ui_slider, ui_combo, ui_tabs, ui_segment,
//   ui_progress, ui_scroll (bureau.h : barre fine, s'elargit au survol, se tire), ui_tip, ui_focus_ring.
#pragma once
#include "wm_int.h"

static inline int held_mods(void) { // modificateurs enfonces au moment d'un clic
	uint32_t d, l, k, g;
	plat_mods(&d, &l, &k, &g);
	return (d & 1 ? M_SHIFT : 0) | (d & 4 ? M_CTRL : 0) | (d & 8 ? M_ALT : 0);
}
static inline uint32_t lower_sym(uint32_t s) { return s >= 'A' && s <= 'Z' ? s + 32 : s; }

#define MENU_MAX 48
enum { MI_CHECK = 1, MI_SEL = 2, MI_SUB = 4, MI_TOP = 8 };
typedef struct { const char *label, *keys; int cmd; short icon; uint8_t flags, parent; bool en; } MenuItem; // icon : I_x + 1 ; parent : indice + 1
typedef struct { bool on; int x, y, n, hi; int open, level, hover, minw, lift; MenuItem it[MENU_MAX]; } Menu;
void menu_open(Menu *m, int x, int y);
void menu_add(Menu *m, const char *label, int cmd, bool enabled); // label NULL : separateur
void menu_icon(Menu *m, enum Icon i);
void menu_keys(Menu *m, const char *keys);
void menu_check(Menu *m, bool checked);
void menu_select(Menu *m, bool chosen); // trait devant le choix en cours (liste deroulante)
void menu_sub(Menu *m, const char *label, bool enabled);
void menu_end(Menu *m);
void menu_top(Menu *m, enum Icon i, const char *tip, int cmd, bool enabled);
void menu_draw(Menu *m, Rect bounds, int zone); // en dernier : couvre le reste
int menu_pick(Menu *m, int arg);                // commande choisie ou 0 ; referme (sauf sous-menu, grise)
int menu_key(Menu *m, Key k);                   // commande, -1 : touche absorbee, 0 : menu ferme

enum { A_NONE = -1, A_CANCEL, A_OK, A_ALT };
typedef struct { bool on, danger, kbd; int kind, hi; char title[96], body[400]; const char *ok, *alt; } Ask;
void ask_open(Ask *a, int kind, const char *title, const char *body, const char *ok, bool danger);
void ask_draw(Ask *a, Rect bounds, int zone); // en dernier
int ask_pick(Ask *a, int arg);                // A_*, referme sauf A_NONE
int ask_key(Ask *a, Key k);                   // A_*

// --- saisie (ui.c) : ui_field montre, field_key edite (curseur, selection, Ctrl+A/C/X/V/Z, menu) ---
void ui_field_select(const char *s, int end);  // choisit le debut (end < 0 : tout), a la prochaine frappe remplace
bool ui_field_selection(const char *s);
void ui_field_forget(void);
bool ui_field_at(const Win *w, Rect r, int id, int arg);              // wm.c : la zone est un champ
void ui_field_down(const Win *w, Rect r, int id, int arg, int x, bool shift);
void ui_field_drag(int x);
void ui_field_menu(const Win *w, Rect r, int id, int arg, int x, int y); // clic droit
bool ui_field_menu_pick(int arg, Key *k);      // la touche a envoyer a application
bool ui_field_menu_key(Key *k);
#define UI_FIELDMENU 0x3fff0003

// --- controles (ui.c) ------------------------------------------------------------------------
#define UI_DRAG 0x40000000 // zone qui laisse la souris a app->mouse (curseur que l'on tire)
void ui_button_r(Rect r, const char *label, int style, bool enabled, int id, int arg); // largeur imposee
int ui_check(int x, int y, const char *label, bool on, bool enabled, int id, int arg);  // hauteur 32
int ui_radio(int x, int y, const char *label, bool on, bool enabled, int id, int arg);
int ui_switch(int x, int y, const char *label, bool on, bool enabled, int id, int arg); // label NULL : sans texte
void ui_slider(Rect r, int pct, bool enabled, int id, int arg); // dans app->mouse : ui_slider_at(r, x)
int ui_slider_at(Rect r, int x);
void ui_combo(Rect r, const char *value, bool enabled, int id, int arg); // liste : ui_combo_open + menu_add + menu_select
void ui_combo_open(Menu *m, Rect r);
int ui_tabs(int x, int y, const char *const *labels, int n, int cur, int id); // hauteur 36
void ui_progress(Rect r, int pct); // DIALOG_BUSY : segment fixe
void ui_tip(Rect anchor, const char *text); // info-bulle apres une demi-seconde
void ui_focus_ring(Rect r);
int ui_wrap(Rect r, int font, int size, int line, Color c, const char *s); // coupe en lignes ; c = 0 : mesure ; rend la hauteur
void ui_scroll_flush(Win *w);      // wm.c : la barre de defilement par-dessus le contenu
#define UI_SCROLL 0x3fff0001       // zones de la barre de defilement (wm.c)
#define UI_PAGE 0x3fff0002
void ui_demo(void);                // tous les controles, pour l'essai (commande « controles »)

// --- par-dessus tout (app_commun.c), pour wm.c -------------------------------------------------
void ui_over_draw(void);           // menu et info-bulle
bool ui_over_tick(void);           // redessine ce qui a change ; vrai tant qu'il reste a faire
void ui_redraw(Rect r);            // a redessiner a l'image suivante
void ui_over_show(Menu *m, int zone, Win *owner); // un menu qu'aucune application ne dessine
int ui_over_timeout(void);         // main.c : millisecondes avant le prochain changement, ou -1
bool ui_menu_active(void);
bool ui_menu_hit(int x, int y);
Win *ui_menu_owner(void);          // NULL : la barre ou le bureau
void ui_menu_dismiss(void);
void ui_tip_dismiss(void);
void ui_forget(const Win *w);      // fenetre fermee ou reduite
Win *wm_drawing(void);             // wm.c : la fenetre en cours de dessin
bool wm_scrolling(const Win *w);   // wm.c : sa barre de defilement est tiree

void viewer_open(const char *path);
void terminal_open_at(const char *dir); // nouvel onglet dans ce dossier
void terminal_lance(const char *const argv[]); // nouvel onglet pour ce programme (argv fini par NULL) ; reste ouvert apres sa fin
