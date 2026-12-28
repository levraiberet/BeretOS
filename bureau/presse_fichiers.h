// Presse-papiers de fichiers, commun a l'Explorateur, au bureau et aux applications Wayland.
// Il vaut tant que rien d'autre n'a ete copie (clip_serial) ; le texte du presse-papiers donne les chemins.
#pragma once
#include <stdbool.h>
#include <stddef.h>

void presse_poser(char *const *paths, int n, bool cut); // Copier ou Couper
int presse_liste(char *const **paths, bool *cut);       // 0 : le presse-papiers ne tient pas de fichiers
void presse_vider(void);                                // apres un collage de « Couper »
bool presse_coupe(const char *path);                    // a montrer estompe
bool presse_coller(const char *dest);                   // lance la copie ou le deplacement ; faux : rien a faire

// Cote Wayland (wayland.c) : types proposes, donnee d'un type (NULL : texte ordinaire), reception d'une application.
extern const char *const presse_mimes[];                // NULL a la fin
char *presse_donnee(const char *mime, size_t *n);       // a liberer
const char *presse_choix(char *const *offered, int n);  // le type de fichiers a lire chez une application, ou NULL
void presse_recevoir(const char *mime, const char *data, size_t n);
