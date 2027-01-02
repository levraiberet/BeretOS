// Client des bancs : une fenetre Wayland qui envoie une image entiere a chaque rappel. "video" : plein ecran opaque ;
// "fenetre" : 1280 x 800, ARGB avec une zone opaque (comme Firefox).
#define _GNU_SOURCE
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include "xdg-shell-c.h"

static struct wl_compositor *comp;
static struct wl_shm *shm;
static struct xdg_wm_base *wm;
static struct wl_surface *s;
static struct wl_buffer *buf[4];
static uint32_t *px[4];
static int w = 1280, h = 800, bw, bh, video, image, configuree;

static void ping(void *d, struct xdg_wm_base *b, uint32_t n) { (void)d; xdg_wm_base_pong(b, n); }
static const struct xdg_wm_base_listener wm_l = {ping};
static void glob(void *d, struct wl_registry *r, uint32_t id, const char *i, uint32_t v) {
	(void)d; (void)v;
	if (!strcmp(i, "wl_compositor")) comp = wl_registry_bind(r, id, &wl_compositor_interface, 4);
	else if (!strcmp(i, "wl_shm")) shm = wl_registry_bind(r, id, &wl_shm_interface, 1);
	else if (!strcmp(i, "xdg_wm_base")) { wm = wl_registry_bind(r, id, &xdg_wm_base_interface, 1); xdg_wm_base_add_listener(wm, &wm_l, NULL); }
}
static void gone(void *d, struct wl_registry *r, uint32_t id) { (void)d; (void)r; (void)id; }
static const struct wl_registry_listener reg_l = {glob, gone};
static void buffers(void) {
	if (bw == w && bh == h) return;
	int taille = w * h * 4;
	int fd = memfd_create("banc", 0);
	if (ftruncate(fd, (off_t)taille * 4)) exit(1);
	uint32_t *m = mmap(NULL, (size_t)taille * 4, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	struct wl_shm_pool *p = wl_shm_create_pool(shm, fd, taille * 4);
	for (int k = 0; k < 4; k++) {
		buf[k] = wl_shm_pool_create_buffer(p, k * taille, w, h, w * 4, video ? WL_SHM_FORMAT_XRGB8888 : WL_SHM_FORMAT_ARGB8888);
		px[k] = m + (size_t)k * w * h;
		for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) px[k][y * w + x] = 0xff000000u | ((x + k * 7) & 255) << 16 | ((y + k * 13) & 255) << 8 | ((x ^ y) & 255);
	}
	wl_shm_pool_destroy(p);
	close(fd);
	bw = w; bh = h;
}
static const struct wl_callback_listener fr_l;
static void envoyer(void) {
	buffers();
	int k = image++ % 4;
	wl_callback_add_listener(wl_surface_frame(s), &fr_l, NULL);
	if (!video) {
		struct wl_region *r = wl_compositor_create_region(comp);
		wl_region_add(r, 0, 12, w, h - 24);
		wl_surface_set_opaque_region(s, r);
		wl_region_destroy(r);
	}
	wl_surface_attach(s, buf[k], 0, 0);
	wl_surface_damage(s, 0, 0, w, h);
	wl_surface_commit(s);
}
static void fr(void *d, struct wl_callback *c, uint32_t t) { (void)d; (void)t; wl_callback_destroy(c); envoyer(); }
static const struct wl_callback_listener fr_l = {fr};
static void xs_conf(void *d, struct xdg_surface *x, uint32_t n) { (void)d; xdg_surface_ack_configure(x, n); if (!configuree++) envoyer(); }
static const struct xdg_surface_listener xs_l = {xs_conf};
static void t_conf(void *d, struct xdg_toplevel *t, int cw, int ch, struct wl_array *a) { (void)d; (void)t; (void)a; if (cw > 0 && ch > 0) w = cw, h = ch; }
static void t_close(void *d, struct xdg_toplevel *t) { (void)d; (void)t; exit(0); }
static const struct xdg_toplevel_listener t_l = {.configure = t_conf, .close = t_close};
int main(int argc, char **argv) {
	video = argc > 1 && !strcmp(argv[1], "video");
	struct wl_display *d = wl_display_connect(NULL);
	if (!d) return 1;
	wl_registry_add_listener(wl_display_get_registry(d), &reg_l, NULL);
	wl_display_roundtrip(d);
	s = wl_compositor_create_surface(comp);
	struct xdg_surface *x = xdg_wm_base_get_xdg_surface(wm, s);
	xdg_surface_add_listener(x, &xs_l, NULL);
	struct xdg_toplevel *t = xdg_surface_get_toplevel(x);
	xdg_toplevel_add_listener(t, &t_l, NULL);
	xdg_toplevel_set_title(t, "banc");
	if (video) xdg_toplevel_set_fullscreen(t, NULL);
	wl_surface_commit(s);
	while (wl_display_dispatch(d) >= 0) {}
	return 0;
}
