// Partage entre les accessoires (Bloc-notes, Paint, Capture, Horloge) : images PNG et choix d'un fichier.
#pragma once
#include "app_commun.h"
#include <limits.h>

// --- acces.c : images ----------------------------------------------------------------
unsigned char *img_png(const uint32_t *px, int w, int h, int level, size_t *n);   // PNG en memoire, a rendre par free
bool img_save(const char *path, const uint32_t *px, int w, int h, int level);     // remplace le fichier d'un coup
uint32_t *img_load(const char *path, int *w, int *h);                             // PNG ou JPEG, sur fond blanc
bool write_atomic(const char *path, const void *data, size_t n);                  // fichier temporaire, fsync, rename
const char *doc_dir(const char *sous); // /data/<sous> s'il existe, sinon /data, sinon /tmp

// --- acces.c : choisir un fichier (Ouvrir, Enregistrer sous), dans la fenetre de l'application ----------
#define PICK_MAX 600
typedef struct {
	bool on, save, asked; // asked : le remplacement attend une seconde confirmation
	char dir[PATH_MAX], name[256], path[PATH_MAX + 260], same[PATH_MAX]; // path : le choix ; same : remplacable sans question
	const char *exts;     // ".png .jpg" : les fichiers montres ; NULL : tous
	char *list[PICK_MAX]; // "d..." dossiers, "f..." fichiers
	int n, sel, scroll, rows;
} Pick;
void pick_open(Pick *p, bool save, const char *start, const char *exts);
void pick_close(Pick *p);
void pick_draw(Pick *p, Rect bounds, int zone); // en dernier
int pick_action(Pick *p, int arg);              // 1 : choisi (p->path), -1 : annule, 0 : rien
int pick_key(Pick *p, Key k);
void pick_wheel(Pick *p, int d);

// --- les accessoires -------------------------------------------------------------------
void editor_flush(void);                  // a l'arret du bureau : les notes non enregistrees sont gardees
void paint_flush(void);                   // idem pour le dessin en cours
void pensebete_flush(void);
void paint_image(const uint32_t *px, int w, int h); // « Modifier dans Paint »
void capture_start(void);                 // Win+Maj+S : l'ecran fige, on choisit la zone
void horloge_init(void);                  // alarmes et minuteur retrouves au demarrage
int horloge_fd(void);
void horloge_fire(void);
// Image dans le presse-papiers (wm.c) : un PNG, remplace par la copie suivante.
void clip_set_png(unsigned char *png, size_t n, uint32_t *px, int w, int h); // prend possession des deux
const unsigned char *clip_png(size_t *n);
const uint32_t *clip_pixels(int *w, int *h);
// Image affichee a l'echelle : dst peut depasser la zone visible, seules les lignes vues sont calculees.
void img_show(const uint32_t *px, int w, int h, Rect dst, Rect view);
const uint32_t *wm_recompose(void); // l'ecran sans presentation, fenetres reduites exclues (wm.c)
