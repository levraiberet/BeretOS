// Images du GPU lues par le bureau (voir dmabuf.c).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <wayland-server.h>
typedef struct { const uint8_t *p; int w, h, stride; bool alpha; } Img;
bool dma_begin(struct wl_resource *buffer, Img *out); // faux si ce n'est pas une image du GPU
void dma_end(struct wl_resource *buffer);
void dma_init(struct wl_display *dpy); // n'annonce rien si la puce est absente
