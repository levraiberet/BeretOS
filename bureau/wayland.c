// Applications graphiques tierces (Firefox...) : serveur Wayland minimal, images en memoire partagee, sans GPU.
// Chaque fenetre xdg devient une fenetre du bureau. Rien ne tourne tant qu'aucune application n'est ouverte.
#include "acces.h"
#include "wm_int.h"
#include "dmabuf.h"
#include "gfx_boucles.h"
#include "gel.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <signal.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <wayland-server.h>
#include "xdg-shell.h"
#include "xdg-decoration.h"
#include "viewporter.h"
#include "cursor-shape.h"
#include "presse_fichiers.h"

#define DMG 4
#define VUS (DMG + 4) // zones apres comparaison (wm_damage en garde 8)
typedef struct { int w, h; Rect a; int anchor, gravity, ox, oy, fix; } Pos;
typedef struct Surf Surf;
struct Surf {
	struct wl_resource *res, *pbuf, *xs, *top, *popup, *sub, *deco;
	struct wl_listener pbuf_gone;
	bool attached, alpha;
	Rect opaque; // plus grande zone declaree sans transparence
	Rect pdmg[DMG], geo, pgeo; // pdmg : zones abimees depuis le dernier envoi
	int npd, dx, dy;           // dx, dy : decalage de l'icone glissee
	bool done, want_max, want_full; // menu ferme par le bureau ; etat demande avant l'affichage
	double asked;              // fermeture demandee a un programme .NET, pas encore suivie d'effet
	struct wl_list pframes, frames, link;
	uint32_t *px;
	int w, h;
	Rect in[8]; // zone sensible a la souris ; nin < 0 : partout
	int nin;
	Surf *parent; // sous-surface
	struct wl_list subs, sublink;
	int x, y;
	bool below;
	bool configured, bare, child, act, max, full;
	uint32_t serial, acked;
	Win *win;
	int cw, ch, minw, minh;
	char title[128], id[64];
	Surf *pp; // parent du menu
	Pos pos;
	Rect at;
	bool cursor;
};
static struct wl_display *dpy;
static struct wl_event_loop *loop;
static struct wl_event_source *timer;
static struct wl_list surfs, pointers, keyboards, devices, outputs;
static Surf *pf, *kf; // sous la souris, sous le clavier
static Surf *cursor_surf;
// Glisser-deposer : un seul a la fois. src reste connue apres le depot, le temps que la cible lise les donnees.
static struct { bool on, accepted; uint32_t id, action; struct wl_resource *src; struct wl_client *who; Surf *icon, *over; Rect shown; } dnd;
typedef struct { int n; char *mime[32]; uint32_t actions; } Source;
static Surf *popups[16];
static int npop, held; // held : un bit par bouton enfonce (deux appuis sans relachement ne le coincent pas)
static bool keydown[256];
static double armed; // heure du prochain reveil demande, 0 : aucun
static int hot_x, hot_y;
static struct wl_resource *source; // selection d'une application
static int source_at;              // clip_serial quand elle a ete posee
static int offered = -1, keymap_fd = -1;
static uint32_t keymap_size, mods_sent[4];
static struct { int fd; char *b; size_t n; struct wl_event_source *ev; struct wl_client *who; const char *files; } grabclip = {.fd = -1};
extern int clip_serial;
bool plat_live(void);

typedef struct { struct wl_listener gone; int group; } Client; // group : son groupe de controle (gel.c)
static void client_gone(struct wl_listener *l, void *d);
static Client *client_of(struct wl_client *c) { struct wl_listener *l = wl_client_get_destroy_listener(c, client_gone); Client *k; return l ? wl_container_of(l, k, gone) : NULL; }
static bool asleep(struct wl_resource *r) { Client *k = client_of(wl_resource_get_client(r)); return k && gel_frozen(k->group); } // figee : on ne lui ecrit pas
int way_group(const Win *w) { Surf *s = w->app->draw == way_app.draw ? w->ext : NULL; Client *k = s ? client_of(wl_resource_get_client(s->res)) : NULL; return k ? k->group : -1; }
pid_t way_pid(const Win *w) { // le programme de cette fenetre, 0 : une fenetre du bureau
	Surf *s = w->app->draw == way_app.draw ? w->ext : NULL;
	pid_t p = 0;
	if (s) wl_client_get_credentials(wl_resource_get_client(s->res), &p, NULL, NULL);
	return p;
}
static uint32_t ms(void) { return (uint32_t)(int64_t)(now() * 1000); }
static uint32_t serial(void) { return wl_display_next_serial(dpy); }
static void destroy(struct wl_client *c, struct wl_resource *r) { (void)c; wl_resource_destroy(r); }
static struct wl_resource *make(struct wl_client *c, const struct wl_interface *i, int v, uint32_t id, const void *impl, void *data, void (*gone)(struct wl_resource *)) {
	struct wl_resource *r = wl_resource_create(c, i, v, id);
	if (!r) { wl_client_post_no_memory(c); return NULL; }
	wl_resource_set_implementation(r, impl, data, gone);
	return r;
}
static void unlink_res(struct wl_resource *r) { wl_list_remove(wl_resource_get_link(r)); }

// --- geometrie -----------------------------------------------------------------
static Rect geo(Surf *s) { return empty(s->geo) ? rect(0, 0, s->w, s->h) : s->geo; }
static bool origin(Surf *s, int *x, int *y) { // coin de la surface a l'ecran ; faux si elle n'est pas visible
	if (s == dnd.icon) { *x = mouse_x + s->dx; *y = mouse_y + s->dy; return true; }
	if (s->parent) { if (!origin(s->parent, x, y)) return false; *x += s->x; *y += s->y; return true; }
	if (s->win) { if (s->win->min) return false; Rect c = wm_content(s->win); *x = c.x - geo(s).x; *y = c.y - geo(s).y; return true; }
	if (s->popup && s->pp) {
		if (!origin(s->pp, x, y)) return false;
		*x += geo(s->pp).x + s->at.x - geo(s).x; *y += geo(s->pp).y + s->at.y - geo(s).y;
		return true;
	}
	return false;
}
static Rect bounds(Surf *s) { // avec les sous-surfaces
	int x, y;
	if (!s->px || !origin(s, &x, &y)) return rect(0, 0, 0, 0);
	Rect r = rect(x, y, s->w, s->h);
	Surf *c;
	wl_list_for_each(c, &s->subs, sublink) r = unite(r, bounds(c));
	return r;
}
static Surf *pick(Surf *s, int x, int y) {
	int ox, oy;
	if (!s->px || !origin(s, &ox, &oy)) return NULL;
	Surf *c, *f = NULL;
	wl_list_for_each(c, &s->subs, sublink) if (!c->below) { Surf *t = pick(c, x, y); if (t) f = t; }
	if (f) return f;
	if (inside(rect(ox, oy, s->w, s->h), x, y)) {
		if (s->nin < 0) return s;
		for (int i = 0; i < s->nin; i++) if (inside(s->in[i], x - ox, y - oy)) return s;
	}
	wl_list_for_each(c, &s->subs, sublink) if (c->below && (f = pick(c, x, y))) return f;
	return NULL;
}
static Surf *popup_at(int x, int y) { for (int i = npop - 1; i >= 0; i--) { Surf *s = pick(popups[i], x, y); if (s) return s; } return NULL; }
static Win *root_win(Surf *s) { while (s && !s->win) s = s->parent ? s->parent : s->pp; return s ? s->win : NULL; }
Win *way_popup_win(int x, int y) { Surf *s = popup_at(x, y); return s ? root_win(s) : NULL; }

// --- dessin ----------------------------------------------------------------------
static void draw_tree(Surf *s) {
	int x, y;
	if (!s->px || !origin(s, &x, &y)) return;
	Surf *c;
	wl_list_for_each(c, &s->subs, sublink) if (c->below) draw_tree(c);
	Rect o = intersect(s->opaque, rect(0, 0, s->w, s->h));
	if (!s->alpha || empty(o)) blit(s->px, s->w, s->h, x, y, s->alpha);
	else { // le centre se recopie tel quel, seuls les bords se melangent
		const Rect part[5] = {{0, 0, s->w, o.y}, {0, o.y + o.h, s->w, s->h - o.y - o.h}, {0, o.y, o.x, o.h}, {o.x + o.w, o.y, s->w - o.x - o.w, o.h}, o};
		for (int i = 0; i < 5; i++) {
			if (empty(part[i])) continue;
			Rect p = part[i], old = gfx_clip(rect(x + p.x, y + p.y, p.w, p.h));
			blit(s->px, s->w, s->h, x, y, i < 4);
			gfx_unclip(old);
		}
	}
	wl_list_for_each(c, &s->subs, sublink) if (!c->below) draw_tree(c);
}
Rect way_opaque(const Win *w) {
	Surf *s = w->ext;
	int x, y;
	if (!s || !s->px || !origin(s, &x, &y)) return rect(0, 0, 0, 0);
	Rect o = rect(0, 0, s->w, s->h);
	if (s->alpha) o = intersect(s->opaque, o);
	o.x += x; o.y += y;
	return intersect(o, w->r);
}
static void draw(Win *w, Rect r) {
	Surf *s = w->ext;
	if (!s || geo(s).w < r.w || geo(s).h < r.h) fill(r, T.panel); // pas encore redessinee a la nouvelle taille
	if (!s) return;
	Rect old = gfx_clip(r);
	draw_tree(s);
	gfx_unclip(old);
}
void way_draw_popups(void) {
	for (int i = 0; i < npop; i++) draw_tree(popups[i]);
	if (dnd.icon) draw_tree(dnd.icon);
}

