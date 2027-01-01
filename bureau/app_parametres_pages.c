// Les pages de Parametres. Les valeurs sont lues a l'entree de la page puis toutes les 2 s tant qu'elle est visible.
#include "app_parametres.h"
#include "gel.h"
#include "son.h"
#include <glob.h>
#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <time.h>
#include <xkbcommon/xkbcommon-keysyms.h>

static const char *const looks[] = {"Sombre", "Clair"}, *const kbds[] = {"AZERTY", "QWERTY"}, *const modes[] = {"Silencieux", "Équilibré", "Performance"};
static const int delays[] = {1, 5, 10, 30, 0};
static const char *const delay_names[] = {"1 min", "5 min", "10 min", "30 min", "Jamais"};

// --- lecture de la machine -----------------------------------------------------------------------
static void lire(const char *path, char *b, size_t n) { read_file(path, b, n); b[strcspn(b, "\n")] = 0; }
static struct { char name[16], ip[24], mask[24], mac[20], gw[24]; bool wifi, up; long speed; unsigned long long rx, tx; } net[4];
static int nnet;
static char dns[96], ssid[72];
static struct { char what[12], name[96]; } devs[32];
static int ndevs;
static char screens[4][96];
static int nscreens;
static struct { const char *label; char path[20]; unsigned long long size, used; } disks[4];
static int ndisks;
static char nom[32], keys_[8][96]; // nom : champ de la page Comptes
static bool nom_edit;
static int nkeys_;
static bool ssh_on;
static struct { char host[64], board[96], bios[64], gpu[40], kernel[64]; int threads; } hw;

