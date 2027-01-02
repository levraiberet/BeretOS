// Client Wayland de chaos : cree, detruit et melange au hasard surfaces, fenetres, menus, sous-surfaces, tampons,
// selections et glissements. Le bureau doit survivre a tout. Usage : essai-wl <graine> [operations]
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <time.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include "xdg-shell-c.h"
#include "deco-c.h"

#define N 12
static struct wl_compositor *comp;
static struct wl_subcompositor *subc;
static struct wl_shm *shm;
static struct wl_seat *seat;
static struct xdg_wm_base *wm;
static struct wl_data_device_manager *ddm;
static struct zxdg_decoration_manager_v1 *deco;
static struct wl_data_device *dd;
static struct wl_pointer *ptr;
static struct wl_keyboard *kbd;
static struct S { struct wl_surface *s; struct xdg_surface *x; struct xdg_toplevel *t; struct xdg_popup *p; struct wl_subsurface *sub; uint32_t serial; int w, h; } sf[N];
static struct wl_buffer *bufs[32];
static struct wl_data_source *src;
static struct wl_data_offer *offer;
static uint32_t pserial;

static int rnd(int n) { return rand() % n; }
static int any(int a, int b) { return a + rnd(b - a + 1); }

static void ping(void *d, struct xdg_wm_base *b, uint32_t n) { (void)d; xdg_wm_base_pong(b, n); }
static const struct xdg_wm_base_listener wm_l = {ping};
static void xs_conf(void *d, struct xdg_surface *x, uint32_t n) { (void)x; ((struct S *)d)->serial = n; }
static const struct xdg_surface_listener xs_l = {xs_conf};
static void t_conf(void *d, struct xdg_toplevel *t, int w, int h, struct wl_array *a) { (void)t; (void)a; struct S *s = d; if (w > 0 && h > 0) s->w = w, s->h = h; }
static void t_close(void *d, struct xdg_toplevel *t) { (void)d; (void)t; }
static void t_bounds(void *d, struct xdg_toplevel *t, int w, int h) { (void)d; (void)t; (void)w; (void)h; }
static void t_caps(void *d, struct xdg_toplevel *t, struct wl_array *a) { (void)d; (void)t; (void)a; }
static const struct xdg_toplevel_listener t_l = {t_conf, t_close, t_bounds, t_caps};

static void o_offer(void *d, struct wl_data_offer *o, const char *m) { (void)d; (void)o; (void)m; }
static void o_actions(void *d, struct wl_data_offer *o, uint32_t a) { (void)d; (void)o; (void)a; }
static void o_action(void *d, struct wl_data_offer *o, uint32_t a) { (void)d; (void)o; (void)a; }
static const struct wl_data_offer_listener o_l = {o_offer, o_actions, o_action};
static void d_offer(void *d, struct wl_data_device *x, struct wl_data_offer *o) { (void)d; (void)x; wl_data_offer_add_listener(o, &o_l, NULL); }
static void receive(void) {
	int p[2];
	if (!offer || pipe2(p, O_CLOEXEC | O_NONBLOCK)) return;
	wl_data_offer_receive(offer, "text/plain;charset=utf-8", p[1]);
	close(p[1]);
	if (rnd(2)) { wl_display_flush(wl_proxy_get_display((struct wl_proxy *)offer)); usleep(rnd(3000)); }
	char b[256];
	if (read(p[0], b, sizeof b)) {}
	close(p[0]);
}
static void d_enter(void *d, struct wl_data_device *x, uint32_t n, struct wl_surface *s, wl_fixed_t fx, wl_fixed_t fy, struct wl_data_offer *o) {
	(void)d; (void)x; (void)s; (void)fx; (void)fy;
	if (offer) wl_data_offer_destroy(offer);
	offer = o;
	if (o) {
		if (rnd(8)) wl_data_offer_accept(o, n, "text/plain;charset=utf-8");
		if (rnd(8)) wl_data_offer_set_actions(o, 3, 1);
	}
}
static void d_leave(void *d, struct wl_data_device *x) { (void)d; (void)x; if (offer) wl_data_offer_destroy(offer); offer = NULL; }
static void d_motion(void *d, struct wl_data_device *x, uint32_t t, wl_fixed_t fx, wl_fixed_t fy) { (void)d; (void)x; (void)t; (void)fx; (void)fy; }
static void d_drop(void *d, struct wl_data_device *x) { (void)d; (void)x; receive(); if (offer && rnd(4)) wl_data_offer_finish(offer); if (offer) wl_data_offer_destroy(offer); offer = NULL; }
static void d_selection(void *d, struct wl_data_device *x, struct wl_data_offer *o) { (void)d; (void)x; if (offer) wl_data_offer_destroy(offer); offer = o; if (o && rnd(2)) receive(); }
static const struct wl_data_device_listener dd_l = {d_offer, d_enter, d_leave, d_motion, d_drop, d_selection};