// --- souris ------------------------------------------------------------------------
#define EACH(r, list, s) wl_resource_for_each(r, list) if (wl_resource_get_client(r) == wl_resource_get_client((s)->res))
static const struct wl_data_offer_interface offer_impl;
static void frame(struct wl_resource *p) { if (wl_resource_get_version(p) >= 5) wl_pointer_send_frame(p); }
static void point(Surf *s) {
	struct wl_resource *p;
	int x = 0, y = 0;
	if (s && !origin(s, &x, &y)) s = NULL;
	wl_fixed_t fx = wl_fixed_from_int(mouse_x - x), fy = wl_fixed_from_int(mouse_y - y);
	if (s != pf) {
		if (pf) EACH(p, &pointers, pf) { wl_pointer_send_leave(p, serial(), pf->res); frame(p); }
		pf = s;
		if (s) EACH(p, &pointers, s) { wl_pointer_send_enter(p, serial(), s->res, fx, fy); frame(p); }
	} else if (s) EACH(p, &pointers, s) { wl_pointer_send_motion(p, ms(), fx, fy); frame(p); }
}
static void drag_over(Surf *s) { // la surface survolee pendant un glissement
	struct wl_resource *d;
	int x = 0, y = 0;
	if (s && (!origin(s, &x, &y) || (!dnd.src && wl_resource_get_client(s->res) != dnd.who))) s = NULL;
	wl_fixed_t fx = wl_fixed_from_int(mouse_x - x), fy = wl_fixed_from_int(mouse_y - y);
	if (s == dnd.over) {
		if (s) EACH(d, &devices, s) wl_data_device_send_motion(d, ms(), fx, fy);
		return;
	}
	if (dnd.over) EACH(d, &devices, dnd.over) wl_data_device_send_leave(d);
	dnd.over = s; dnd.accepted = false; dnd.action = 0;
	if (!s) return;
	uint32_t n = serial();
	EACH(d, &devices, s) {
		struct wl_resource *o = NULL;
		if (dnd.src) {
			Source *q = wl_resource_get_user_data(dnd.src);
			o = make(wl_resource_get_client(d), &wl_data_offer_interface, wl_resource_get_version(d), 0, &offer_impl, (void *)(uintptr_t)dnd.id, NULL);
			if (!o) continue;
			wl_data_device_send_data_offer(d, o);
			for (int i = 0; i < q->n; i++) wl_data_offer_send_offer(o, q->mime[i]);
			if (wl_resource_get_version(o) >= 3) wl_data_offer_send_source_actions(o, q->actions);
		}
		wl_data_device_send_enter(d, n, s->res, fx, fy, o);
	}
}
static void drag_move(void) {
	Surf *s = popup_at(mouse_x, mouse_y);
	Win *w = s ? NULL : wm_under();
	if (w && w->ext && inside(wm_content(w), mouse_x, mouse_y)) s = pick(w->ext, mouse_x, mouse_y);
	drag_over(s);
	if (dnd.icon) { wm_damage(dnd.shown); dnd.shown = bounds(dnd.icon); wm_damage(dnd.shown); }
}
static void drag_end(bool drop) {
	struct wl_resource *d;
	if (!dnd.on) return;
	bool v3 = dnd.src && wl_resource_get_version(dnd.src) >= 3;
	if (dnd.icon) { wm_damage(dnd.shown); wm_damage(bounds(dnd.icon)); dnd.icon = NULL; }
	drop = drop && dnd.over && (!dnd.src || (dnd.accepted && (!v3 || dnd.action)));
	if (dnd.over) EACH(d, &devices, dnd.over) { if (drop) wl_data_device_send_drop(d); else wl_data_device_send_leave(d); }
	if (dnd.src && !drop) { wl_data_source_send_cancelled(dnd.src); dnd.src = NULL; }
	else if (v3) wl_data_source_send_dnd_drop_performed(dnd.src);
	dnd.on = false; dnd.over = NULL; held = 0;
}
bool way_motion(Win *w) { // vrai si une application tient la souris
	if (dnd.on) { drag_move(); return true; }
	if (held && pf) { point(pf); return true; }
	Surf *s = popup_at(mouse_x, mouse_y);
	if (!s && w && w->ext && inside(wm_content(w), mouse_x, mouse_y)) s = pick(w->ext, mouse_x, mouse_y);
	point(s);
	return s != NULL;
}
bool way_held(void) { return held > 0; }
void way_forget_pointer(void) { drag_end(false); held = 0; point(NULL); }
static void dismiss(void) { while (npop) { Surf *s = popups[--npop]; wm_damage(bounds(s)); s->done = true; if (s->popup) xdg_popup_send_popup_done(s->popup); } }
bool way_button(int b, bool down) {
	static const int code[] = {BTN_LEFT, BTN_RIGHT, BTN_MIDDLE};
	if (dnd.on) {
		if (b < 0 || b > 2) return true;
		held = down ? held | 1 << b : held & ~(1 << b);
		if (!held) { drag_move(); drag_end(true); way_motion(wm_under()); }
		return true;
	}
	if (down && npop && !popup_at(mouse_x, mouse_y)) { // clic ailleurs : les menus se ferment
		Win *w = root_win(popups[0]);
		dismiss();
		if (w) way_motion(wm_under());
	}
	if (!pf || b < 0 || b > 2 || (!down && !held)) return false;
	held = down ? held | 1 << b : held & ~(1 << b);
	struct wl_resource *p;
	EACH(p, &pointers, pf) { wl_pointer_send_button(p, serial(), ms(), code[b], down); frame(p); }
	if (!held) way_motion(wm_under());
	return true;
}
bool way_axis(int d, bool fine) { // fine : en 1/120 de cran
	struct wl_resource *p;
	if (!pf) return false;
	EACH(p, &pointers, pf) {
		if (wl_resource_get_version(p) >= 5) { wl_pointer_send_axis_source(p, fine ? 2 : 0); if (!fine) wl_pointer_send_axis_discrete(p, 0, -d); }
		wl_pointer_send_axis(p, ms(), 0, fine ? wl_fixed_from_double(-d / 8.0) : wl_fixed_from_int(-d * 15));
		frame(p);
	}
	return true;
}

// --- clavier --------------------------------------------------------------------------
void way_mods(void) {
	uint32_t m[4];
	struct wl_resource *k;
	if (!dpy || !kf) return;
	plat_mods(&m[0], &m[1], &m[2], &m[3]);
	if (!memcmp(m, mods_sent, sizeof m)) return;
	memcpy(mods_sent, m, sizeof m);
	EACH(k, &keyboards, kf) wl_keyboard_send_modifiers(k, serial(), m[0], m[1], m[2], m[3]);
}
void way_key(int code, bool down) { // les repetitions sont faites par l'application
	struct wl_resource *k;
	if (!kf || code < 0 || code > 255 || keydown[code] == down) return;
	keydown[code] = down;
	EACH(k, &keyboards, kf) wl_keyboard_send_key(k, serial(), ms(), code, down);
}
bool way_focused(void) { return kf != NULL; }
static bool on_key(Win *w, Key k) { (void)w; way_key(k.code, true); return true; }
static void offer_to(Surf *s);
static void focus(Surf *s) {
	struct wl_resource *k;
	if (s == kf) return;
	if (kf) EACH(k, &keyboards, kf) wl_keyboard_send_leave(k, serial(), kf->res);
	memset(keydown, 0, sizeof keydown);
	kf = s;
	if (!s) return;
	offer_to(s);
	struct wl_array none;
	wl_array_init(&none);
	EACH(k, &keyboards, s) wl_keyboard_send_enter(k, serial(), s->res, &none);
	mods_sent[0] = ~0u;
	way_mods();
}

// --- objets globaux ----------------------------------------------------------------------------------------
#define BIND(name, iface, impl) static void name(struct wl_client *c, void *d, uint32_t v, uint32_t id) { (void)d; make(c, &iface, v, id, impl, NULL, NULL); }
// wp_viewporter : exige par xwayland-satellite (formulaires .NET), et montre a lui seul pour ne rien changer aux autres
// applications. Sans mise a l'echelle, la taille demandee est celle du tampon : il n'y a rien a faire.
static void vp_src(struct wl_client *c, struct wl_resource *r, wl_fixed_t x, wl_fixed_t y, wl_fixed_t w, wl_fixed_t h) { (void)c; (void)r; (void)x; (void)y; (void)w; (void)h; }
static void vp_dst(struct wl_client *c, struct wl_resource *r, int w, int h) { (void)c; (void)r; (void)w; (void)h; }
static const struct wp_viewport_interface viewport_impl = {destroy, vp_src, vp_dst};
static void vp_get(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *surf) { (void)r; (void)surf; make(c, &wp_viewport_interface, 1, id, &viewport_impl, NULL, NULL); }
static const struct wp_viewporter_interface viewporter_impl = {destroy, vp_get};
static bool satellite(const struct wl_client *c) {
	pid_t p = 0;
	char path[32], comm[32] = "";
	wl_client_get_credentials((struct wl_client *)c, &p, NULL, NULL);
	snprintf(path, sizeof path, "/proc/%d/comm", (int)p);
	FILE *f = fopen(path, "re");
	if (f) { if (!fgets(comm, sizeof comm, f)) comm[0] = 0; fclose(f); }
	return !strncmp(comm, "xwayland-satell", 15);
}

