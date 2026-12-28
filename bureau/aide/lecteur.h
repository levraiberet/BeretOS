// Ce que le bureau et l'aide de lecture (aide/lecteur.c) se disent, sur une socket a messages.
#pragma once
#include <stdint.h>

#define LEC_W 1920
#define LEC_H 1080
#define LEC_IMAGE ((size_t)LEC_W * LEC_H * 4) // memoire partagee : deux images de cette taille

// bureau -> aide
enum { L_PAUSE = 1, // a : 1 pause, 0 lecture
	L_SEEK,     // t : position en ms
	L_VOL,      // a : 0 a 100
	L_BOX,      // a x b : place disponible pour l'image
	L_ACK };    // a : image rendue a l'aide
// aide -> bureau
enum { E_INFO = 1, // t : duree en ms, c : E_VIDEO | E_AUDIO | E_PUCE | E_MUET, s : titre
	E_FRAME,       // a : image (0 ou 1), b x c : taille
	E_POS,         // t : position en ms, a : en pause
	E_END,         // fin du fichier
	E_ERR };       // s : ce qui ne va pas
enum { E_VIDEO = 1, E_AUDIO = 2, E_PUCE = 4, E_MUET = 8 };

typedef struct { int32_t type, a, b, c; int64_t t; char s[128]; } LecMsg;