static void s_target(void *d, struct wl_data_source *s, const char *m) { (void)d; (void)s; (void)m; }
static void s_send(void *d, struct wl_data_source *s, const char *m, int32_t fd) { (void)d; (void)s; (void)m; if (write(fd, "chaos", 5)) {} close(fd); }
static void s_cancel(void *d, struct wl_data_source *s) { (void)d; wl_data_source_destroy(s); if (src == s) src = NULL; }
static void s_drop(void *d, struct wl_data_source *s) { (void)d; (void)s; }
static void s_fin(void *d, struct wl_data_source *s) { s_cancel(d, s); }
static void s_act(void *d, struct wl_data_source *s, uint32_t a) { (void)d; (void)s; (void)a; }
static const struct wl_data_source_listener src_l = {s_target, s_send, s_cancel, s_drop, s_fin, s_act};

static void p_enter(void *d, struct wl_pointer *p, uint32_t n, struct wl_surface *s, wl_fixed_t x, wl_fixed_t y) { (void)d; (void)p; (void)s; (void)x; (void)y; pserial = n; }
static void p_leave(void *d, struct wl_pointer *p, uint32_t n, struct wl_surface *s) { (void)d; (void)p; (void)n; (void)s; }
static void p_motion(void *d, struct wl_pointer *p, uint32_t t, wl_fixed_t x, wl_fixed_t y) { (void)d; (void)p; (void)t; (void)x; (void)y; }
static void drag_start(int i) {
	if (!dd || !sf[i].s) return;
	if (src) wl_data_source_destroy(src);
	src = wl_data_device_manager_create_data_source(ddm);
	wl_data_source_add_listener(src, &src_l, NULL);
	wl_data_source_offer(src, "text/plain;charset=utf-8");
	wl_data_source_set_actions(src, 3);
	int j = rnd(N);
	wl_data_device_start_drag(dd, rnd(5) ? src : NULL, sf[i].s, rnd(2) && j != i ? sf[j].s : NULL, pserial);
}
static void p_button(void *d, struct wl_pointer *p, uint32_t n, uint32_t t, uint32_t b, uint32_t st) {
	(void)d; (void)p; (void)t; (void)b; pserial = n;
	int i = rnd(N);
	if (!st) return;
	if (!rnd(3)) drag_start(i);
	else if (sf[i].t && !rnd(3)) { if (rnd(2)) xdg_toplevel_move(sf[i].t, seat, n); else xdg_toplevel_resize(sf[i].t, seat, n, any(1, 10)); }
}
static void p_axis(void *d, struct wl_pointer *p, uint32_t t, uint32_t a, wl_fixed_t v) { (void)d; (void)p; (void)t; (void)a; (void)v; }
static void p_frame(void *d, struct wl_pointer *p) { (void)d; (void)p; }
static void p_source(void *d, struct wl_pointer *p, uint32_t s) { (void)d; (void)p; (void)s; }
static void p_stop(void *d, struct wl_pointer *p, uint32_t t, uint32_t a) { (void)d; (void)p; (void)t; (void)a; }
static void p_discrete(void *d, struct wl_pointer *p, uint32_t a, int32_t v) { (void)d; (void)p; (void)a; (void)v; }
static const struct wl_pointer_listener ptr_l = {.enter = p_enter, .leave = p_leave, .motion = p_motion, .button = p_button, .axis = p_axis, .frame = p_frame, .axis_source = p_source, .axis_stop = p_stop, .axis_discrete = p_discrete};
static void k_map(void *d, struct wl_keyboard *k, uint32_t f, int32_t fd, uint32_t n) { (void)d; (void)k; (void)f; (void)n; close(fd); }
static void k_enter(void *d, struct wl_keyboard *k, uint32_t n, struct wl_surface *s, struct wl_array *a) { (void)d; (void)k; (void)n; (void)s; (void)a; }
static void k_leave(void *d, struct wl_keyboard *k, uint32_t n, struct wl_surface *s) { (void)d; (void)k; (void)n; (void)s; }
static void k_key(void *d, struct wl_keyboard *k, uint32_t n, uint32_t t, uint32_t c, uint32_t s) { (void)d; (void)k; (void)n; (void)t; (void)c; (void)s; }
static void k_mods(void *d, struct wl_keyboard *k, uint32_t n, uint32_t a, uint32_t b, uint32_t c, uint32_t g) { (void)d; (void)k; (void)n; (void)a; (void)b; (void)c; (void)g; }
static void k_rep(void *d, struct wl_keyboard *k, int32_t r, int32_t delay) { (void)d; (void)k; (void)r; (void)delay; }
static const struct wl_keyboard_listener kbd_l = {k_map, k_enter, k_leave, k_key, k_mods, k_rep};