// --- surfaces ----------------------------------------------------------------------------
static void buf_gone(struct wl_listener *l, void *d) { (void)d; Surf *s = wl_container_of(l, s, pbuf_gone); s->pbuf = NULL; wl_list_remove(&l->link); wl_list_init(&l->link); }
static void s_attach(struct wl_client *c, struct wl_resource *r, struct wl_resource *b, int x, int y) {
	(void)c;
	Surf *s = wl_resource_get_user_data(r);
	if (wl_resource_get_version(r) < 5) { s->dx += x; s->dy += y; }
	if (s->attached && s->pbuf && s->pbuf != b) wl_buffer_send_release(s->pbuf); // jamais affiche : rendu tout de suite
	wl_list_remove(&s->pbuf_gone.link); wl_list_init(&s->pbuf_gone.link);
	s->pbuf = b; s->attached = true;
	if (b) wl_resource_add_destroy_listener(b, &s->pbuf_gone);
}
static void s_damage(struct wl_client *c, struct wl_resource *r, int x, int y, int w, int h) {
	(void)c;
	Surf *s = wl_resource_get_user_data(r);
	x = iclamp(x, 0, 16384); y = iclamp(y, 0, 16384);
	Rect n = rect(x, y, iclamp(w, 0, 16384 - x), iclamp(h, 0, 16384 - y));
	if (empty(n)) return;
	// Quelques zones separees : un voyant qui clignote en haut et un curseur en bas ne redessinent pas toute la page.
	int best = -1;
	long long cost = 0;
	for (int i = 0; i < s->npd; i++) {
		Rect u = unite(s->pdmg[i], n);
		long long c2 = (long long)u.w * u.h - (long long)s->pdmg[i].w * s->pdmg[i].h - (long long)n.w * n.h;
		if (best < 0 || c2 < cost) { best = i; cost = c2; }
	}
	if (best >= 0 && (cost <= 4096 || s->npd == DMG)) s->pdmg[best] = unite(s->pdmg[best], n);
	else s->pdmg[s->npd++] = n;
}
static void frame_gone(struct wl_resource *r) { unlink_res(r); }
static void s_frame(struct wl_client *c, struct wl_resource *r, uint32_t id) {
	Surf *s = wl_resource_get_user_data(r);
	struct wl_resource *f = make(c, &wl_callback_interface, 1, id, NULL, NULL, frame_gone);
	if (f) wl_list_insert(s->pframes.prev, wl_resource_get_link(f));
}
typedef struct { int n; Rect r[8]; } Region;
static void s_opaque(struct wl_client *c, struct wl_resource *r, struct wl_resource *g) {
	(void)c;
	Surf *s = wl_resource_get_user_data(r);
	Region *q = g ? wl_resource_get_user_data(g) : NULL;
	s->opaque = rect(0, 0, 0, 0);
	for (int i = 0; q && i < q->n; i++) if ((int64_t)q->r[i].w * q->r[i].h > (int64_t)s->opaque.w * s->opaque.h) s->opaque = q->r[i];
}
static void s_input(struct wl_client *c, struct wl_resource *r, struct wl_resource *g) {
	(void)c;
	Surf *s = wl_resource_get_user_data(r);
	Region *q = g ? wl_resource_get_user_data(g) : NULL;
	s->nin = q ? q->n : -1;
	if (q) memcpy(s->in, q->r, sizeof s->in);
}
static void configure(Surf *s) { // taille et etat voulus par le bureau
	if (!s->top || !s->xs) return;
	struct wl_array st;
	uint32_t *v;
	wl_array_init(&st);
	if (s->act && (v = wl_array_add(&st, 4))) *v = XDG_TOPLEVEL_STATE_ACTIVATED;
	if (s->max && !s->full && (v = wl_array_add(&st, 4))) *v = XDG_TOPLEVEL_STATE_MAXIMIZED;
	if (s->full && (v = wl_array_add(&st, 4))) *v = XDG_TOPLEVEL_STATE_FULLSCREEN;
	xdg_toplevel_send_configure(s->top, s->cw, s->ch, &st);
	wl_array_release(&st);
	xdg_surface_send_configure(s->xs, s->serial = serial());
}
static void unmap(Surf *s) {
	if (s->win) { Win *w = s->win; s->win = NULL; w->ext = NULL; wm_ext_close(w); }
	for (int i = 0; i < npop; i++) if (popups[i] == s) { memmove(popups + i, popups + i + 1, (--npop - i) * sizeof *popups); break; }
	if (dnd.over == s) dnd.over = NULL;
	if (pf == s) { pf = NULL; if (!dnd.on) held = 0; }
	if (kf == s) { kf = NULL; memset(keydown, 0, sizeof keydown); }
}
static void place_popup(Surf *s);
// Beaucoup d'applications (Discord, tout ce qui passe par Vulkan) declarent toute la fenetre changee a chaque image. La
// recopie compare : seules les zones vraiment differentes sont recomposees puis envoyees a l'ecran distant. Le rectangle est
// coupe en bandes, pour que deux animations eloignees n'entrainent pas tout ce qu'il y a entre elles.
static int recopie(Surf *s, const uint8_t *p, int st, Rect d, Rect *out, int max) {
	int n = 0, pas = imax(32, (d.h + max - 1) / max);
	for (int y0 = d.y; y0 < d.y + d.h; y0 += pas) {
		int y1 = imin(y0 + pas, d.y + d.h), haut = -1, bas = 0, x0 = d.w, x1 = 0;
		for (int y = y0; y < y1; y++) {
			int a, b;
			b_recopie(s->px + (size_t)y * s->w + d.x, (const uint32_t *)(p + (size_t)y * st) + d.x, d.w, &a, &b);
			if (!b) continue;
			if (haut < 0) haut = y;
			bas = y + 1; x0 = imin(x0, a); x1 = imax(x1, b);
		}
		if (haut < 0) continue;
		Rect r = rect(d.x + x0, haut, x1 - x0, bas - haut);
		if (n && out[n - 1].y + out[n - 1].h == r.y && abs(out[n - 1].x - r.x) <= 64 && abs(out[n - 1].x + out[n - 1].w - r.x - r.w) <= 64) out[n - 1] = unite(out[n - 1], r);
		else out[n++] = r;
	}
	return n;
}
static void s_commit(struct wl_client *c, struct wl_resource *r) {
	(void)c;
	Surf *s = wl_resource_get_user_data(r);
	Rect old = bounds(s), dmg[VUS];
	int nd = s->npd;
	memcpy(dmg, s->pdmg, nd * sizeof *dmg);
	s->npd = 0;
	bool grew = !same(s->geo, s->pgeo);
	s->geo = s->pgeo;
	if (s->attached) {
		struct wl_shm_buffer *b = s->pbuf ? wl_shm_buffer_get(s->pbuf) : NULL;
		Img im;
		bool gpu = s->pbuf && !b && dma_begin(s->pbuf, &im);
		if (b) im = (Img){NULL, wl_shm_buffer_get_width(b), wl_shm_buffer_get_height(b), wl_shm_buffer_get_stride(b), wl_shm_buffer_get_format(b) == WL_SHM_FORMAT_ARGB8888};
		if (b || gpu) {
			int w = im.w, h = im.h, st = im.stride;
			if (w > 16384 || h > 16384 || st / 4 < w) { wl_resource_post_error(r, WL_DISPLAY_ERROR_INVALID_METHOD, "tampon invalide"); return; }
			if (!s->px || w != s->w || h != s->h) {
				free(s->px);
				s->px = malloc((size_t)w * h * 4); s->w = w; s->h = h;
				nd = 1; dmg[0] = rect(0, 0, w, h); grew = true;
				if (!s->px) { s->w = s->h = 0; wl_resource_post_no_memory(r); return; }
			}
			grew |= im.alpha != s->alpha;
			s->alpha = im.alpha;
			if (b) { wl_shm_buffer_begin_access(b); im.p = wl_shm_buffer_get_data(b); }
			const uint8_t *p = im.p;
			int n0 = nd;
			for (int i = 0; i < n0; i++) {
				Rect d = dmg[i] = intersect(dmg[i], rect(0, 0, w, h));
				if (empty(d)) continue;
				if (!grew && d.w * d.h >= 128 * 128 && (VUS - nd) / (n0 - i) > 0) {
					dmg[i] = rect(0, 0, 0, 0);
					nd += recopie(s, p, st, d, dmg + nd, (VUS - nd) / (n0 - i));
					continue;
				}
				if (d.w == w && st == w * 4) memcpy(s->px + (size_t)d.y * w, p + (size_t)d.y * st, (size_t)w * d.h * 4);
				else for (int y = d.y; y < d.y + d.h; y++) memcpy(s->px + (size_t)y * w + d.x, p + (size_t)y * st + d.x * 4, d.w * 4);
			}
			if (b) wl_shm_buffer_end_access(b); else dma_end(s->pbuf);
		} else { free(s->px); s->px = NULL; s->w = s->h = 0; grew = true; nd = 0; }
		if (s->pbuf) wl_buffer_send_release(s->pbuf); // deja recopie
		wl_list_remove(&s->pbuf_gone.link); wl_list_init(&s->pbuf_gone.link);
		s->pbuf = NULL; s->attached = false;
	}
	wl_list_insert_list(s->frames.prev, &s->pframes); wl_list_init(&s->pframes);
	if (s->cursor) {
		if (s == cursor_surf && s->px && pf && wl_resource_get_client(pf->res) == wl_resource_get_client(r)) plat_cursor_image(s->px, s->w, s->h, hot_x, hot_y);
		return;
	}
	if (s->xs && !s->configured && (s->top || s->popup)) {
		s->configured = true;
		Surf *a;
		wl_list_for_each(a, &surfs, link) if (wl_resource_get_client(a->res) == wl_resource_get_client(s->res)) a->asked = 0;
		if (s->popup) place_popup(s);
		else {
			// Seule la premiere fenetre d'une application recoit une taille : ses dialogues, meme sans parent declare, gardent la leur.
			Surf *o;
			bool first = !s->child;
			wl_list_for_each(o, &surfs, link) if (o != s && o->win && wl_resource_get_client(o->res) == wl_resource_get_client(s->res)) first = false;
			// Les fenetres X (formulaires .NET) gardent leur taille.
			if (first && !s->cw && !satellite(wl_resource_get_client(s->res))) { s->cw = imin(1280, W - 80); s->ch = imin(800, H - BAR - 60); }
			configure(s);
		}
	}
	if (s->top && s->px && !s->win) {
		Rect g = geo(s);
		s->win = wm_ext_open(s->title[0] ? s->title : s->id, s->id, g.w, g.h, s->bare, s->child, imax(s->minw, 120), imax(s->minh, 60), s);
		if (!s->win) { xdg_toplevel_send_close(s->top); return; }
		s->cw = g.w; s->ch = g.h;
		if (s->child && satellite(wl_resource_get_client(s->res))) s->win->fixed = true; // boite d'un programme .NET : seulement « fermer », comme sous Windows
		if (s->want_max) wm_ext_state(s->win, X_MAX);
		if (s->want_full) wm_ext_state(s->win, X_FULL);
	} else if (s->win && !s->px) {
		// Fenetre cachee mais gardee (Discord ferme, qui reste en arriere-plan). Pour revenir, l'application attend une
		// nouvelle configuration : sans elle, elle ne se remontrait jamais. Elle retrouve sa taille, ou son agrandissement.
		unmap(s);
		s->configured = false; s->act = false;
		if (s->max || s->full) s->cw = s->ch = 0;
		s->want_max = s->max; s->want_full = s->full; s->max = s->full = false;
	}
	else if (s->win && s->acked == s->serial && !s->max && !s->full && !s->win->max && !wm_resizing(s->win)) { // l'application a choisi une autre taille
		Rect g = geo(s), k = wm_content(s->win);
		if ((g.w != k.w || g.h != k.h) && s->cw == k.w && s->ch == k.h) { wm_ext_size(s->win, g.w, g.h); s->cw = g.w; s->ch = g.h; }
	}
	if (s->popup && s->px && s->pp && !s->done) {
		bool on = false;
		for (int i = 0; i < npop; i++) on |= popups[i] == s;
		if (!on && npop < 16) { popups[npop++] = s; grew = true; }
	} else if (s->popup && !s->px) unmap(s);
	int x, y;
	if (grew) { wm_damage(old); wm_damage(bounds(s)); }
	else if (origin(s, &x, &y)) for (int i = 0; i < nd; i++) if (!empty(dmg[i])) wm_damage(rect(x + dmg[i].x, y + dmg[i].y, dmg[i].w, dmg[i].h));
}
static void s_int(struct wl_client *c, struct wl_resource *r, int v) { (void)c; (void)r; (void)v; }
static void s_offset(struct wl_client *c, struct wl_resource *r, int x, int y) { (void)c; Surf *s = wl_resource_get_user_data(r); s->dx += x; s->dy += y; }
static const struct wl_surface_interface surface_impl = {.destroy = destroy, .attach = s_attach, .damage = s_damage, .frame = s_frame, .set_opaque_region = s_opaque,
	.set_input_region = s_input, .commit = s_commit, .set_buffer_transform = s_int, .set_buffer_scale = s_int, .damage_buffer = s_damage, .offset = s_offset};