static void read_net(void) {
	nnet = 0;
	DIR *d = opendir("/sys/class/net");
	for (struct dirent *e; d && (e = readdir(d)) && nnet < 4;) {
		char p[128], b[64];
		if (e->d_name[0] == '.' || strlen(e->d_name) >= sizeof net->name) continue;
		snprintf(p, sizeof p, "/sys/class/net/%s/device", e->d_name);
		if (access(p, F_OK)) continue; // cartes physiques seulement
		typeof(net[0]) *n = &net[nnet++];
		memset(n, 0, sizeof *n);
		snprintf(n->name, sizeof n->name, "%s", e->d_name);
		snprintf(p, sizeof p, "/sys/class/net/%s/phy80211", e->d_name);
		n->wifi = !access(p, F_OK) || e->d_name[0] == 'w';
		snprintf(p, sizeof p, "/sys/class/net/%s/address", e->d_name); lire(p, n->mac, sizeof n->mac);
		snprintf(p, sizeof p, "/sys/class/net/%s/carrier", e->d_name); lire(p, b, sizeof b); n->up = b[0] == '1';
		snprintf(p, sizeof p, "/sys/class/net/%s/speed", e->d_name); lire(p, b, sizeof b); n->speed = atol(b);
		snprintf(p, sizeof p, "/sys/class/net/%s/statistics/rx_bytes", e->d_name); lire(p, b, sizeof b); n->rx = strtoull(b, NULL, 10);
		snprintf(p, sizeof p, "/sys/class/net/%s/statistics/tx_bytes", e->d_name); lire(p, b, sizeof b); n->tx = strtoull(b, NULL, 10);
	}
	if (d) closedir(d);
	struct ifaddrs *ifa;
	if (!getifaddrs(&ifa)) {
		for (struct ifaddrs *i = ifa; i; i = i->ifa_next) {
			if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET) continue;
			for (int k = 0; k < nnet; k++) if (!strcmp(net[k].name, i->ifa_name)) {
				inet_ntop(AF_INET, &((struct sockaddr_in *)i->ifa_addr)->sin_addr, net[k].ip, sizeof net[k].ip);
				if (i->ifa_netmask) inet_ntop(AF_INET, &((struct sockaddr_in *)i->ifa_netmask)->sin_addr, net[k].mask, sizeof net[k].mask);
			}
		}
		freeifaddrs(ifa);
	}
	char r[4096];
	read_file("/proc/net/route", r, sizeof r);
	for (char *l = strchr(r, '\n'); l && l[1]; l = strchr(l + 1, '\n')) {
		char name[16];
		unsigned dst, gw;
		if (sscanf(l + 1, "%15s %x %x", name, &dst, &gw) != 3 || dst) continue;
		for (int k = 0; k < nnet; k++) if (!strcmp(net[k].name, name)) { struct in_addr a = {gw}; inet_ntop(AF_INET, &a, net[k].gw, sizeof net[k].gw); }
	}
	read_file("/etc/resolv.conf", r, sizeof r);
	dns[0] = 0;
	for (char *l = r; l; l = strchr(l, '\n'), l = l ? l + 1 : NULL) {
		char a[48];
		if (sscanf(l, "nameserver %47s", a) == 1 && strlen(dns) + strlen(a) + 3 < sizeof dns) { if (dns[0]) strcat(dns, ", "); strcat(dns, a); }
	}
	ssid[0] = 0;
	lire("/run/beretos/wifi.nom", ssid, sizeof ssid);
}
static void read_devices(void) {
	static char b[16384];
	ndevs = nscreens = 0;
	read_file("/proc/bus/input/devices", b, sizeof b);
	for (char *s = b, *e; s && *s; s = e ? e + 2 : NULL) {
		e = strstr(s, "\n\n");
		if (e) *e = 0;
		char *n = strstr(s, "N: Name=\""), *h = strstr(s, "H: Handlers=");
		const char *what = !h ? NULL : strstr(h, "mouse") ? "Souris" : strstr(h, "sysrq") ? "Clavier" : NULL;
		for (int i = 0; n && what && i < ndevs; i++) // le meme appareil declare deux fois
			if (!strncmp(devs[i].name, n + 9, strlen(devs[i].name)) && !strcmp(devs[i].what, what)) what = NULL;
		if (n && what && ndevs < 32) {
			snprintf(devs[ndevs].what, sizeof devs->what, "%s", what);
			snprintf(devs[ndevs++].name, sizeof devs->name, "%.*s", (int)strcspn(n + 9, "\"\n"), n + 9);
		}
		if (!e) break;
	}
	DIR *d = opendir("/sys/bus/usb/devices");
	for (struct dirent *e; d && (e = readdir(d)) && ndevs < 32;) {
		char p[300], cls[8], name[96];
		if (e->d_name[0] == '.' || strchr(e->d_name, ':') || !isdigit((unsigned char)e->d_name[0])) continue;
		snprintf(p, sizeof p, "/sys/bus/usb/devices/%s/bDeviceClass", e->d_name); lire(p, cls, sizeof cls);
		snprintf(p, sizeof p, "/sys/bus/usb/devices/%s/product", e->d_name); lire(p, name, sizeof name);
		if (!name[0] || !strcmp(cls, "09")) continue; // concentrateurs
		snprintf(devs[ndevs].what, sizeof devs->what, "USB");
		snprintf(devs[ndevs++].name, sizeof devs->name, "%s", name);
	}
	if (d) closedir(d);
	d = opendir("/sys/class/drm");
	for (struct dirent *e; d && (e = readdir(d)) && nscreens < 4;) {
		char p[300], s[32], edid[256], name[32] = "";
		const char *port = strchr(e->d_name, '-');
		if (strncmp(e->d_name, "card", 4) || !port) continue;
		snprintf(p, sizeof p, "/sys/class/drm/%s/status", e->d_name); lire(p, s, sizeof s);
		if (strcmp(s, "connected")) continue;
		snprintf(p, sizeof p, "/sys/class/drm/%s/edid", e->d_name);
		if (read_file(p, edid, sizeof edid) >= 126)
			for (int at = 54; at <= 108; at += 18) // descripteur 0xFC : le nom du moniteur
				if (!edid[at] && !edid[at + 1] && (uint8_t)edid[at + 3] == 0xfc) snprintf(name, sizeof name, "%.*s", (int)strcspn(edid + at + 5, "\n"), edid + at + 5);
		snprintf(screens[nscreens++], sizeof *screens, "%s (%s)", name[0] ? name : "Moniteur", port + 1);
	}
	if (d) closedir(d);
}
static void disk(const char *label, const char *path) {
	struct statvfs v;
	struct stat a, b;
	char up[64];
	snprintf(up, sizeof up, "%s/..", path);
	if (ndisks == 4 || stat(path, &a) || (strcmp(path, "/") && (stat(up, &b) || a.st_dev == b.st_dev)) || statvfs(path, &v)) return;
	disks[ndisks].label = label;
	snprintf(disks[ndisks].path, sizeof disks->path, "%s", path);
	disks[ndisks].size = (unsigned long long)v.f_blocks * v.f_frsize;
	disks[ndisks].used = (unsigned long long)(v.f_blocks - v.f_bfree) * v.f_frsize;
	ndisks++;
}
static bool running(const char *comm) {
	bool on = false;
	DIR *d = opendir("/proc");
	for (struct dirent *e; d && !on && (e = readdir(d));) {
		if (!isdigit((unsigned char)e->d_name[0])) continue;
		char p[300], b[32];
		snprintf(p, sizeof p, "/proc/%s/comm", e->d_name); lire(p, b, sizeof b);
		on = !strcmp(b, comm);
	}
	if (d) closedir(d);
	return on;
}
static void read_keys(void) { // cles autorisees a ouvrir une session a distance
	static char b[8192];
	char now_[16];
	time_t t = time(NULL);
	strftime(now_, sizeof now_, "%Y%m%d%H%M", gmtime(&t));
	nkeys_ = 0;
	for (int f = 0; f < 2; f++) { // celles de l'image, puis celles de beretos-acces, avec leur role et leur fin
		read_file(f ? "/data/beretos/authorized_keys" : "/etc/ssh/authorized_keys", b, sizeof b);
		for (char *l = strtok(b, "\n"); l && nkeys_ < 8; l = strtok(NULL, "\n")) {
			char type[32], who[64] = "", role[40] = "admin", *k = strstr(l, "ssh-"), *e = strstr(l, "expiry-time=\""), *m = strstr(l, " beretos:");
			if (l[0] == '#' || !k || sscanf(k, "%31s %*s %63[^\n]", type, who) < 1) continue;
			if (e && strncmp(e + 13, now_, 12) <= 0) continue; // termine : sshd le refuse deja
			if (m) sscanf(m, " beretos:%63[^:]:%39s", who, role);
			else if (k != l) snprintf(role, sizeof role, "limité à la main");
			if (e) snprintf(keys_[nkeys_++], sizeof *keys_, "%s|%s, jusqu'au %.2s/%.2s à %.2s:%.2s UTC", who, role, e + 19, e + 17, e + 21, e + 23);
			else snprintf(keys_[nkeys_++], sizeof *keys_, "%s|%s", who[0] ? who : "Clé sans nom", role);
		}
	}
}
static void read_hw(void) {
	struct utsname u;
	uname(&u);
	snprintf(hw.kernel, sizeof hw.kernel, "Linux %.50s", u.release);
	snprintf(hw.host, sizeof hw.host, "%.60s", u.nodename);
	char v[48], n[48], a[16], b[16];
	lire("/sys/class/dmi/id/sys_vendor", v, sizeof v); lire("/sys/class/dmi/id/product_name", n, sizeof n);
	snprintf(hw.board, sizeof hw.board, "%s %s", v, n);
	lire("/sys/class/dmi/id/bios_version", hw.bios, sizeof hw.bios);
	lire("/sys/class/drm/card0/device/vendor", a, sizeof a); lire("/sys/class/drm/card0/device/device", b, sizeof b);
	hw.gpu[0] = 0;
	if (a[0]) snprintf(hw.gpu, sizeof hw.gpu, "%s (%s:%s)", !strcmp(a, "0x8086") ? "Intel intégrée" : "Puce graphique", a + 2, b + 2);
	hw.threads = sysconf(_SC_NPROCESSORS_ONLN);
}

