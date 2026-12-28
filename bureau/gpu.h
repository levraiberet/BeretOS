// JPEG par la puce Intel, a travers une aide lancee a part (aide/jpeg.c). Toujours facultatif : un refus rend la main a libturbojpeg.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct { int32_t x, y, w, h, q; } GpuJob; // demande a l'aide ; reponse : int32, taille du JPEG ou -1

bool gpu_ready(int w, int h);       // lance l'aide au besoin, sans jamais attendre ; vrai quand elle peut travailler
size_t gpu_jpeg(const uint32_t *screen, int x, int y, int w, int h, int q, const uint8_t **jpeg); // 0 : a faire par le processeur
void gpu_stop(void);