static void surf_gone(struct wl_resource *r) {
	Surf *s = wl_resource_get_user_data(r), *c, *t;
	struct wl_resource *f, *g;
	wm_damage(bounds(s));
	unmap(s);
	if (dnd.icon == s) { wm_damage(dnd.shown); dnd.icon = NULL; }
	if (cursor_surf == s) cursor_surf = NULL;
	wl_list_for_each_safe(c, t, &s->subs, sublink) { wl_list_remove(&c->sublink); wl_list_init(&c->sublink); c->parent = NULL; }
	wl_list_remove(&s->sublink);
	wl_list_for_each(c, &surfs, link) if (c->pp == s) c->pp = NULL;
	for (int i = 0; i < npop; i++) if (!popups[i]->pp) memmove(popups + i, popups + i + 1, (--npop - i) * sizeof *popups), i--;
	wl_resource_for_each_safe(f, g, &s->frames) wl_resource_destroy(f);
	wl_resource_for_each_safe(f, g, &s->pframes) wl_resource_destroy(f);
	if (s->xs) wl_resource_set_user_data(s->xs, NULL);
	if (s->top) wl_resource_set_user_data(s->top, NULL);
	if (s->popup) wl_resource_set_user_data(s->popup, NULL);
	if (s->sub) wl_resource_set_user_data(s->sub, NULL);
	if (s->deco) wl_resource_set_user_data(s->deco, NULL);
	wl_list_remove(&s->pbuf_gone.link);
	wl_list_remove(&s->link);
	free(s->px); free(s);
}
static void new_surface(struct wl_client *c, struct wl_resource *r, uint32_t id) {
	Surf *s = calloc(1, sizeof *s);
	if (!s || !(s->res = make(c, &wl_surface_interface, wl_resource_get_version(r), id, &surface_impl, s, surf_gone))) { free(s); return; }
	wl_list_init(&s->pframes); wl_list_init(&s->frames); wl_list_init(&s->subs); wl_list_init(&s->sublink);
	wl_list_init(&s->pbuf_gone.link); s->pbuf_gone.notify = buf_gone;
	wl_list_insert(&surfs, &s->link);
	s->nin = -1; s->bare = true;
}
static void reg_add(struct wl_client *c, struct wl_resource *r, int x, int y, int w, int h) { (void)c; Region *g = wl_resource_get_user_data(r); if (g->n < 8) g->r[g->n++] = rect(x, y, w, h); }
static void reg_sub(struct wl_client *c, struct wl_resource *r, int x, int y, int w, int h) { (void)c; (void)r; (void)x; (void)y; (void)w; (void)h; }
static const struct wl_region_interface region_impl = {destroy, reg_add, reg_sub};
static void free_data(struct wl_resource *r) { free(wl_resource_get_user_data(r)); }
static void new_region(struct wl_client *c, struct wl_resource *r, uint32_t id) { (void)r; make(c, &wl_region_interface, 1, id, &region_impl, calloc(1, sizeof(Region)), free_data); }
static const struct wl_compositor_interface compositor_impl = {.create_surface = new_surface, .create_region = new_region};

// Sous-surfaces : appliquees des qu'elles arrivent, sans attendre le parent.
static void sub_gone(struct wl_resource *r) {
	Surf *s = wl_resource_get_user_data(r);
	if (!s) return;
	s->sub = NULL;
	if (s->parent) { wm_damage(bounds(s)); wl_list_remove(&s->sublink); wl_list_init(&s->sublink); s->parent = NULL; }
}
static void sub_pos(struct wl_client *c, struct wl_resource *r, int x, int y) {
	(void)c;
	Surf *s = wl_resource_get_user_data(r);
	if (!s) return;
	wm_damage(bounds(s)); s->x = iclamp(x, -32768, 32767); s->y = iclamp(y, -32768, 32767); wm_damage(bounds(s));
}
static void sub_order(struct wl_resource *r, struct wl_resource *o, bool above) {
	Surf *s = wl_resource_get_user_data(r), *t = wl_resource_get_user_data(o);
	if (!s || !s->parent || s == t || (t != s->parent && t->parent != s->parent)) return; // le parent ou une soeur
	wl_list_remove(&s->sublink);
	if (t == s->parent) { s->below = !above; wl_list_insert(above ? &t->subs : t->subs.prev, &s->sublink); }
	else { s->below = t->below; wl_list_insert(above ? &t->sublink : t->sublink.prev, &s->sublink); }
	wm_damage(bounds(s));
}
static void sub_above(struct wl_client *c, struct wl_resource *r, struct wl_resource *o) { (void)c; sub_order(r, o, true); }
static void sub_below(struct wl_client *c, struct wl_resource *r, struct wl_resource *o) { (void)c; sub_order(r, o, false); }
static void nothing(struct wl_client *c, struct wl_resource *r) { (void)c; (void)r; }
static const struct wl_subsurface_interface sub_impl = {destroy, sub_pos, sub_above, sub_below, nothing, nothing};
static void new_sub(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *a, struct wl_resource *b) {
	(void)r;
	Surf *s = wl_resource_get_user_data(a), *p = wl_resource_get_user_data(b);
	for (Surf *q = p; q; q = q->parent ? q->parent : q->pp) if (q == s) { wl_resource_post_error(r, WL_SUBCOMPOSITOR_ERROR_BAD_SURFACE, "boucle"); return; }
	// Un seul lien vers le haut a la fois (parent ou pp) : sinon la recherche de boucle ci-dessus en manquerait une.
	if (s->sub || s->top || s->popup || s->pp) { wl_resource_post_error(r, WL_SUBCOMPOSITOR_ERROR_BAD_SURFACE, "role deja donne"); return; }
	if (!(s->sub = make(c, &wl_subsurface_interface, 1, id, &sub_impl, s, sub_gone))) return;
	wl_list_remove(&s->sublink);
	s->parent = p; s->below = false; s->x = s->y = 0;
	wl_list_insert(p->subs.prev, &s->sublink);
}
static const struct wl_subcompositor_interface subcomp_impl = {destroy, new_sub};