static void global(void *d, struct wl_registry *r, uint32_t name, const char *i, uint32_t v) {
	(void)d; (void)v;
	if (!strcmp(i, "wl_compositor")) comp = wl_registry_bind(r, name, &wl_compositor_interface, 5);
	else if (!strcmp(i, "wl_subcompositor")) subc = wl_registry_bind(r, name, &wl_subcompositor_interface, 1);
	else if (!strcmp(i, "wl_shm")) shm = wl_registry_bind(r, name, &wl_shm_interface, 1);
	else if (!strcmp(i, "wl_seat")) seat = wl_registry_bind(r, name, &wl_seat_interface, 5);
	else if (!strcmp(i, "xdg_wm_base")) wm = wl_registry_bind(r, name, &xdg_wm_base_interface, 3);
	else if (!strcmp(i, "zxdg_decoration_manager_v1")) deco = wl_registry_bind(r, name, &zxdg_decoration_manager_v1_interface, 1);
	else if (!strcmp(i, "wl_data_device_manager")) ddm = wl_registry_bind(r, name, &wl_data_device_manager_interface, 3);
}
static void global_gone(void *d, struct wl_registry *r, uint32_t n) { (void)d; (void)r; (void)n; }
static const struct wl_registry_listener reg_l = {global, global_gone};
static void frame_done(void *d, struct wl_callback *c, uint32_t t) { (void)d; (void)t; wl_callback_destroy(c); }
static const struct wl_callback_listener frame_l = {frame_done};
static void invite(void *d, struct wl_callback *c, uint32_t t) { (void)t; *(int *)d = 1; wl_callback_destroy(c); }
static const struct wl_callback_listener invite_l = {invite};