// --- mises a jour : beretos-maj fait le travail, le redemarrage n'arrive qu'apres accord -----------
static char maj_new[64], maj_old[64];
static bool maj_busy, maj_checking, apps_busy;
static void maj_state(char *out, int status, int arg) {
	(void)status; (void)arg;
	maj_checking = false;
	maj_new[0] = maj_old[0] = 0;
	const char *p;
	if (out && (p = strstr(out, "nouvelle="))) sscanf(p + 9, "%63[^\n]", maj_new);
	if (out && (p = strstr(out, "precedente="))) sscanf(p + 11, "%63[^\n]", maj_old);
	params_redraw();
}
static void maj_scan(void) { if (maj_checking) return; maj_checking = true; job_run((const char *const[]){"beretos-maj", "etat", NULL}, maj_state, 0); }
static bool maj_reboot(void *arg, bool ok) {
	(void)arg;
	if (ok) power_ask(1);
	return true;
}
static void maj_ready(char *out, int status, int arg) {
	maj_busy = false;
	params_redraw();
	Dialog d = {.title = arg == ZP_MAJ ? "Mise à jour" : "Version précédente", .img = "systeme", .progress = -1, .ok = "Fermer"};
	char t[256];
	if (status) {
		snprintf(t, sizeof t, "Rien n'a été changé.\n%.180s", out && out[0] ? out : "La commande a échoué.");
		d.text = t;
	} else {
		d.text = arg == ZP_MAJ ? "La nouvelle version est prête. Elle sera d'abord essayée : si elle ne démarre pas bien, l'ancienne revient au redémarrage suivant.\nVos fichiers ne changent pas."
			: "La version précédente est prête. Vos fichiers ne changent pas.";
		d.ok = "Redémarrer"; d.cancel = "Plus tard"; d.done = maj_reboot;
	}
	dialog_open(&d);
	maj_scan();
}
static void apps_updated(char *out, int status, int arg) {
	(void)arg;
	apps_busy = false;
	const char *why = strstr(out, "! ");
	char t[160];
	snprintf(t, sizeof t, "%.*s", why ? (int)strcspn(why + 2, "\n") : 40, why ? why + 2 : status ? "Voir le Magasin." : "Tout est à jour.");
	toast(I_APP, status ? "Mise à jour impossible" : "Applications à jour", t);
	params_redraw();
}
static void synced(char *out, int status, int arg) {
	(void)out; (void)arg;
	toast(I_CLOCK, status ? "Heure non synchronisée" : "Heure synchronisée", status ? "Aucun serveur de temps n'a répondu." : "L'horloge est à jour.");
	params_redraw();
}
// --- entree et mesure ----------------------------------------------------------------------------
void pages_tick(int pg) {
	if (pg == PG_RESEAU || pg == PG_ETHERNET) read_net();
	if (pg == PG_APPAREILS || pg == PG_ECRAN) read_devices();
	if (pg == PG_INSTALLEES) applis_tick();
}
// Voyant de la machine (beretos-led) : la carte n'apparait que s'il existe
static const char *const voyant_noms[] = {"Éteint", "Blanc", "Bleu", "Vert", "Jamais"}, *const voyant_vals[] = {"auto", "blanc", "bleu", "vert", "non"};
static int voyant = -2; // -2 : pas de voyant ; -1 : autre couleur, choisie en ligne de commande
static void voyant_lire(void) {
	glob_t g;
	voyant = -2;
	if (!glob("/sys/bus/wmi/drivers/beretos_led/*/ring", 0, NULL, &g)) {
		char s[2048] = "\n", v[16] = "auto", *q;
		read_file("/data/beretos/options", s + 1, sizeof s - 1);
		if ((q = strstr(s, "\nled="))) sscanf(q + 5, "%15s", v);
		voyant = -1;
		for (int i = 0; i < 5; i++) if (!strcmp(v, voyant_vals[i])) voyant = i;
	}
	globfree(&g);
}
void pages_enter(int pg) {
	pages_tick(pg);
	if (pg == PG_STOCKAGE) { ndisks = 0; disk("Disque de données", "/data"); disk("Second disque", "/mnt/bulk"); disk("Système (en mémoire)", "/"); disk("Conteneurs", "/var/lib/containers"); }
	nom_edit = false;
	if (pg == PG_COMPTES) { read_keys(); snprintf(nom, sizeof nom, "%s", compte); }
	if (pg == PG_SECU) { read_keys(); ssh_on = running("sshd"); }
	if (pg == PG_APROPOS) read_hw();
	if (pg == PG_ALIM) voyant_lire();
	if (pg == PG_SON) sound_scan();
	if (pg == PG_MAJ || pg == PG_SYSTEME) maj_scan();
}