// --- fenetres et menus (xdg-shell) -----------------------------------------------------------
static void pos_size(struct wl_client *c, struct wl_resource *r, int w, int h) { (void)c; Pos *p = wl_resource_get_user_data(r); p->w = w; p->h = h; }
static void pos_rect(struct wl_client *c, struct wl_resource *r, int x, int y, int w, int h) { (void)c; Pos *p = wl_resource_get_user_data(r); p->a = rect(x, y, w, h); }
static void pos_anchor(struct wl_client *c, struct wl_resource *r, uint32_t v) { (void)c; ((Pos *)wl_resource_get_user_data(r))->anchor = v; }
static void pos_gravity(struct wl_client *c, struct wl_resource *r, uint32_t v) { (void)c; ((Pos *)wl_resource_get_user_data(r))->gravity = v; }
static void pos_fix(struct wl_client *c, struct wl_resource *r, uint32_t v) { (void)c; ((Pos *)wl_resource_get_user_data(r))->fix = v; }
static void pos_offset(struct wl_client *c, struct wl_resource *r, int x, int y) { (void)c; Pos *p = wl_resource_get_user_data(r); p->ox = x; p->oy = y; }
static void pos_parent(struct wl_client *c, struct wl_resource *r, int w, int h) { (void)c; (void)r; (void)w; (void)h; }
static void pos_conf(struct wl_client *c, struct wl_resource *r, uint32_t v) { (void)c; (void)r; (void)v; }
static const struct xdg_positioner_interface pos_impl = {destroy, pos_size, pos_rect, pos_anchor, pos_gravity, pos_fix, pos_offset, nothing, pos_parent, pos_conf};

static int side(int v, bool vertical) { // -1 gauche ou haut, 1 droite ou bas ; valeurs communes aux ancres et a la gravite
	static const int8_t h[] = {0, 0, 0, -1, 1, -1, -1, 1, 1}, t[] = {0, -1, 1, 0, 0, -1, 1, -1, 1};
	return v < 0 || v > 8 ? 0 : vertical ? t[v] : h[v];
}
static int along(int a0, int alen, int anchor, int gravity, int off, int len) {
	return a0 + (anchor < 0 ? 0 : anchor > 0 ? alen : alen / 2) + (gravity < 0 ? -len : gravity > 0 ? 0 : -len / 2) + off;
}
static void axis(const Pos *p, bool v, int base, int lo, int hi, int *at, int *len) {
	int a0 = v ? p->a.y : p->a.x, al = v ? p->a.h : p->a.w, an = side(p->anchor, v), gr = side(p->gravity, v), off = v ? p->oy : p->ox, fix = v ? p->fix >> 1 : p->fix;
	*len = v ? p->h : p->w;
	*at = along(a0, al, an, gr, off, *len);
	if (base + *at >= lo && base + *at + *len <= hi) return;
	if (fix & 4) { int f = along(a0, al, -an, -gr, -off, *len); if (base + f >= lo && base + f + *len <= hi) { *at = f; return; } }
	if (fix & 1) *at = imax(lo - base, imin(*at, hi - base - *len));
	if (fix & 16) { if (base + *at < lo) { *len -= lo - base - *at; *at = lo - base; } *len = imax(1, imin(*len, hi - base - *at)); }
}
static void place_popup(Surf *s) {
	int x = 0, y = 0;
	if (!s->xs) return;
	if (s->pp) origin(s->pp, &x, &y), x += geo(s->pp).x, y += geo(s->pp).y;
	axis(&s->pos, false, x, 0, W, &s->at.x, &s->at.w);
	axis(&s->pos, true, y, 0, H - (wm_full() ? 0 : BAR), &s->at.y, &s->at.h);
	xdg_popup_send_configure(s->popup, s->at.x, s->at.y, s->at.w, s->at.h);
	xdg_surface_send_configure(s->xs, s->serial = serial());
}
static void pop_grab(struct wl_client *c, struct wl_resource *r, struct wl_resource *seat, uint32_t n) { (void)c; (void)r; (void)seat; (void)n; }
static void pop_move(struct wl_client *c, struct wl_resource *r, struct wl_resource *pos, uint32_t token) {
	(void)c;
	Surf *s = wl_resource_get_user_data(r);
	if (!s || !s->popup) return;
	wm_damage(bounds(s));
	s->pos = *(Pos *)wl_resource_get_user_data(pos);
	xdg_popup_send_repositioned(r, token);
	place_popup(s);
	wm_damage(bounds(s));
}
static const struct xdg_popup_interface popup_impl = {destroy, pop_grab, pop_move};
static void popup_gone(struct wl_resource *r) { Surf *s = wl_resource_get_user_data(r); if (s) { wm_damage(bounds(s)); unmap(s); s->popup = NULL; s->pp = NULL; s->configured = false; if (pf && !pf->win && !pf->parent) way_forget_pointer(); } }

static void t_parent(struct wl_client *c, struct wl_resource *r, struct wl_resource *p) { (void)c; Surf *s = wl_resource_get_user_data(r); if (s) s->child = p != NULL; }
static void t_title(struct wl_client *c, struct wl_resource *r, const char *t) { (void)c; Surf *s = wl_resource_get_user_data(r); if (!s) return; snprintf(s->title, sizeof s->title, "%s", t); if (s->win) wm_ext_title(s->win, t); }
static void t_id(struct wl_client *c, struct wl_resource *r, const char *t) { (void)c; Surf *s = wl_resource_get_user_data(r); if (s) snprintf(s->id, sizeof s->id, "%s", t); }
static void t_menu(struct wl_client *c, struct wl_resource *r, struct wl_resource *seat, uint32_t n, int x, int y) { (void)c; (void)r; (void)seat; (void)n; (void)x; (void)y; }
static void t_move(struct wl_client *c, struct wl_resource *r, struct wl_resource *seat, uint32_t n) {
	(void)c; (void)seat; (void)n;
	Surf *s = wl_resource_get_user_data(r);
	if (s && s->win && held) { way_forget_pointer(); wm_ext_drag(s->win, 0); }
}
static void t_resize(struct wl_client *c, struct wl_resource *r, struct wl_resource *seat, uint32_t n, uint32_t e) {
	(void)c; (void)seat; (void)n;
	Surf *s = wl_resource_get_user_data(r);
	if (s && s->win && held) { way_forget_pointer(); wm_ext_drag(s->win, (e & 4 ? 1 : 0) | (e & 8 ? 2 : 0) | (e & 1 ? 4 : 0) | (e & 2 ? 8 : 0)); }
}
static void t_maxs(struct wl_client *c, struct wl_resource *r, int w, int h) { (void)c; (void)r; (void)w; (void)h; }
static void t_mins(struct wl_client *c, struct wl_resource *r, int w, int h) { (void)c; Surf *s = wl_resource_get_user_data(r); if (s) { s->minw = w; s->minh = h; } }
static void state(struct wl_resource *r, int what) {
	Surf *s = wl_resource_get_user_data(r);
	if (!s) return;
	if (what == X_MAX || what == X_UNMAX) s->want_max = what == X_MAX;
	if (what == X_FULL || what == X_UNFULL) s->want_full = what == X_FULL;
	if (s->win) wm_ext_state(s->win, what);
	if (s->configured) { s->serial = 0; } // une reponse est due meme sans changement
}
static void t_max(struct wl_client *c, struct wl_resource *r) { (void)c; state(r, X_MAX); }
// (avant l'affichage, state() retient la demande pour l'appliquer a l'ouverture)
static void t_unmax(struct wl_client *c, struct wl_resource *r) { (void)c; state(r, X_UNMAX); }
static void t_full(struct wl_client *c, struct wl_resource *r, struct wl_resource *o) { (void)c; (void)o; state(r, X_FULL); }
static void t_unfull(struct wl_client *c, struct wl_resource *r) { (void)c; state(r, X_UNFULL); }
static void t_min(struct wl_client *c, struct wl_resource *r) { (void)c; Surf *s = wl_resource_get_user_data(r); if (s && s->win) wm_ext_state(s->win, X_MIN); }
static const struct xdg_toplevel_interface top_impl = {destroy, t_parent, t_title, t_id, t_menu, t_move, t_resize, t_maxs, t_mins, t_max, t_unmax, t_full, t_unfull, t_min};
static void top_gone(struct wl_resource *r) { Surf *s = wl_resource_get_user_data(r); if (s) { wm_damage(bounds(s)); unmap(s); s->top = NULL; s->configured = false; } }