static struct wl_buffer *buffer(int w, int h) {
	int i = rnd(32), stride = w * 4 + (rnd(4) ? 0 : rnd(16) * 4);
	size_t size = (size_t)stride * h;
	int fd = memfd_create("chaos", MFD_CLOEXEC);
	if (fd < 0 || ftruncate(fd, size)) exit(2);
	uint32_t *p = mmap(NULL, size, PROT_WRITE, MAP_SHARED, fd, 0);
	uint32_t col = rand() | 0x80000000;
	for (size_t k = 0; k < size / 4; k++) p[k] = col;
	munmap(p, size);
	struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, size);
	if (bufs[i]) wl_buffer_destroy(bufs[i]); // parfois encore attache : le bureau doit le supporter
	bufs[i] = wl_shm_pool_create_buffer(pool, 0, w, h, stride, rnd(2) ? WL_SHM_FORMAT_ARGB8888 : WL_SHM_FORMAT_XRGB8888);
	wl_shm_pool_destroy(pool);
	close(fd);
	return bufs[i];
}
static struct wl_region *region(void) {
	struct wl_region *g = wl_compositor_create_region(comp);
	for (int n = rnd(11); n > 0; n--) wl_region_add(g, any(-50, 300), any(-50, 300), any(-10, 900), any(-10, 700));
	return g;
}
static void popup(struct S *s, struct S *par) {
	struct xdg_positioner *p = xdg_wm_base_create_positioner(wm);
	xdg_positioner_set_size(p, any(1, 500), any(1, 700));
	xdg_positioner_set_anchor_rect(p, any(-100, 900), any(-100, 700), any(1, 100), any(1, 40));
	xdg_positioner_set_anchor(p, rnd(9));
	xdg_positioner_set_gravity(p, rnd(9));
	xdg_positioner_set_constraint_adjustment(p, rnd(64));
	xdg_positioner_set_offset(p, any(-40, 40), any(-40, 40));
	s->p = xdg_surface_get_popup(s->x, par ? par->x : NULL, p);
	if (rnd(2)) xdg_popup_grab(s->p, seat, pserial);
	xdg_positioner_destroy(p);
}
static void op(struct wl_display *dpy) {
	int i = rnd(N), j = rnd(N);
	struct S *s = &sf[i], *o = &sf[j];
	if (!s->s) { *s = (struct S){.s = wl_compositor_create_surface(comp), .w = any(1, 800), .h = any(1, 600)}; return; }
	switch (rnd(20)) {
	case 0: // donner un role
		if (s->x || s->sub) break;
		if (rnd(4) == 0 && o->s && i != j) { // sous-surface (le bureau refuse les boucles)
			if (!o->sub) s->sub = wl_subcompositor_get_subsurface(subc, s->s, o->s);
			break;
		}
		s->x = xdg_wm_base_get_xdg_surface(wm, s->s);
		xdg_surface_add_listener(s->x, &xs_l, s);
		if (rnd(3) && i != j) {
			if (o->x && o->t) popup(s, o);
			else { s->t = xdg_surface_get_toplevel(s->x); xdg_toplevel_add_listener(s->t, &t_l, s); }
		} else { s->t = xdg_surface_get_toplevel(s->x); xdg_toplevel_add_listener(s->t, &t_l, s); }
		wl_surface_commit(s->s);
		break;
	case 1: case 2: case 3: case 4: { // dessiner
		int w = s->w, h = s->h;
		if (!rnd(5)) w = any(1, 1400), h = any(1, 900);
		if (s->x && rnd(3)) xdg_surface_ack_configure(s->x, s->serial);
		if (rnd(10)) wl_surface_attach(s->s, rnd(30) ? buffer(w, h) : NULL, 0, 0);
		for (int n = rnd(9); n >= 0; n--) wl_surface_damage_buffer(s->s, any(-20, w), any(-20, h), rnd(20) ? any(-5, w) : 0x7fffffff, rnd(20) ? any(-5, h) : 0x7fffffff);
		if (rnd(2)) { struct wl_callback *c = wl_surface_frame(s->s); wl_callback_add_listener(c, &frame_l, NULL); }
		wl_surface_commit(s->s);
		break; }
	case 5: // fermer, dans n'importe quel ordre
		if (rnd(3)) break;
		if (s->p) { xdg_popup_destroy(s->p); s->p = NULL; }
		else if (s->t) { xdg_toplevel_destroy(s->t); s->t = NULL; }
		else if (s->sub) { wl_subsurface_destroy(s->sub); s->sub = NULL; }
		else if (s->x) { xdg_surface_destroy(s->x); s->x = NULL; }
		break;
	case 6: // detruire la surface, roles encore la ou non
		if (rnd(3)) break;
		if (rnd(2)) { wl_surface_destroy(s->s); s->s = NULL; }
		if (s->p) xdg_popup_destroy(s->p);
		if (s->t) xdg_toplevel_destroy(s->t);
		if (s->x) xdg_surface_destroy(s->x);
		if (s->sub) wl_subsurface_destroy(s->sub);
		if (s->s) wl_surface_destroy(s->s);
		memset(s, 0, sizeof *s);
		break;
	case 7:
		if (!s->t) break;
		switch (rnd(9)) {
		case 0: xdg_toplevel_set_maximized(s->t); break;
		case 1: xdg_toplevel_unset_maximized(s->t); break;
		case 2: xdg_toplevel_set_fullscreen(s->t, NULL); break;
		case 3: case 4: xdg_toplevel_unset_fullscreen(s->t); break;
		case 5: if (!rnd(3)) xdg_toplevel_set_minimized(s->t); break;
		case 6: xdg_toplevel_set_title(s->t, rnd(2) ? "chaos é€ tres tres long titre qui n'en finit pas de continuer encore et encore jusqu'au bout du monde, et plus loin" : ""); break;
		case 7: xdg_toplevel_set_app_id(s->t, rnd(2) ? "firefox-esr" : "chaos"); break;
		default: xdg_toplevel_set_min_size(s->t, any(0, 3000), any(0, 2000)); xdg_toplevel_set_parent(s->t, o->t); break;
		}
		break;
	case 8: if (s->x) xdg_surface_set_window_geometry(s->x, any(-30, 60), any(-30, 60), any(1, 1400), any(1, 900)); break;
	case 9:
		if (s->sub) {
			wl_subsurface_set_position(s->sub, any(-300, 900), any(-300, 700));
			if (o->s) { if (rnd(2)) wl_subsurface_place_above(s->sub, o->s); else wl_subsurface_place_below(s->sub, o->s); }
		}
		break;
	case 10: { struct wl_region *g = region(); if (rnd(2)) wl_surface_set_input_region(s->s, rnd(4) ? g : NULL); else wl_surface_set_opaque_region(s->s, g); wl_region_destroy(g); break; }
	case 11:
		if (!dd) break;
		if (src) wl_data_source_destroy(src);
		src = wl_data_device_manager_create_data_source(ddm);
		wl_data_source_add_listener(src, &src_l, NULL);
		for (int n = rnd(40); n > 0; n--) wl_data_source_offer(src, n & 1 ? "text/html" : "UTF8_STRING");
		wl_data_device_set_selection(dd, rnd(5) ? src : NULL, pserial);
		break;
	case 12: drag_start(i); break;
	case 13: if (src && !rnd(3)) { wl_data_source_destroy(src); src = NULL; } break;
	case 14: if (offer) receive(); break;
	case 15: if (ptr) wl_pointer_set_cursor(ptr, pserial, rnd(4) ? s->x ? NULL : s->s : NULL, any(-5, 40), any(-5, 40)); break;
	case 16: if (s->p) { struct xdg_positioner *p = xdg_wm_base_create_positioner(wm); xdg_positioner_set_size(p, any(1, 600), any(1, 600)); xdg_positioner_set_anchor_rect(p, 0, 0, 1, 1); xdg_popup_reposition(s->p, p, i); xdg_positioner_destroy(p); } break;
	case 17: wl_display_roundtrip(dpy); break;
	default: wl_display_flush(dpy); wl_display_dispatch_pending(dpy); usleep(rnd(rnd(30) ? 2000 : 80000)); break;
	}
}
// Mode « fixe » : une fenetre sage, pour les essais du gel. copie : prend le presse-papiers ; calcule, ecrit, reseau : travaille.
static int alive_ = 1;
static void f_close(void *d, struct xdg_toplevel *t) { (void)d; (void)t; alive_ = 0; }
static int nconf;
static void f_conf(void *d, struct xdg_surface *x, uint32_t n) { (void)d; nconf++; xdg_surface_ack_configure(x, n); }
static void f_size(void *d, struct xdg_toplevel *t, int w, int h, struct wl_array *a) { (void)d; (void)t; (void)a; (void)w; (void)h; }
static int copie;
static void f_key(void *d, struct wl_keyboard *k, uint32_t n, struct wl_surface *s, struct wl_array *a) {
	(void)d; (void)k; (void)s; (void)a;
	if (!copie || src) return;
	src = wl_data_device_manager_create_data_source(ddm);
	wl_data_source_add_listener(src, &src_l, NULL);
	wl_data_source_offer(src, "text/plain;charset=utf-8");
	wl_data_device_set_selection(dd, src, n);
}
// cadence : une image a chaque rappel pendant 5 s ; affiche le rythme et la gigue. glisse : glisser-deposer d'un texte.
static double temps(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static double fois[2000];
static int nfois, pret = 1;
static void rappel(void *d, struct wl_callback *c, uint32_t t) { (void)d; (void)t; wl_callback_destroy(c); pret = 1; if (nfois < 2000) fois[nfois++] = temps(); }
static const struct wl_callback_listener rappel_l = {rappel};
static int plus(const void *a, const void *b) { return *(const double *)a > *(const double *)b ? 1 : -1; }
static int cadence(struct wl_display *dpy, struct wl_surface *s) {
	double fin = temps() + 5000;
	while (temps() < fin) {
		if (pret) { pret = 0; struct wl_callback *c = wl_surface_frame(s); wl_callback_add_listener(c, &rappel_l, NULL); wl_surface_damage_buffer(s, 0, 0, 40, 40); wl_surface_commit(s); }
		if (wl_display_dispatch(dpy) < 0) return 1;
	}
	static double d[2000];
	int n = 0;
	for (int i = 11; i < nfois; i++) d[n++] = fois[i] - fois[i - 1];
	if (n < 10) return 1;
	qsort(d, n, sizeof *d, plus);
	printf("cadence : %.1f images/s, intervalle median %.1f ms, 5 %% %.1f, 95 %% %.1f, max %.1f\n", 1000.0 * n / (fois[nfois - 1] - fois[10]), d[n / 2], d[n / 20], d[n * 19 / 20], d[n - 1]);
	fflush(stdout);
	return 0;
}
static struct wl_surface *principale;
static void g_button(void *d, struct wl_pointer *p, uint32_t n, uint32_t t, uint32_t b, uint32_t st) {
	(void)d; (void)p; (void)t; (void)b;
	if (!st) return;
	if (src) wl_data_source_destroy(src);
	src = wl_data_device_manager_create_data_source(ddm);
	wl_data_source_add_listener(src, &src_l, NULL);
	wl_data_source_offer(src, "text/plain;charset=utf-8");
	wl_data_source_set_actions(src, 3);
	wl_data_device_start_drag(dd, src, principale, NULL, n);
}
static void g_drop(void *d, struct wl_data_device *x) {
	(void)d; (void)x;
	int p[2];
	if (!offer || pipe(p)) return;
	wl_data_offer_receive(offer, "text/plain;charset=utf-8", p[1]);
	close(p[1]);
	wl_display_roundtrip(wl_proxy_get_display((struct wl_proxy *)offer));
	char b[64] = "";
	struct pollfd f = {p[0], POLLIN, 0};
	if (poll(&f, 1, 1000) > 0 && read(p[0], b, sizeof b - 1) < 0) b[0] = 0;
	close(p[0]);
	printf("depot : %s\n", b);
	fflush(stdout);
	wl_data_offer_finish(offer);
	wl_data_offer_destroy(offer);
	offer = NULL;
}
static int fixe(struct wl_display *dpy, const char *mode) {
	static const struct xdg_surface_listener xl = {f_conf};
	static const struct xdg_toplevel_listener tl = {f_size, f_close, t_bounds, t_caps};
	static struct wl_keyboard_listener kl;
	kl = kbd_l; kl.enter = f_key;
	copie = !strcmp(mode, "copie");
	struct wl_keyboard *k = wl_seat_get_keyboard(seat); wl_keyboard_add_listener(k, &kl, NULL);
	dd = wl_data_device_manager_get_data_device(ddm, seat); wl_data_device_add_listener(dd, &dd_l, NULL);
	struct wl_surface *s = wl_compositor_create_surface(comp);
	struct xdg_surface *x = xdg_wm_base_get_xdg_surface(wm, s);
	xdg_surface_add_listener(x, &xl, NULL);
	struct xdg_toplevel *t = xdg_surface_get_toplevel(x);
	xdg_toplevel_add_listener(t, &tl, NULL);
	xdg_toplevel_set_app_id(t, "firefox");
	// csd, ssd : demande explicite du cadre
	if (deco && (!strcmp(mode, "csd") || !strcmp(mode, "ssd"))) zxdg_toplevel_decoration_v1_set_mode(zxdg_decoration_manager_v1_get_toplevel_decoration(deco, t), mode[0] == 'c' ? ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE : ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
	wl_surface_commit(s);
	wl_display_roundtrip(dpy);
	wl_surface_attach(s, buffer(500, 400), 0, 0);
	wl_surface_commit(s);
	int net = -1, file = -1;
	if (!strcmp(mode, "ecrit")) file = open("/essai/ecrit.tmp", O_WRONLY | O_CREAT | O_TRUNC, 0600);
	if (!strcmp(mode, "reseau")) { // une connexion TCP locale qui echange sans cesse
		struct sockaddr_in a = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
		socklen_t l = sizeof a;
		int ls = socket(AF_INET, SOCK_STREAM, 0); net = socket(AF_INET, SOCK_STREAM, 0);
		if (bind(ls, (void *)&a, sizeof a) || listen(ls, 1) || getsockname(ls, (void *)&a, &l) || connect(net, (void *)&a, sizeof a)) return 2;
		int in = accept(ls, NULL, NULL);
		if (!fork()) { char b[4096]; while (read(in, b, sizeof b) > 0) {} _exit(0); }
		close(in);
	}
	if (!strcmp(mode, "cache")) { // se cache puis revient, comme Discord : une configuration est due a chaque retour
		for (int i = 0; i < 5; i++) {
			wl_display_roundtrip(dpy); usleep(100000); wl_display_roundtrip(dpy);
			wl_surface_attach(s, NULL, 0, 0); wl_surface_commit(s);
			wl_display_roundtrip(dpy);
			nconf = 0;
			wl_surface_commit(s);
			for (int k = 0; k < 20 && !nconf; k++) { wl_display_roundtrip(dpy); usleep(50000); }
			if (!nconf) { puts("cache : jamais reconfiguree"); return 1; }
			wl_surface_attach(s, buffer(500, 400), 0, 0); wl_surface_commit(s);
		}
		if (wl_display_roundtrip(dpy) < 0) return 1;
		puts("cache : revenue 5 fois"); fflush(stdout);
	}
	if (!strcmp(mode, "recouverte")) { // dessine des qu'on l'y invite, comme une animation : une ligne par image
		for (;;) {
			int pret = 0;
			struct wl_callback *c = wl_surface_frame(s);
			wl_callback_add_listener(c, &invite_l, &pret);
			wl_surface_damage_buffer(s, 0, 0, 40, 40); wl_surface_commit(s);
			while (!pret) if (wl_display_dispatch(dpy) < 0) return 0;
			puts("image"); fflush(stdout);
		}
	}
	if (!strcmp(mode, "cadence")) return cadence(dpy, s);
	if (!strcmp(mode, "glisse")) {
		static struct wl_pointer_listener gl;
		static struct wl_data_device_listener gd;
		gl = ptr_l; gl.button = g_button;
		gd = dd_l; gd.drop = g_drop;
		principale = s;
		wl_pointer_add_listener(wl_seat_get_pointer(seat), &gl, NULL);
		struct wl_data_device *d2 = wl_data_device_manager_get_data_device(ddm, seat);
		wl_data_device_destroy(dd); dd = d2; wl_data_device_add_listener(dd, &gd, NULL);
	}
	static char bloc[65536];
	while (alive_) {
		while (wl_display_prepare_read(dpy)) wl_display_dispatch_pending(dpy);
		wl_display_flush(dpy);
		struct pollfd p = {wl_display_get_fd(dpy), POLLIN, 0};
		int busy_ = strcmp(mode, "calcule") == 0 ? 0 : file >= 0 || net >= 0 ? 100 : -1;
		if (poll(&p, 1, busy_) > 0) wl_display_read_events(dpy); else wl_display_cancel_read(dpy);
		if (wl_display_dispatch_pending(dpy) < 0 || wl_display_get_error(dpy)) return 1;
		if (file >= 0) { for (int i = 0; i < 4; i++) if (write(file, bloc, sizeof bloc) < 0) return 2; if (lseek(file, 0, SEEK_CUR) > 64 << 20) { if (ftruncate(file, 0)) return 2; lseek(file, 0, SEEK_SET); } }
		if (net >= 0 && write(net, bloc, 8192) < 0) return 2;
	}
	return 0;
}
int main(int argc, char **argv) {
	signal(SIGPIPE, SIG_IGN);
	srand(argc > 1 ? atoi(argv[1]) : 1);
	struct wl_display *dpy = wl_display_connect(NULL);
	if (!dpy) { perror("connexion"); return 2; }
	struct wl_registry *reg = wl_display_get_registry(dpy);
	wl_registry_add_listener(reg, &reg_l, NULL);
	wl_display_roundtrip(dpy);
	xdg_wm_base_add_listener(wm, &wm_l, NULL);
	if (argc > 1 && !strcmp(argv[1], "fixe")) return fixe(dpy, argc > 2 ? argv[2] : "");
	ptr = wl_seat_get_pointer(seat); wl_pointer_add_listener(ptr, &ptr_l, NULL);
	kbd = wl_seat_get_keyboard(seat); wl_keyboard_add_listener(kbd, &kbd_l, NULL);
	dd = wl_data_device_manager_get_data_device(ddm, seat); wl_data_device_add_listener(dd, &dd_l, NULL);
	for (int n = argc > 2 ? atoi(argv[2]) : 3000; n > 0 && !wl_display_get_error(dpy); n--) {
		op(dpy);
		if (n % 25 == 0) wl_display_roundtrip(dpy);
	}
	int e = wl_display_get_error(dpy);
	if (e) {
		const struct wl_interface *i = NULL;
		uint32_t id = 0, code = e == EPROTO ? wl_display_get_protocol_error(dpy, &i, &id) : 0;
		printf("graine %s : coupe (%s) %s@%u code %u\n", argv[1], strerror(e), i ? i->name : "", id, code);
		return e == EPROTO ? 1 : 3;
	}
	return 0; // parfois sans rien fermer : c'est la coupure brutale
}