// --- compte ---------------------------------------------------------------------------------------
static bool nom_ok(void) { return nom[strspn(nom, " ")] && strcmp(nom, compte); }
static void nom_save(void) {
	char *s = nom + strspn(nom, " ");
	size_t n = strlen(s);
	while (n && s[n - 1] == ' ') s[--n] = 0;
	if (n) snprintf(compte, sizeof compte, "%s", s);
	snprintf(nom, sizeof nom, "%s", compte);
	nom_edit = false;
	config_save();
	wm_damage_all(); // le menu Démarrer le montre aussi
}
bool pages_key(int pg, Key k) {
	if (pg != PG_COMPTES || !nom_edit) return false;
	if (k.sym == XKB_KEY_Escape) { snprintf(nom, sizeof nom, "%s", compte); nom_edit = false; return true; }
	if (k.sym == XKB_KEY_Return || k.sym == XKB_KEY_KP_Enter) { nom_save(); return true; }
	return field_key(nom, sizeof nom, k);
}

// --- son : curseur -------------------------------------------------------------------------------
static Rect slider;
static bool sliding;
void son_mouse(int x, int y, int what) {
	if (what == MS_DOWN) sliding = inside(rect(slider.x - 10, slider.y - 12, slider.w + 20, slider.h + 24), x, y);
	if (!sliding || !slider.w) return;
	sound_set(iclamp((x - slider.x) * 100 / slider.w, 0, 100), false);
	if (what == MS_UP) sliding = false;
}

// --- dessin --------------------------------------------------------------------------------------
static void go_card(Page *p, int ic, const char *title, const char *sub, int to) { p_card(p, ic, title, sub, ZP_GO, to, 1); }
static void meter(Rect r, double part) {
	fill_round(r, 3, C_ALL, T.line);
	int f = r.w * part;
	if (f >= 6) fill_round(rect(r.x, r.y, imin(f, r.w), r.h), 3, C_ALL, part > 0.9 ? T.warn : T.accent);
}
static void preview(Page *p, Rect r, bool light) { // vignette d'un bureau dans ce theme
	bool hov = p_zone(p, r, ZP_THEME, light);
	fill_round(r, 8, C_ALL, light ? 0xffd5d9de : 0xff1b1e22);
	fill_round(rect(r.x + 24, r.y + 14, r.w - 56, r.h - 42), 4, C_ALL, light ? 0xfffbfbfb : 0xff2b2b2b);
	fill(rect(r.x + 24, r.y + 24, r.w - 56, 1), light ? 0xffe0e0e0 : 0xff454545);
	fill_round(rect(r.x, r.y + r.h - 18, r.w, 18), 8, C_BL | C_BR, light ? 0xfff3f3f3 : 0xff202020);
	for (int i = 0; i < 5; i++) fill_round(rect(r.x + r.w / 2 - 34 + i * 14, r.y + r.h - 14, 9, 9), 2, C_ALL, 0xff8a9096);
	if (theme_light == light) { stroke_round(rect(r.x - 3, r.y - 3, r.w + 6, r.h + 6), 10, T.accent); stroke_round(rect(r.x - 2, r.y - 2, r.w + 4, r.h + 4), 9, T.accent); }
	else stroke_round(r, 8, hov ? T.text : T.edge);
	text(rect(r.x, r.y + r.h + 6, r.w, 20), CENTER, theme_light == light ? F_BOLD : F_REG, 13, T.text, light ? "Clair" : "Sombre");
}
static const char *uptime_text(void) {
	static char b[48];
	snprintf(b, sizeof b, "%d j %d h %d min", (int)sys.uptime / 86400, (int)sys.uptime % 86400 / 3600, (int)sys.uptime % 3600 / 60);
	return b;
}
static const char *delay_text(void) {
	static char b[48];
	if (!sleep_min) return "L'écran reste allumé";
	snprintf(b, sizeof b, "Après %d min sans activité", sleep_min);
	return b;
}
static int delay_index(void) { for (int i = 0; i < 5; i++) if (delays[i] == sleep_min) return i; return -1; }