static void xs_top(struct wl_client *c, struct wl_resource *r, uint32_t id) {
	Surf *s = wl_resource_get_user_data(r);
	if (s && (s->top || s->popup)) { wl_resource_post_error(r, XDG_SURFACE_ERROR_ALREADY_CONSTRUCTED, "role deja donne"); return; }
	if (s && (s->top = make(c, &xdg_toplevel_interface, wl_resource_get_version(r), id, &top_impl, s, top_gone))) s->act = true;
}
static void xs_popup(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *parent, struct wl_resource *pos) {
	Surf *s = wl_resource_get_user_data(r);
	if (!s) return;
	if (s->top || s->popup || s->sub || s->parent) { wl_resource_post_error(r, XDG_SURFACE_ERROR_ALREADY_CONSTRUCTED, "role deja donne"); return; }
	Surf *pp = parent ? wl_resource_get_user_data(parent) : NULL;
	for (Surf *q = pp; q; q = q->parent ? q->parent : q->pp) if (q == s) { wl_resource_post_error(r, XDG_SURFACE_ERROR_ALREADY_CONSTRUCTED, "boucle"); return; }
	if (!(s->popup = make(c, &xdg_popup_interface, wl_resource_get_version(r), id, &popup_impl, s, popup_gone))) return;
	s->pp = pp; s->done = false;
	s->pos = *(Pos *)wl_resource_get_user_data(pos);
}
static void xs_geo(struct wl_client *c, struct wl_resource *r, int x, int y, int w, int h) { (void)c; Surf *s = wl_resource_get_user_data(r); if (s && w > 0 && h > 0 && w <= 16384 && h <= 16384) s->pgeo = rect(iclamp(x, -16384, 16384), iclamp(y, -16384, 16384), w, h); }
static void xs_ack(struct wl_client *c, struct wl_resource *r, uint32_t n) { (void)c; Surf *s = wl_resource_get_user_data(r); if (s) s->acked = n; }
static const struct xdg_surface_interface xs_impl = {destroy, xs_top, xs_popup, xs_geo, xs_ack};
static void xs_gone(struct wl_resource *r) { Surf *s = wl_resource_get_user_data(r); if (s) s->xs = NULL; }
static void wb_pos(struct wl_client *c, struct wl_resource *r, uint32_t id) { make(c, &xdg_positioner_interface, wl_resource_get_version(r), id, &pos_impl, calloc(1, sizeof(Pos)), free_data); }
static void wb_surface(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *sr) {
	Surf *s = wl_resource_get_user_data(sr);
	if (s->xs) { wl_resource_post_error(r, XDG_WM_BASE_ERROR_ROLE, "surface deja utilisee"); return; }
	s->xs = make(c, &xdg_surface_interface, wl_resource_get_version(r), id, &xs_impl, s, xs_gone);
}
static void wb_pong(struct wl_client *c, struct wl_resource *r, uint32_t n) { (void)c; (void)r; (void)n; }
static const struct xdg_wm_base_interface base_impl = {destroy, wb_pos, wb_surface, wb_pong};

