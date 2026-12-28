// Ce que le son et l'ecran a distance se disent.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define SON_TRAME 480                               // 10 ms a 48 kHz, stereo 16 bits
void sound_remote(bool on);                         // son.c : un PC capable de jouer le son est la, ou n'est plus la
void distant_sound(const int16_t *s, int frames);   // distant.c : appele par le fil du son, SON_TRAME au plus