void pages_draw(Page *p, int pg) {
	char a[160], b[96], c[48];
	Rect r;
	switch (pg) {
	case PG_SYSTEME: {
		// l'entete de Windows : la machine a gauche, l'etat des mises a jour a droite
		r = rect(p->x, p->y, p->wd, 64);
		fill_round(rect(r.x, r.y + 4, 92, 56), 6, C_ALL, T.pick);
		icon(I_SYSTEM, r.x + 46, r.y + 32, 32, T.text);
		text(rect(r.x + 108, r.y + 10, r.w / 2 - 80, 22), LEFT, F_BOLD, 16, T.text, "BeretOS sur ce PC");
		text(rect(r.x + 108, r.y + 34, r.w / 2 - 80, 20), LEFT, F_REG, 13, T.dim, sys.version);
		if (p->wd > 520) {
			Rect m = rect(r.x + r.w - 260, r.y + 6, 260, 52);
			if (ui_zone(m, ZP_GO, PG_MAJ)) fill_round(m, 6, C_ALL, T.hover);
			icon(I_SYNC, m.x + 24, m.y + 26, 24, T.text);
			text(rect(m.x + 48, m.y + 6, m.w - 52, 20), LEFT, F_BOLD, 14, T.text, "Mises à jour");
			text(rect(m.x + 48, m.y + 27, m.w - 52, 18), LEFT, F_REG, 12, maj_new[0] ? T.text : T.dim, maj_checking ? "Vérification" : maj_new[0] ? "Une version est prête à installer" : "Le système est à jour");
		}
		p->y += 80;
		go_card(p, I_SYSTEM, "Écran", "Résolution, moniteur, mise en veille", PG_ECRAN);
		go_card(p, I_SOUND, "Son", "Volume, sortie audio", PG_SON);
		go_card(p, I_POWER, "Alimentation", "Mode, redémarrer, éteindre", PG_ALIM);
		go_card(p, I_DISK, "Stockage", "Espace utilisé et disponible", PG_STOCKAGE);
		go_card(p, I_APP, "Multitâche", "Applications cachées mises en pause", PG_MULTI);
		go_card(p, I_INFO, "Informations système", "Matériel et version de BeretOS", PG_APROPOS);
		p_card(p, I_LOG, "Journal des événements", "Messages du noyau et des services", ZP_LANCE, 0, 1);
		break;
	}
	case PG_ECRAN:
		p_title(p, "Moniteur");
		snprintf(a, sizeof a, "%d × %d pixels", W, H);
		r = p_card(p, I_SYSTEM, "Résolution d'affichage", "Choisie d'après le moniteur, 1920 × 1200 au plus", 0, 0, 0);
		p_value(r, a);
		for (int i = 0; i < nscreens; i++) p_sub(p, i ? "" : "Moniteur branché", screens[i]);
		p_title(p, "Veille");
		r = p_card(p, I_MOON, "Éteindre l'écran", delay_text(), 0, 0, 0);
		if (p->wd > 620) p_segment(r, delay_names, 5, delay_index(), ZP_VEILLE);
		else { r = p_card(p, -1, "Délai", NULL, 0, 0, 0); p_segment(r, delay_names, 5, delay_index(), ZP_VEILLE); }
		r = p_card(p, I_POWER, "Éteindre l'écran maintenant", "La souris ou le clavier le rallument", 0, 0, 0);
		p_button(r, 0, "Éteindre", B_NORMAL, true, ZP_ETEINDRE, 0);
		break;
	case PG_SON:
		slider = rect(0, 0, 0, 0);
		p_title(p, "Sortie");
		if (!sound_on()) { p_card(p, I_MUTE, "Aucune sortie audio détectée", "Branchez un casque, une enceinte USB ou un écran avec son", 0, 0, 0); break; }
		r = p_card(p, I_SOUND, sound_name(), "Sortie utilisée par les applications", 0, 0, 0);
		p_button(r, 0, "Changer de sortie", B_NORMAL, true, ZP_OUT, 0);
		p_title(p, "Volume");
		r = p_card(p, sound_mute ? I_MUTE : I_SOUND, sound_mute ? "Son coupé" : "Volume", NULL, 0, 0, 0);
		{
			int off = p_button(r, 0, sound_mute ? "Réactiver" : "Couper", B_NORMAL, true, ZP_MUTE, 0);
			snprintf(c, sizeof c, "%d", sound_volume);
			text(rect(r.x + r.w - 16 - off - 36, r.y, 32, r.h), RIGHT, F_REG, 14, T.text, c);
			int x0 = r.x + 180, x1 = r.x + r.w - 16 - off - 52;
			if (x1 > x0 + 40) {
				slider = rect(x0, r.y + r.h / 2 - 2, x1 - x0, 4);
				meter(slider, sound_volume / 100.0);
				int kx = slider.x + slider.w * sound_volume / 100;
				ellipse(kx, slider.y + 2, 10, 10, T.pick);
				ellipse(kx, slider.y + 2, 6, 6, sound_mute ? T.dim : T.accent);
			}
		}
		break;
	case PG_ALIM:
		r = p_card(p, I_BOLT, "Mode d'alimentation", power_mode == 0 ? "Processeur bridé, moins de bruit" : power_mode == 2 ? "Processeur au maximum" : "Compromis entre vitesse et bruit", 0, 0, 0);
		if (p->wd > 560) p_segment(r, modes, 3, power_mode, ZP_MODE);
		else { r = p_card(p, -1, "", NULL, 0, 0, 0); p_segment(r, modes, 3, power_mode, ZP_MODE); }
		go_card(p, I_MOON, "Écran et veille", delay_text(), PG_ECRAN);
		if (voyant > -2) {
			p_title(p, "Voyant de la machine");
			r = p_card(p, I_INFO, "Quand tout va bien", voyant == 4 ? "Reste éteint, même en cas de problème" : "Jaune à surveiller, rouge en cas de problème", 0, 0, 0);
			if (p->wd <= 620) r = p_card(p, -1, "", NULL, 0, 0, 0);
			p_segment(r, voyant_noms, 5, voyant, ZP_VOYANT);
		}
		p_title(p, "Marche et arrêt");
		r = p_card(p, I_POWER, "Alimentation de la machine", "Les conteneurs sont arrêtés proprement", 0, 0, 0);
		{ int off = p_button(r, 0, "Arrêter", B_NORMAL, true, ZP_OFF_, 0); p_button(r, off, "Redémarrer", B_NORMAL, true, ZP_REBOOT, 0); }
		break;
	case PG_STOCKAGE:
		for (int i = 0; i < ndisks; i++) {
			fmt_bytes(b, sizeof b, disks[i].used); fmt_bytes(c, sizeof c, disks[i].size);
			snprintf(a, sizeof a, "%s utilisés sur %s", b, c);
			r = p_card(p, I_DISK, disks[i].label, a, 0, 0, 0);
			if (p->wd > 480) meter(rect(r.x + r.w - 216, r.y + r.h / 2 - 3, 200, 6), disks[i].size ? (double)disks[i].used / disks[i].size : 0);
		}
		if (!ndisks) p_note(p, "Aucun volume lisible.");
		p_title(p, "Gérer");
		p_card(p, I_FOLDER, "Ouvrir les téléchargements", "/data/Téléchargements", ZP_DOSSIER, 0, 1);
		go_card(p, I_APPS, "Applications installées", "Désinstaller ce qui ne sert plus", PG_INSTALLEES);
		p_card(p, I_BOX, "Conteneurs et images", "Ils occupent souvent le plus de place", ZP_LANCE, 1, 1);
		break;
	case PG_MULTI:
		r = p_card(p, I_APP, "Mettre en pause les applications cachées", "Au bout de 30 s, sans son ni activité : plus aucun processeur utilisé", 0, 0, 0);
		p_toggle(r, gel_on, ZP_PAUSE, 0);
		p_title(p, "Fenêtres");
		p_card(p, -1, "Ancrage aux bords et dispositions", "Tirez une fenêtre contre un bord, ou utilisez Super+Z", 0, 0, 0);
		break;
	case PG_APROPOS: {
		fmt_bytes(b, sizeof b, sys.mem_total * 1024.0);
		r = p_card(p, I_SYSTEM, hw.host, hw.board, 0, 0, 0);
		p_button(r, 0, "Copier", B_NORMAL, true, ZP_COPIER, 0);
		bool o1 = !p_open(0);
		p_card(p, I_INFO, "Spécifications de l'appareil", NULL, ZP_OPEN, 0, o1 ? 3 : 2);
		if (o1) {
			p_sub(p, "Processeur", sys.cpu_name);
			snprintf(a, sizeof a, "%d", hw.threads);
			p_sub(p, "Processeurs logiques", a);
			p_sub(p, "Mémoire installée", b);
			if (hw.gpu[0]) p_sub(p, "Puce graphique", hw.gpu);
			if (hw.bios[0]) p_sub(p, "Version du BIOS", hw.bios);
			p_sub(p, "Type du système", "64 bits, x86_64");
		}
		bool o2 = !p_open(1);
		p_card(p, I_APP, "Spécifications de BeretOS", NULL, ZP_OPEN, 1, o2 ? 3 : 2);
		if (o2) {
			p_sub(p, "Version", sys.version);
			p_sub(p, "Noyau", hw.kernel);
			p_sub(p, "Adresse", sys.ip[0] ? sys.ip : "Aucune");
			p_sub(p, "En marche depuis", uptime_text());
		}
		break;
	}
	case PG_APPAREILS:
		p_title(p, "Périphériques branchés");
		for (int i = 0; i < ndevs; i++) p_card(p, !strcmp(devs[i].what, "Clavier") ? I_KEYBOARD : I_DEVICES, devs[i].name, devs[i].what, 0, 0, 0);
		for (int i = 0; i < nscreens; i++) p_card(p, I_SYSTEM, screens[i], "Écran", ZP_GO, PG_ECRAN, 1);
		if (!ndevs && !nscreens) p_note(p, "Aucun périphérique détecté.");
		p_title(p, "Réglages");
		p_card(p, I_KEYBOARD, "Disposition du clavier", kbds[kbd_us], ZP_GO, PG_HEURE, 1);
		break;
	case PG_RESEAU: {
		const char *w = reseau_nom();
		int main_ = -1;
		for (int i = 0; i < nnet; i++) if (net[i].ip[0] && (main_ < 0 || net[i].gw[0])) main_ = i;
		r = rect(p->x, p->y, p->wd, 56);
		icon(main_ >= 0 && net[main_].wifi ? I_WIFI : I_NET, r.x + 28, r.y + 28, 36, sys.online ? T.text : T.dim);
		text(rect(r.x + 64, r.y + 6, r.w - 64, 22), LEFT, F_BOLD, 16, T.text, main_ < 0 ? "Non connecté" : net[main_].wifi ? w ? w : "Wi-Fi" : "Ethernet");
		text(rect(r.x + 64, r.y + 30, r.w - 64, 20), LEFT, F_REG, 13, T.dim, sys.online ? "Connecté à Internet" : main_ >= 0 ? "Réseau local, sans Internet" : "Branchez un câble ou choisissez un réseau Wi-Fi");
		p->y += 72;
		go_card(p, I_WIFI, "Wi-Fi", w ? w : "Choisir un réseau, couper le Wi-Fi", PG_WIFI);
		go_card(p, I_NET, "Ethernet", "Adresse IP, DNS, vitesse du câble", PG_ETHERNET);
		break;
	}
	case PG_ETHERNET: {
		int shown = 0;
		for (int i = 0; i < nnet; i++) {
			if (net[i].wifi) continue;
			shown++;
			p_card(p, I_NET, net[i].name, net[i].up ? "Câble branché" : "Aucun câble", 0, 0, 0);
			snprintf(a, sizeof a, "%ld Mbit/s", net[i].speed);
			if (net[i].up && net[i].speed > 0) p_sub(p, "Vitesse de la liaison", a);
			p_sub(p, "Adresse IPv4", net[i].ip[0] ? net[i].ip : "Aucune");
			if (net[i].mask[0]) p_sub(p, "Masque de sous-réseau", net[i].mask);
			if (net[i].gw[0]) p_sub(p, "Passerelle", net[i].gw);
			if (dns[0] && net[i].gw[0]) p_sub(p, "Serveurs DNS", dns);
			p_sub(p, "Adresse physique (MAC)", net[i].mac);
			fmt_bytes(b, sizeof b, net[i].rx); fmt_bytes(c, sizeof c, net[i].tx);
			snprintf(a, sizeof a, "%s reçus, %s envoyés", b, c);
			p_sub(p, "Depuis le démarrage", a);
		}
		if (!shown) p_note(p, "Aucune carte Ethernet détectée.");
		break;
	}
	case PG_PERSO: {
		p_title(p, "Mode de couleur");
		int w = imin(200, (p->wd - 24) / 2);
		preview(p, rect(p->x + 4, p->y + 4, w, w * 5 / 8), false);
		preview(p, rect(p->x + w + 28, p->y + 4, w, w * 5 / 8), true);
		p->y += w * 5 / 8 + 44;
		r = p_card(p, I_PAINT, "Choisir votre mode", "Fenêtres, barre des tâches, menus et fond d'écran", 0, 0, 0);
		p_segment(r, looks, 2, theme_light, ZP_THEME);
		break;
	}
	case PG_APPLIS:
		go_card(p, I_LIST, "Applications installées", "Voir et désinstaller", PG_INSTALLEES);
		p_card(p, I_APPS, "Magasin", "Installer de nouvelles applications", ZP_LANCE, 2, 1);
		break;
	case PG_COMPTES:
		r = rect(p->x, p->y, p->wd, 72);
		ellipse(r.x + 34, r.y + 36, 30, 30, T.pick);
		icon(I_PERSON, r.x + 34, r.y + 36, 32, T.text);
		text(rect(r.x + 80, r.y + 12, r.w - 80, 26), LEFT, F_BOLD, 18, T.text, compte);
		text(rect(r.x + 80, r.y + 40, r.w - 80, 20), LEFT, F_REG, 13, T.dim, "Compte local, administrateur");
		p->y += 84;
		r = p_card(p, I_RENAME, "Nom du compte", "Paramètres, menu Démarrer", 0, 0, 0);
		{
			int right = p_button(r, 0, "Enregistrer", B_NORMAL, nom_ok(), ZP_NOM_OK, 0), fw = imin(240, r.w - right - 250);
			if (fw > 90) ui_field(rect(r.x + r.w - 16 - right - fw, r.y + (r.h - BTN_H) / 2, fw, BTN_H), "Nom", nom, nom_edit, ZP_NOM, 0);
		}
		p_card(p, I_BOX, "Applications", "Lancées dans un compte à part, sans droits d'administrateur", 0, 0, 0);
		p_title(p, "Connexion à distance (SSH, par clé uniquement)");
		for (int i = 0; i < nkeys_; i++) {
			snprintf(a, sizeof a, "%s", keys_[i]);
			char *s = strchr(a, '|');
			*s++ = 0;
			p_card(p, I_SHIELD, a, s, 0, 0, 0);
		}
		if (!nkeys_) p_note(p, "Aucune clé autorisée : personne ne peut se connecter à distance.");
		break;
	case PG_HEURE: {
		time_t t = time(NULL);
		struct tm tm;
		localtime_r(&t, &tm);
		static const char *const days[] = {"dimanche", "lundi", "mardi", "mercredi", "jeudi", "vendredi", "samedi"};
		static const char *const months[] = {"janvier", "février", "mars", "avril", "mai", "juin", "juillet", "août", "septembre", "octobre", "novembre", "décembre"};
		snprintf(a, sizeof a, "%02d:%02d", tm.tm_hour, tm.tm_min);
		text(rect(p->x + 2, p->y, p->wd, 36), LEFT, F_BOLD, 28, T.text, a);
		snprintf(a, sizeof a, "%s %d %s %d", days[tm.tm_wday], tm.tm_mday, months[tm.tm_mon], tm.tm_year + 1900);
		text(rect(p->x + 2, p->y + 38, p->wd, 22), LEFT, F_REG, 14, T.dim, a);
		p->y += 74;
		const char *tz = getenv("TZ");
		r = p_card(p, I_GLOBE, "Fuseau horaire", "Heure d'été automatique", 0, 0, 0);
		p_value(r, !tz || !strncmp(tz, "CET-1CEST", 9) ? "Paris (UTC+1)" : tz);
		char clk[16];
		lire("/run/beretos/clock", clk, sizeof clk);
		r = p_card(p, I_CLOCK, "Synchroniser l'horloge", !strcmp(clk, "ntp") ? "Réglée au démarrage par Internet (NTP)" : !strcmp(clk, "pc") ? "Réglée au démarrage par le PC" : "Non réglée au démarrage", 0, 0, 0);
		p_button(r, 0, "Synchroniser", B_NORMAL, sys.online, ZP_HEURE, 0);
		p_title(p, "Langue et clavier");
		r = p_card(p, I_GLOBE, "Langue d'affichage", NULL, 0, 0, 0);
		p_value(r, "Français (France)");
		r = p_card(p, I_KEYBOARD, "Disposition du clavier", NULL, 0, 0, 0);
		p_segment(r, kbds, 2, kbd_us, ZP_KBD);
		break;
	}
	case PG_SECU:
		p_title(p, "Sécurité");
		p_card(p, I_SHIELD, "Connexion à distance", ssh_on ? "SSH actif : par clé seulement, mots de passe refusés" : "SSH n'est pas en marche", ZP_GO, PG_COMPTES, 1);
		p_card(p, I_SYNC, "Mises à jour signées", "Une image dont la signature est fausse est refusée", ZP_GO, PG_MAJ, 1);
		p_card(p, I_BOX, "Applications à part", "Elles tournent dans un compte sans droits d'administrateur", 0, 0, 0);
		p_title(p, "Confidentialité");
		r = p_card(p, I_FILE, "Fichiers récents", access("/data/beretos/recents", F_OK) ? "La liste est vide" : "Montrés dans le menu Démarrer", 0, 0, 0);
		p_button(r, 0, "Effacer", B_NORMAL, !access("/data/beretos/recents", F_OK), ZP_RECENTS, 0);
		p_card(p, I_PASTE, "Historique du presse-papiers", "Gardé en mémoire seulement, perdu à l'arrêt (Super+V)", 0, 0, 0);
		break;
	case PG_MAJ: {
		r = rect(p->x, p->y, p->wd, 72);
		ellipse(r.x + 34, r.y + 36, 28, 28, T.pick);
		icon(maj_new[0] ? I_SYNC : I_CHECK, r.x + 34, r.y + 36, 30, T.text);
		const char *v = maj_new + (strncmp(maj_new, "beretos-", 8) ? 0 : 8);
		if (maj_new[0]) snprintf(a, sizeof a, "La version %s est disponible", v); else snprintf(a, sizeof a, "Vous êtes à jour");
		text(rect(r.x + 76, r.y + 12, r.w - 280, 24), LEFT, F_BOLD, 18, T.text, maj_checking ? "Vérification" : a);
		snprintf(b, sizeof b, "Version actuelle : %s", sys.version);
		text(rect(r.x + 76, r.y + 40, r.w - 76, 20), LEFT, F_REG, 13, T.dim, b);
		if (maj_new[0]) { snprintf(c, sizeof c, "Installer la %s", v); p_button(r, -16, c, B_PRIMARY, !maj_busy, ZP_MAJ, 0); }
		else p_button(r, -16, "Rechercher", B_PRIMARY, !maj_checking && !maj_busy, ZP_VERIFIER, 0);
		p->y += 88;
		if (maj_old[0]) {
			r = p_card(p, I_RESTOREF, "Version précédente", strcmp(maj_old, "inconnue") ? maj_old : "Gardée sur le disque", 0, 0, 0);
			p_button(r, 0, "Revenir", B_NORMAL, !maj_busy, ZP_RETOUR, 0);
		}
		r = p_card(p, I_APPS, "Mettre à jour les applications", sys.online ? "Toutes celles installées par le Magasin" : "Pas d'Internet", 0, 0, 0);
		p_button(r, 0, apps_busy ? "En cours" : "Mettre à jour", B_NORMAL, sys.online && !apps_busy, ZP_APPMAJ, 0);
		break;
	}
	}
}