// Cadre dessine par le bureau pour les applications qui le demandent ; celles qui veulent le leur le gardent
// (sinon deux jeux de boutons).
static void deco_apply(struct wl_resource *r, bool client) {
	Surf *s = wl_resource_get_user_data(r);
	zxdg_toplevel_decoration_v1_send_configure(r, client ? ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE : ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
	if (!s) return;
	s->bare = client;
	if (s->win && s->win->bare != client) { s->win->bare = client; wm_ext_size(s->win, s->cw, s->ch); s->serial = 0; } // deja a l'ecran
	if (s->configured && s->xs) s->serial = 0; // une reponse xdg_surface.configure accompagne le changement
}
static void deco_mode(struct wl_client *c, struct wl_resource *r, uint32_t m) { (void)c; deco_apply(r, m == ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE); }
static void deco_unset(struct wl_client *c, struct wl_resource *r) { (void)c; deco_apply(r, false); }
static const struct zxdg_toplevel_decoration_v1_interface deco_impl = {destroy, deco_mode, deco_unset};
static void deco_gone(struct wl_resource *r) { Surf *s = wl_resource_get_user_data(r); if (s) s->deco = NULL; }
static void deco_get(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *t) {
	Surf *s = wl_resource_get_user_data(t);
	if (s && s->deco) { wl_resource_post_error(r, ZXDG_TOPLEVEL_DECORATION_V1_ERROR_ALREADY_CONSTRUCTED, "cadre deja demande"); return; }
	struct wl_resource *d = make(c, &zxdg_toplevel_decoration_v1_interface, 1, id, &deco_impl, s, deco_gone);
	if (!d) return;
	if (s) s->deco = d;
	deco_apply(d, false);
}
static const struct zxdg_decoration_manager_v1_interface decoman_impl = {destroy, deco_get};

// --- curseurs, siege -----------------------------------------------------------------------------
static void p_cursor(struct wl_client *c, struct wl_resource *r, uint32_t n, struct wl_resource *sr, int x, int y) {
	(void)r; (void)n;
	if (!pf || wl_resource_get_client(pf->res) != c) return;
	if (!sr) { plat_cursor(-1); return; }
	Surf *s = wl_resource_get_user_data(sr);
	s->cursor = true; cursor_surf = s; hot_x = x; hot_y = y;
	if (s->px) plat_cursor_image(s->px, s->w, s->h, x, y);
}
static void shape_set(struct wl_client *c, struct wl_resource *r, uint32_t n, uint32_t v) {
	(void)r; (void)n;
	if (!pf || wl_resource_get_client(pf->res) != c) return;
	static const uint8_t k[] = {[4] = CUR_HAND, [6] = CUR_WAIT, [7] = CUR_CROSS, [8] = CUR_CROSS, [9] = CUR_TEXT, [10] = CUR_TEXT, [13] = CUR_MOVE, [14] = CUR_NO, [15] = CUR_NO, [16] = CUR_HAND, [17] = CUR_HAND,
		[18] = CUR_H, [19] = CUR_V, [20] = CUR_D2, [21] = CUR_D1, [22] = CUR_V, [23] = CUR_D1, [24] = CUR_D2, [25] = CUR_H, [26] = CUR_H, [27] = CUR_V, [28] = CUR_D2, [29] = CUR_D1, [30] = CUR_H, [31] = CUR_V, [32] = CUR_MOVE, [34] = 0};
	plat_cursor(v < sizeof k ? k[v] : CUR_ARROW);
}
static const struct wp_cursor_shape_device_v1_interface shape_impl = {destroy, shape_set};
static void shape_get(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *p) { (void)p; make(c, &wp_cursor_shape_device_v1_interface, wl_resource_get_version(r), id, &shape_impl, NULL, NULL); }
static const struct wp_cursor_shape_manager_v1_interface shapeman_impl = {destroy, shape_get, shape_get};

static const struct wl_pointer_interface pointer_impl = {p_cursor, destroy};
static const struct wl_keyboard_interface keyboard_impl = {destroy};
static void seat_pointer(struct wl_client *c, struct wl_resource *r, uint32_t id) {
	struct wl_resource *p = make(c, &wl_pointer_interface, wl_resource_get_version(r), id, &pointer_impl, NULL, unlink_res);
	if (p) wl_list_insert(&pointers, wl_resource_get_link(p));
}
static void seat_keyboard(struct wl_client *c, struct wl_resource *r, uint32_t id) {
	struct wl_resource *k = make(c, &wl_keyboard_interface, wl_resource_get_version(r), id, &keyboard_impl, NULL, unlink_res);
	if (!k) return;
	wl_list_insert(&keyboards, wl_resource_get_link(k));
	wl_keyboard_send_keymap(k, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, keymap_fd, keymap_size);
	if (wl_resource_get_version(k) >= 4) wl_keyboard_send_repeat_info(k, 30, 400);
	if (kf && wl_resource_get_client(kf->res) == c) { Surf *s = kf; kf = NULL; focus(s); }
}
static void seat_touch(struct wl_client *c, struct wl_resource *r, uint32_t id) { (void)c; (void)id; wl_resource_post_error(r, WL_SEAT_ERROR_MISSING_CAPABILITY, "pas d'ecran tactile"); }
static const struct wl_seat_interface seat_impl = {seat_pointer, seat_keyboard, seat_touch, destroy};

// --- presse-papiers : texte, partage avec le bureau et le PC --------------------------------------------
static const char *const mimes[] = {"text/plain;charset=utf-8", "UTF8_STRING", "text/plain", "STRING", "TEXT"};
static void src_offer(struct wl_client *c, struct wl_resource *r, const char *m) {
	(void)c;
	Source *s = wl_resource_get_user_data(r);
	if (s->n < 32 && (s->mime[s->n] = strdup(m))) s->n++;
}
static void src_actions(struct wl_client *c, struct wl_resource *r, uint32_t a) { (void)c; ((Source *)wl_resource_get_user_data(r))->actions = a; }
static const struct wl_data_source_interface src_impl = {src_offer, destroy, src_actions};
static void src_gone(struct wl_resource *r) {
	Source *s = wl_resource_get_user_data(r);
	if (r == source) source = NULL;
	if (r == dnd.src) { dnd.src = NULL; dnd.accepted = false; drag_end(false); }
	for (int i = 0; i < s->n; i++) free(s->mime[i]);
	free(s);
}
static void ddm_source(struct wl_client *c, struct wl_resource *r, uint32_t id) { make(c, &wl_data_source_interface, wl_resource_get_version(r), id, &src_impl, calloc(1, sizeof(Source)), src_gone); }
static void grab_end(bool ok) {
	if (grabclip.fd < 0) return;
	wl_event_source_remove(grabclip.ev); close(grabclip.fd); grabclip.fd = -1;
	if (ok && grabclip.n) {
		Source *q = source ? wl_resource_get_user_data(source) : NULL;
		for (int i = 0; q && i < q->n; i++) if (!strcmp(q->mime[i], "x-kde-passwordManagerHint")) clip_secret = true;
		if (grabclip.files) presse_recevoir(grabclip.files, grabclip.b, grabclip.n); else clip_set(grabclip.b, grabclip.n);
		source_at = clip_serial;
	}
	free(grabclip.b); grabclip.b = NULL; grabclip.n = 0;
}
static int grab_read(int fd, uint32_t mask, void *d) {
	(void)mask; (void)d;
	char b[65536];
	ssize_t n = read(fd, b, sizeof b);
	if (n < 0 && errno == EAGAIN) return 0;
	if (n <= 0 || grabclip.n + n > 4 << 20) { grab_end(n == 0); return 0; }
	char *p = realloc(grabclip.b, grabclip.n + n);
	if (!p) { grab_end(false); return 0; }
	memcpy(p + grabclip.n, b, n);
	grabclip.b = p; grabclip.n += n;
	return 0;
}
// Le presse-papiers n'est lu et change que par l'application au clavier : les autres n'espionnent ni ne remplacent rien.
static bool focused(struct wl_client *c) { return kf && wl_resource_get_client(kf->res) == c; }
static void dev_select(struct wl_client *c, struct wl_resource *r, struct wl_resource *sr, uint32_t n) {
	(void)r; (void)n;
	if (!focused(c)) { if (sr) wl_data_source_send_cancelled(sr); return; }
	if (source && source != sr) wl_data_source_send_cancelled(source);
	source = sr; source_at = clip_serial;
	if (!sr) return;
	Source *s = wl_resource_get_user_data(sr);
	int p[2];
	const char *files = presse_choix(s->mime, s->n), *want = files; // des fichiers d'abord, sinon du texte
	for (int i = 0; !want && i < 5; i++) for (int k = 0; k < s->n; k++) if (!strcmp(s->mime[k], mimes[i])) want = mimes[i];
	if (!want) return;
	grab_end(false);
	if (pipe2(p, O_CLOEXEC | O_NONBLOCK)) return;
	fcntl(p[1], F_SETFL, 0);
	wl_data_source_send_send(sr, want, p[1]);
	close(p[1]);
	grabclip.fd = p[0]; grabclip.who = c; grabclip.files = files;
	grabclip.ev = wl_event_loop_add_fd(loop, p[0], WL_EVENT_READABLE, grab_read, NULL);
}
static void dev_drag(struct wl_client *c, struct wl_resource *r, struct wl_resource *src, struct wl_resource *o, struct wl_resource *icon, uint32_t n) {
	(void)r; (void)o; (void)n;
	// Seulement depuis l'application qui tient la souris.
	if (dnd.on || !held || !pf || wl_resource_get_client(pf->res) != c) { if (src) wl_data_source_send_cancelled(src); return; }
	point(NULL);
	dnd.on = true; dnd.accepted = false; dnd.action = 0; dnd.id++; dnd.src = src; dnd.who = c; dnd.over = NULL;
	dnd.icon = icon ? wl_resource_get_user_data(icon) : NULL;
	if (dnd.icon) { dnd.icon->cursor = false; dnd.shown = rect(0, 0, 0, 0); }
	plat_cursor(CUR_ARROW);
	drag_move();
}
static const struct wl_data_device_interface dev_impl = {dev_drag, dev_select, destroy};
static void ddm_device(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *seat) {
	(void)seat;
	struct wl_resource *d = make(c, &wl_data_device_interface, wl_resource_get_version(r), id, &dev_impl, NULL, unlink_res);
	if (d) wl_list_insert(&devices, wl_resource_get_link(d));
}
static const struct wl_data_device_manager_interface ddm_impl = {.create_data_source = ddm_source, .get_data_device = ddm_device};
// Offre : donnee NULL pour le presse-papiers, numero du glissement sinon.
static struct wl_resource *drag_src(struct wl_resource *offer) { uint32_t id = (uintptr_t)wl_resource_get_user_data(offer); return id && id == dnd.id ? dnd.src : NULL; }
static void of_accept(struct wl_client *c, struct wl_resource *r, uint32_t n, const char *m) {
	(void)c; (void)n;
	struct wl_resource *src = drag_src(r);
	if (!src || !dnd.on) return;
	dnd.accepted = m != NULL;
	wl_data_source_send_target(src, m);
}
static void of_receive(struct wl_client *c, struct wl_resource *r, const char *m, int fd) { // ecrit par un processus copie : le lecteur peut etre lent
	if (wl_resource_get_user_data(r)) {
		struct wl_resource *src = drag_src(r);
		if (src) wl_data_source_send_send(src, m, fd);
		close(fd);
		return;
	}
	if (!focused(c)) { close(fd); return; }
	pid_t k = fork();
	if (!k) {
		if (!fork()) {
			const char *t = clip_get();
			size_t n = strlen(t);
			char *f = presse_donnee(m, &n);
			if (f) t = f;
			else if (!strcmp(m, "image/png")) t = (const char *)clip_png(&n);
			signal(SIGPIPE, SIG_DFL);
			fcntl(fd, F_SETFL, 0);
			for (size_t o = 0; t && o < n;) { ssize_t w = write(fd, t + o, n - o); if (w <= 0) break; o += w; }
		}
		_exit(0);
	}
	if (k > 0) waitpid(k, NULL, 0);
	close(fd);
}
static void of_finish(struct wl_client *c, struct wl_resource *r) {
	(void)c;
	struct wl_resource *src = drag_src(r);
	if (src && !dnd.on && wl_resource_get_version(src) >= 3) wl_data_source_send_dnd_finished(src);
	if (src && !dnd.on) dnd.src = NULL;
}
static void of_actions(struct wl_client *c, struct wl_resource *r, uint32_t a, uint32_t pref) {
	(void)c;
	struct wl_resource *src = drag_src(r);
	if (!src) return;
	uint32_t both = a & ((Source *)wl_resource_get_user_data(src))->actions, act = pref & both ? pref & both : both & -both;
	if (act == dnd.action) return;
	dnd.action = act;
	if (wl_resource_get_version(r) >= 3) wl_data_offer_send_action(r, act);
	if (wl_resource_get_version(src) >= 3) wl_data_source_send_action(src, act);
}
static const struct wl_data_offer_interface offer_impl = {of_accept, of_receive, destroy, of_finish, of_actions};
static void offer_to(Surf *s) {
	struct wl_client *c = wl_resource_get_client(s->res);
	struct wl_resource *d;
	offered = clip_serial;
	if (source && source_at != clip_serial && grabclip.fd < 0) { // copie ailleurs depuis : sans cet avis, elle recollerait son ancien texte
		struct wl_resource *old = source;
		source = NULL;
		wl_data_source_send_cancelled(old);
	}
	if (source && wl_resource_get_client(source) == c) return; // elle garde ses propres formats
	size_t image;
	const unsigned char *png = clip_png(&image);
	if (!*clip_get() && !png) return;
	EACH(d, &devices, s) {
		struct wl_resource *o = make(c, &wl_data_offer_interface, wl_resource_get_version(d), 0, &offer_impl, NULL, NULL);
		if (!o) continue;
		wl_data_device_send_data_offer(d, o);
		if (png) wl_data_offer_send_offer(o, "image/png");
		else if (presse_liste(NULL, NULL)) for (int i = 0; presse_mimes[i]; i++) wl_data_offer_send_offer(o, presse_mimes[i]);
		else for (int i = 0; i < 3; i++) wl_data_offer_send_offer(o, mimes[i]);
		wl_data_device_send_selection(d, o);
	}
}

static bool visible(const struct wl_client *c, const struct wl_global *g, void *d) {
	(void)d;
	return wl_global_get_interface(g) != &wp_viewporter_interface || satellite(c);
}
BIND(b_viewporter, wp_viewporter_interface, &viewporter_impl)
BIND(b_comp, wl_compositor_interface, &compositor_impl)
BIND(b_sub, wl_subcompositor_interface, &subcomp_impl)
BIND(b_base, xdg_wm_base_interface, &base_impl)
BIND(b_deco, zxdg_decoration_manager_v1_interface, &decoman_impl)
BIND(b_shape, wp_cursor_shape_manager_v1_interface, &shapeman_impl)
BIND(b_ddm, wl_data_device_manager_interface, &ddm_impl)
static void b_seat(struct wl_client *c, void *d, uint32_t v, uint32_t id) {
	(void)d;
	struct wl_resource *r = make(c, &wl_seat_interface, v, id, &seat_impl, NULL, NULL);
	if (!r) return;
	wl_seat_send_capabilities(r, WL_SEAT_CAPABILITY_POINTER | WL_SEAT_CAPABILITY_KEYBOARD);
	if (v >= 2) wl_seat_send_name(r, "seat0");
}
static const struct wl_output_interface out_impl = {destroy};
static void out_mode(struct wl_resource *r) {
	if (asleep(r)) return; // vu par gel_update au reveil
	wl_output_send_geometry(r, 0, 0, W * 254 / 960, H * 254 / 960, 0, "BeretOS", "ecran", 0);
	wl_output_send_mode(r, WL_OUTPUT_MODE_CURRENT | WL_OUTPUT_MODE_PREFERRED, W, H, 60000);
	if (wl_resource_get_version(r) >= 2) { wl_output_send_scale(r, 1); wl_output_send_done(r); }
}
static void b_out(struct wl_client *c, void *d, uint32_t v, uint32_t id) {
	(void)d;
	struct wl_resource *r = make(c, &wl_output_interface, v, id, &out_impl, NULL, unlink_res);
	if (!r) return;
	wl_list_insert(&outputs, wl_resource_get_link(r));
	out_mode(r);
}
void way_resized(void) {
	struct wl_resource *r;
	if (!dpy) return;
	dismiss(); // les menus ont ete places pour l'ancienne taille
	wl_resource_for_each(r, &outputs) out_mode(r);
}
static void client_gone(struct wl_listener *l, void *d) { if (d == grabclip.who) grab_end(false); wl_list_remove(&l->link); Client *k; k = wl_container_of(l, k, gone); free(k); }
static void client_new(struct wl_listener *l, void *d) {
	(void)l;
	Client *k = calloc(1, sizeof *k);
	if (!k) return;
	pid_t pid = 0;
	wl_client_get_credentials(d, &pid, NULL, NULL);
	k->group = gel_group(pid);
	k->gone.notify = client_gone;
	wl_client_add_destroy_listener(d, &k->gone);
}
// Visibilite de chaque application, puis gel ou reveil. Un reveil rattrape la taille d'ecran manquee.
static void gel_update(void) {
	Surf *s;
	struct wl_resource *r;
	static uint32_t slept; // groupes figes au tour precedent
	uint32_t still = 0;
	gel_begin();
	wl_list_for_each(s, &surfs, link) {
		struct wl_client *c = wl_resource_get_client(s->res);
		Client *k = client_of(c);
		if (!k || k->group < 0) continue;
		bool keep = (source && wl_resource_get_client(source) == c && source_at == clip_serial) || (dnd.src && wl_resource_get_client(dnd.src) == c) || (dnd.on && dnd.who == c);
		gel_window(k->group, s->win, keep);
	}
	gel_end();
	for (int i = 0; i < 16; i++) still |= gel_frozen(i) << i;
	if (slept & ~still) wl_resource_for_each(r, &outputs) out_mode(r);
	slept = still;
}
static int on_timer(void *d) { (void)d; armed = 0; return 0; }

void way_init(void) {
	const char *path = getenv("BUREAU_WL") ?: "/run/beretos/wl/wayland-0", *dir = getenv("BUREAU_DATA") ?: "/usr/share/beretos";
	struct sockaddr_un a = {.sun_family = AF_UNIX};
	char p[256];
	snprintf(p, sizeof p, "%s", path);
	*strrchr(p, '/') = 0;
	mkdir(p, 0711);
	snprintf(a.sun_path, sizeof a.sun_path, "%s", path);
	unlink(path);
	int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	mode_t m = umask(0177);
	bool ok = !bind(fd, (void *)&a, sizeof a) && !listen(fd, 16);
	umask(m);
	if (!ok) { perror("wayland"); close(fd); return; }
	if (chown(path, 1000, 1000)) {} // les applications tournent sans les droits root
	snprintf(p, sizeof p, "%s/clavier.xkb", dir);
	int kb = open(p, O_RDONLY | O_CLOEXEC);
	struct stat st;
	keymap_fd = memfd_create("clavier", MFD_CLOEXEC | MFD_ALLOW_SEALING);
	if (kb < 0 || fstat(kb, &st) || ftruncate(keymap_fd, st.st_size + 1)) { perror(p); return; }
	keymap_size = st.st_size + 1;
	char *map = mmap(NULL, keymap_size, PROT_WRITE, MAP_SHARED, keymap_fd, 0);
	if (map == MAP_FAILED || read(kb, map, st.st_size) != st.st_size) { perror(p); return; }
	munmap(map, keymap_size); close(kb);
	fcntl(keymap_fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE | F_SEAL_SEAL);
	dpy = wl_display_create();
	loop = wl_display_get_event_loop(dpy);
	wl_display_add_socket_fd(dpy, fd);
	wl_list_init(&surfs); wl_list_init(&pointers); wl_list_init(&keyboards); wl_list_init(&devices); wl_list_init(&outputs);
	wl_display_init_shm(dpy);
	dma_init(dpy);
	wl_global_create(dpy, &wl_compositor_interface, 5, NULL, b_comp);
	wl_global_create(dpy, &wl_subcompositor_interface, 1, NULL, b_sub);
	wl_global_create(dpy, &wl_output_interface, 3, NULL, b_out);
	wl_global_create(dpy, &wl_seat_interface, 7, NULL, b_seat);
	wl_global_create(dpy, &wl_data_device_manager_interface, 3, NULL, b_ddm);
	wl_global_create(dpy, &xdg_wm_base_interface, 3, NULL, b_base);
	wl_global_create(dpy, &zxdg_decoration_manager_v1_interface, 1, NULL, b_deco);
	wl_global_create(dpy, &wp_cursor_shape_manager_v1_interface, 1, NULL, b_shape);
	wl_global_create(dpy, &wp_viewporter_interface, 1, NULL, b_viewporter);
	wl_display_set_global_filter(dpy, visible, NULL);
	static struct wl_listener l = {.notify = client_new};
	wl_display_add_client_created_listener(dpy, &l);
	timer = wl_event_loop_add_timer(loop, on_timer, NULL);
}
int way_fd(void) { return dpy ? wl_event_loop_get_fd(loop) : -1; }
void way_handle(void) { if (dpy) wl_event_loop_dispatch(loop, 0); }

// Programme .NET (formulaires) : la demande de fermeture lui parvient (WM_DELETE_WINDOW), il peut proposer
// d'enregistrer. Une deuxieme demande, sans qu'il ait ferme ni ouvert de boite entre-temps, propose l'arret force.
static int ask_box;
static pid_t ask_pid;
static bool force(void *arg, bool ok) {
	(void)arg;
	Surf *s;
	if (ok) wl_list_for_each(s, &surfs, link) { // toujours la ?
		pid_t p = 0;
		wl_client_get_credentials(wl_resource_get_client(s->res), &p, NULL, NULL);
		if (p == ask_pid && s->win) { kill(p, SIGKILL); break; } // le serveur X part, le programme avec lui
	}
	return true;
}
static bool closing(Win *w) { // l'application decide
	Surf *s = w->ext;
	gel_wake(w);
	if (!s || !s->top) return !s;
	if (satellite(wl_resource_get_client(s->res))) {
		if (s->asked && now() - s->asked > 2 && !dialog_alive(ask_box)) {
			char t[400];
			wl_client_get_credentials(wl_resource_get_client(s->res), &ask_pid, NULL, NULL);
			snprintf(t, sizeof t, "« %.40s » ne s'est pas fermé. Il travaille encore, ou ne répond plus.\n\nLe travail non enregistré sera perdu.", s->title);
			Dialog d = {.title = "Forcer l'arrêt", .icon = I_APP, .text = t, .progress = -1, .ok = "Forcer l'arrêt", .cancel = "Attendre", .done = force};
			ask_box = dialog_open(&d);
			return false;
		}
		if (!s->asked) s->asked = now();
	}
	xdg_toplevel_send_close(s->top);
	return false;
}
const App way_app = {.draw = draw, .key = on_key, .closing = closing};

// A chaque tour de boucle : focus, tailles voulues, rythme d'affichage (60 images par seconde au plus).
void way_sync(void) {
	static double next, lazy; // prochaine image : grille de 1/60 s, sans derive ; lazy : celle des fenetres entierement recouvertes
	Surf *s;
	if (!dpy) return;
	gel_update();
	if (wl_list_empty(&surfs)) { pf = kf = NULL; wl_display_flush_clients(dpy); return; }
	Win *top = wm_top();
	focus(top && top->ext ? top->ext : NULL);
	if (npop && root_win(popups[0]) != top) dismiss();
	if (kf && offered != clip_serial) offer_to(kf);
	double t = now();
	bool due = false, later = false, rested = false, sent = false, ready = plat_ready(), can = ready && t >= next - 0.001;
	wl_list_for_each(s, &surfs, link) {
		if (asleep(s->res)) continue;
		if (s->win && (s->acked == s->serial || !s->serial)) { // une demande a la fois
			Rect c = wm_content(s->win);
			bool act = s->win == top, max = s->win->max, full = s->win->full;
			if (c.w != s->cw || c.h != s->ch || act != s->act || max != s->max || full != s->full || !s->serial) {
				s->cw = c.w; s->ch = c.h; s->act = act; s->max = max; s->full = full;
				configure(s);
			}
		}
		int x, y;
		if (wl_list_empty(&s->frames) || (!s->cursor && s->px && !origin(s, &x, &y))) continue; // reduite : elle se repose
		// Entierement recouverte : deux images par seconde au lieu de 60. Pas zero : des applications attendent cette reponse pour vivre.
		Win *in = s->cursor ? NULL : root_win(s);
		if (in && gel_hidden(in)) {
			if (!ready || t < lazy - 0.001) { later = true; continue; }
			rested = true;
		} else if (!can) { due = true; continue; }
		else sent = true;
		struct wl_resource *f, *g;
		wl_resource_for_each_safe(f, g, &s->frames) { wl_callback_send_done(f, ms()); wl_resource_destroy(f); }
	}
	if (rested) lazy = t + 0.5;
	if (sent) { next += 1.0 / 60; if (next < t) next = t + 1.0 / 60; }
	// Ecran eteint et personne a distance : aucun reveil, l'application dort avec nous.
	if ((due || later) && (ready || plat_live())) {
		double at = due ? ready ? next : t + 0.008 : fmax(lazy, t + 0.008);
		if (!armed || at < armed - 0.001) { armed = at; wl_event_source_timer_update(timer, imax(1, lround((at - t) * 1000))); }
	}
	wl_display_flush_clients(dpy);
}
