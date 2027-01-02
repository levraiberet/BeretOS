// Parametres : ce que le cadre (app_systeme.c) et les pages se partagent. Une page = des cartes empilees.
#pragma once
#include "app_commun.h"

enum { PG_SYSTEME, PG_APPAREILS, PG_RESEAU, PG_PERSO, PG_APPLIS, PG_COMPTES, PG_HEURE, PG_SECU, PG_MAJ, // le volet de gauche
	PG_ECRAN, PG_SON, PG_ALIM, PG_STOCKAGE, PG_MULTI, PG_APROPOS, PG_WIFI, PG_ETHERNET, PG_INSTALLEES, PG_COUNT };
#define PG_TOP (PG_MAJ + 1)

// actions des zones : le cadre, puis les pages
enum { ZP_NAV = 1, ZP_GO, ZP_SEARCH, ZP_RESULT, ZP_OPEN, // cadre : page, sous-page, recherche, resultat, ligne depliable
	ZP_THEME = 20, ZP_KBD, ZP_MODE, ZP_VEILLE, ZP_ETEINDRE, ZP_MUTE, ZP_OUT, ZP_PAUSE, ZP_COPIER, ZP_REBOOT, ZP_OFF_,
	ZP_MAJ, ZP_RETOUR, ZP_VERIFIER, ZP_APPMAJ, ZP_HEURE, ZP_RECENTS, ZP_DOSSIER, ZP_LANCE, ZP_UNINSTALL, ZP_WIFI_TOGGLE, ZP_NOM, ZP_NOM_OK, ZP_VOYANT, ZP_DROITS, ZP_DROIT,
	ZP_WIFI = 100 }; // app_reseau.c : 100 et plus

typedef struct { Win *w; Rect view; int x, wd, y; } Page; // colonne des cartes ; y avance a chaque carte

// Une carte : icone, titre, sous-titre. Renvoie le rectangle de la carte ; les commandes se posent a droite.
// id : la carte entiere est cliquable. chevron : 0 rien, 1 ouvre une page (>), 2 se deplie (v), 3 depliee (^)
Rect p_card(Page *p, int icon, const char *title, const char *sub, int id, int arg, int chevron);
Rect p_sub(Page *p, const char *label, const char *value); // ligne attachee sous la carte precedente
void p_value(Rect card, const char *value);
void p_title(Page *p, const char *s);                      // intertitre
void p_note(Page *p, const char *s);                       // texte libre discret
void p_toggle(Rect card, bool on, int id, int arg);        // interrupteur Activé / Désactivé
int p_button(Rect card, int right, const char *label, int style, bool enabled, int id, int arg); // renvoie la place prise
void p_segment(Rect card, const char *const *labels, int n, int cur, int id);
bool p_shown(const Page *p, Rect r);                       // dans la partie visible
bool p_zone(const Page *p, Rect r, int id, int arg);       // zone limitee a la partie visible
bool p_open(int row);                                      // la ligne depliable est ouverte
void p_go(int page);                                       // changer de page (depuis une action)
void params_page(int page);                                // ouvrir Parametres sur cette page
void params_redraw(void);

// pages (app_parametres_pages.c, app_parametres_applis.c, app_reseau.c)
void pages_draw(Page *p, int page);
void pages_enter(int page);
void pages_action(Win *w, int id, int arg);
void pages_tick(int page);
bool pages_key(int page, Key k);
void applis_draw(Page *p);
void applis_enter(void);
void applis_action(int id, int arg);
void applis_close(void);
void applis_tick(void);
void son_mouse(int x, int y, int what);
void reseau_draw(Page *p);
void reseau_enter(void);
void reseau_leave(void);
void reseau_action(int id, int arg);
bool reseau_key(Key k);
const char *reseau_nom(void); // reseau Wi-Fi en cours, ou NULL
