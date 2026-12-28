// Explorateur : etat partage entre la logique (app_fichiers.c) et le dessin (app_fichiers_vue.c).
#pragma once
#include "app_fichiers.h"
#include "presse_fichiers.h"

#define V_HOME "::accueil"
#define V_PC "::pc"
#define TABS 10
#define ROW 32
#define SIDE 196

enum { Z_SIDE = 1, Z_NAV, Z_CRUMB, Z_PATH, Z_SEARCH, Z_SEARCHX, Z_SORT, Z_CMD, Z_INPUT, Z_MENU, Z_ASK, Z_TAB, Z_TABX, Z_TABNEW, Z_VIEWBTN, Z_COLSEP, Z_XOK, Z_XNO, Z_XSHOW, Z_TWIST, Z_EJECT, Z_ROW = UI_DRAG | 1, Z_SIDEH = UI_DRAG | 2, Z_CRUMBH = UI_DRAG | 3, Z_TABH = UI_DRAG | 4 };
enum { C_OPEN = 1, C_OPENTAB, C_TERM, C_CUT, C_COPY, C_PASTE, C_RENAME, C_TRASH, C_DELETE, C_NEWDIR, C_NEWFILE, C_REFRESH, C_HIDDEN, C_PROPS, C_RESTORE, C_EMPTY, C_ALL_SEL, C_NONE_SEL, C_INVERT, C_EXTRACT, C_ZIP,
	C_UNDO, C_PIN, C_UNPIN, C_COPYPATH, C_LOCATION, C_DUP, M_NEW, M_SORT, M_VIEW, M_OPENWITH, M_MORE, M_GROUP, C_PREVIEW, C_DETAILS,
	C_SORT = 100, C_ASC = 110, C_DESC, C_GROUP = 112, C_VIEW = 120, C_WITH = 130 };
enum { K_NAME, K_WHERE, K_DATE, K_TYPE, K_SIZE, K_N };
enum { V_DETAILS, V_LIST, V_BIG, V_XL, V_MEDIUM, V_SMALL, V_TILES, V_CONTENT, V_N };
enum { GR_NONE, GR_NAME, GR_DATE, GR_TYPE, GR_SIZE, GR_N };
enum { P_NONE, P_PREVIEW, P_DETAILS };
typedef struct { int start, count; char label[64]; } Group;
extern Group groups[128];
extern int ngroups, groupk, pane;

typedef struct {
	char *name, *dir, *label; // dir : NULL dans le dossier affiche ; label : nom montre s'il differe
	off_t size, avail;
	time_t mtime;
	mode_t mode;
	short type;
	bool isdir, sel, link;
	bool lazy; // taille et date pas encore lues : ent_need() avant de s'en servir
	char sect; // Accueil : 0 acces rapide, 1 recents
	const char *pic;
	const char *key; // cle de tri, le temps du tri
} Ent;
typedef struct { char s[PATH_MAX]; int cur, anc; } Edit_; // champ de saisie : curseur et selection (octets)

extern Ent *ent;
extern int n_ent, cur;
extern char path[PATH_MAX], note[420];
extern bool note_bad, hidden, desc;
extern int sortk, view_mode, colw[K_N];
extern int input; // 0 rien, 1 renommer, 2 saisir le chemin, 3 chercher
extern Edit_ edit;
extern char query[128];
extern bool deep, searching; // resultats avec les sous-dossiers
extern Menu menu;
extern Ask ask;
extern bool zipped, xopen, xshow;
extern int npast, nnext, ntab, at_tab;
extern int drag; // 0 rien, 1 en attente, 2 glisser, 3 rectangle, 4 colonne
extern int drop_item, drop_side, drop_crumb, drop_tab;
extern bool drop_copy;
extern Rect band;

// Ligne du volet : depth > 0 dans l'arborescence ; kids : on peut la deplier ; eject : cle USB.
typedef struct { const char *name; char *path; const char *pic; bool pinned, gap, kids, open, eject; short depth; } Place;
#define PLACES 400
extern Place places[PLACES];
extern Rect sider;
extern int side_scroll;
extern int nplaces;

const char *tab_path(int i);
bool is_virtual(const char *p);
bool in_trash(void);
const char *title_of(const char *p);
bool ent_path(char *out, int i);
void ent_need(int i);
const char *ent_label(const Ent *e);
const char *kind_of(const Ent *e);
int nsel(void);
int first_sel(void);
bool is_cut(int i);

// vue
void vue_draw(Win *w, Rect r);
void vue_title(Win *w, Rect r);
extern Rect listr;
int item_at(Win *w, int x, int y);      // -1 : dans le vide
Rect item_rect(Win *w, int i);          // a l'ecran, defilement compris
void show_item(Win *w, int i);
int columns_of(int out[K_N], int wd[K_N], int room);