void pages_action(Win *w, int id, int arg) {
	nom_edit = id == ZP_NOM;
	if (id == ZP_NOM_OK) nom_save();
	if (id == ZP_THEME) theme_set(arg);
	if (id == ZP_KBD) { kbd_us = arg; plat_layout(arg); }
	if (id == ZP_MODE) power_mode_set(arg);
	if (id == ZP_VEILLE) sleep_min = delays[arg];
	if (id == ZP_PAUSE) gel_on = !gel_on;
	if (id == ZP_THEME || id == ZP_KBD || id == ZP_MODE || id == ZP_VEILLE || id == ZP_PAUSE) { config_save(); wm_damage_all(); }
	if (id == ZP_ETEINDRE) want_nap = true;
	if (id == ZP_VOYANT) { voyant = arg; job_run((const char *const[]){"beretos-options", "led", voyant_vals[arg], NULL}, NULL, 0); wm_damage_all(); }
	if (id == ZP_MUTE) sound_set(sound_volume, !sound_mute);
	if (id == ZP_OUT) sound_next();
	if (id == ZP_DOSSIER) { fichiers_dir("/data/Téléchargements"); }
	if (id == ZP_LANCE) wm_launch(arg == 0 ? &app_journal : arg == 1 ? &app_conteneurs : &app_magasin);
	if (id == ZP_COPIER) {
		char t[600], m[32];
		fmt_bytes(m, sizeof m, sys.mem_total * 1024.0);
		int n = snprintf(t, sizeof t, "Appareil : %s (%s)\nProcesseur : %s\nMémoire : %s\nBeretOS : %s\nNoyau : %s\n", hw.host, hw.board, sys.cpu_name, m, sys.version, hw.kernel);
		clip_set(t, imin(n, sizeof t - 1));
		toast(I_INFO, "Informations copiées", "Collez-les où vous voulez.");
	}
	if (id == ZP_REBOOT || id == ZP_OFF_) power_ask(id == ZP_OFF_ ? 2 : 1); // comme Demarrer
	if ((id == ZP_MAJ || id == ZP_RETOUR) && !maj_busy) {
		maj_busy = true;
		job_run((const char *const[]){"beretos-maj", id == ZP_MAJ ? "essai" : "retour", NULL}, maj_ready, id);
	}
	if (id == ZP_VERIFIER) maj_scan();
	if (id == ZP_APPMAJ && !apps_busy) {
		apps_busy = true;
		job_run((const char *const[]){"atelier", "magasin", "maj", NULL}, apps_updated, 0);
	}
	if (id == ZP_HEURE) job_run((const char *const[]){"timeout", "15", "ntpd", "-n", "-q", "-p", "pool.ntp.org", NULL}, synced, 0);
	if (id == ZP_RECENTS) unlink("/data/beretos/recents");
	(void)w;
}
