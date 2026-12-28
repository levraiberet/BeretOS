// Client Wayland d'essai du presse-papiers : « essai-presse lire » ecrit les types proposes et leur contenu ;
// « essai-presse copier <type> <texte> » (\n ecrits en toutes lettres) propose ce type jusqu'a etre remplace.
#define _GNU_SOURCE
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include "xdg-shell-c.h"

static struct wl_compositor *comp;
static struct wl_shm *shm;
static struct wl_seat *seat;
static struct xdg_wm_base *wm;
static struct wl_data_device_manager *ddm;
static struct wl_data_offer *sel;
static char types[16][80];
static int ntypes, focused, done;
static const char *type, *data;

static void global(void *d, struct wl_registry *r, uint32_t name, const char *i, uint32_t v) {
	if (!strcmp(i, "wl_compositor")) comp = wl_registry_bind(r, name, &wl_compositor_interface, 4);
	else if (!strcmp(i, "wl_shm")) shm = wl_registry_bind(r, name, &wl_shm_interface, 1);
	else if (!strcmp(i, "wl_seat")) seat = wl_registry_bind(r, name, &wl_seat_interface, 1);
	else if (!strcmp(i, "xdg_wm_base")) wm = wl_registry_bind(r, name, &xdg_wm_base_interface, 1);
	else if (!strcmp(i, "wl_data_device_manager")) ddm = wl_registry_bind(r, name, &wl_data_device_manager_interface, 3);
}
static void gone(void *d, struct wl_registry *r, uint32_t n) {}
static const struct wl_registry_listener reg_l = {global, gone};
static void conf(void *d, struct xdg_surface *x, uint32_t n) { xdg_surface_ack_configure(x, n); }
static const struct xdg_surface_listener xs_l = {conf};
static void o_offer(void *d, struct wl_data_offer *o, const char *m) { if (ntypes < 16) snprintf(types[ntypes++], 80, "%s", m); }
static void o_act(void *d, struct wl_data_offer *o, uint32_t a) {}
static const struct wl_data_offer_listener o_l = {o_offer, o_act, o_act};
static void d_offer(void *d, struct wl_data_device *x, struct wl_data_offer *o) { ntypes = 0; wl_data_offer_add_listener(o, &o_l, NULL); }
static void d_enter(void *d, struct wl_data_device *x, uint32_t s, struct wl_surface *f, wl_fixed_t a, wl_fixed_t b, struct wl_data_offer *o) {}
static void d_leave(void *d, struct wl_data_device *x) {}
static void d_motion(void *d, struct wl_data_device *x, uint32_t t, wl_fixed_t a, wl_fixed_t b) {}
static void d_drop(void *d, struct wl_data_device *x) {}
static void d_sel(void *d, struct wl_data_device *x, struct wl_data_offer *o) { sel = o; }
static const struct wl_data_device_listener dd_l = {d_offer, d_enter, d_leave, d_motion, d_drop, d_sel};
static void s_target(void *d, struct wl_data_source *s, const char *m) {}
static void s_send(void *d, struct wl_data_source *s, const char *m, int fd) {
	for (const char *p = data; *p; p++) {
		char c = *p;
		if (c == '\\' && p[1] == 'n') c = '\n', p++;
		if (write(fd, &c, 1) != 1) break;
	}
	close(fd);
}
static void s_cancel(void *d, struct wl_data_source *s) { done = 1; }
static void s_x(void *d, struct wl_data_source *s) {}
static void s_act(void *d, struct wl_data_source *s, uint32_t a) {}
static const struct wl_data_source_listener src_l = {s_target, s_send, s_cancel, s_x, s_x, s_act};

int main(int argc, char **argv) {
	struct wl_display *dpy = wl_display_connect(NULL);
	if (!dpy) return 1;
	wl_registry_add_listener(wl_display_get_registry(dpy), &reg_l, NULL);
	wl_display_roundtrip(dpy);
	struct wl_data_device *dd = wl_data_device_manager_get_data_device(ddm, seat);
	wl_data_device_add_listener(dd, &dd_l, NULL);
	struct wl_surface *s = wl_compositor_create_surface(comp);
	struct xdg_surface *x = xdg_wm_base_get_xdg_surface(wm, s);
	xdg_surface_add_listener(x, &xs_l, NULL);
	struct xdg_toplevel *t = xdg_surface_get_toplevel(x);
	xdg_toplevel_set_title(t, "essai-presse");
	wl_surface_commit(s);
	wl_display_roundtrip(dpy);
	int fd = memfd_create("p", 0);
	if (ftruncate(fd, 200 * 100 * 4)) return 1;
	struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, 200 * 100 * 4);
	wl_surface_attach(s, wl_shm_pool_create_buffer(pool, 0, 200, 100, 800, WL_SHM_FORMAT_XRGB8888), 0, 0);
	wl_surface_commit(s);
	for (int i = 0; i < 10; i++) { wl_display_roundtrip(dpy); usleep(50000); }
	if (argc == 4) { // copier
		type = argv[2]; data = argv[3];
		struct wl_data_source *src = wl_data_device_manager_create_data_source(ddm);
		wl_data_source_add_listener(src, &src_l, NULL);
		wl_data_source_offer(src, type);
		wl_data_device_set_selection(dd, src, 0);
		while (!done && wl_display_dispatch(dpy) >= 0) {}
		return 0;
	}
	printf("types :");
	for (int i = 0; sel && i < ntypes; i++) printf(" %s", types[i]);
	printf("\n");
	for (int i = 0; sel && i < ntypes && i < 3; i++) {
		int p[2];
		if (pipe(p)) break;
		wl_data_offer_receive(sel, types[i], p[1]);
		close(p[1]);
		wl_display_roundtrip(dpy);
		char b[4096];
		size_t n = 0;
		struct pollfd f = {p[0], POLLIN, 0};
		while (n < sizeof b - 1 && poll(&f, 1, 1000) > 0) { ssize_t r = read(p[0], b + n, sizeof b - 1 - n); if (r <= 0) break; n += r; }
		b[n] = 0;
		printf("[%s] %s\n", types[i], b);
		close(p[0]);
	}
	return 0;
}
