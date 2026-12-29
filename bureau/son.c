// Son : sortie (PC connecte, ecran, casque, USB) et volume. Le mixage est fait par alsa-lib dans les applications ;
// ici on choisit la carte, on ouvre ses volumes materiels et on regle un volume logiciel commun.
// Avec snd-aloop, les applications jouent toujours dans la carte en boucle : un fil la capte et l'envoie au PC,
// ou la recopie vers la vraie sortie. La sortie change donc en cours de lecture, sans que rien s'en apercoive.
#include "bureau.h"
#include "son.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sound/asound.h>

enum { USB, JACK, SCREEN, KINDS, PC = KINDS };
static const char *const names[] = {"USB", "Prise casque", "Écran", "Ce PC"};
static struct { int card, dev; bool there, plugged; } out[KINDS];
static int cur = -1, last = -2, last_card = -1, boucle = -1; // boucle : carte snd-aloop
static bool remote, here; // un PC ecoute ; mais l'utilisateur a choisi le mini PC
int sound_volume = 50, sound_want = -1; // want : sortie locale choisie, -1 automatique
bool sound_mute;

// --- le fil qui fait suivre le son ------------------------------------------------
static struct { int loop, card, dev; bool pc; } route = {-1, -1, -1, false}; // sous rm
static pthread_mutex_t rm = PTHREAD_MUTEX_INITIALIZER;
static int reveil = -1;
#define FAUX 99 // essais sans carte : BUREAU_SON est un tube de PCM 48 kHz stereo

static void params(struct snd_pcm_hw_params *p, int param, int v) {
	if (param <= SNDRV_PCM_HW_PARAM_LAST_MASK) {
		struct snd_mask *m = &p->masks[param - SNDRV_PCM_HW_PARAM_FIRST_MASK];
		memset(m, 0, sizeof *m);
		m->bits[v >> 5] = 1u << (v & 31);
	} else p->intervals[param - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL] = (struct snd_interval){.min = v, .max = v, .integer = 1};
}
// Ouvre un PCM en 48 kHz stereo, periodes de 10 ms, le plus grand tampon possible.
static int pcm_open(int card, int dev, bool play, int format) {
	char path[40];
	snprintf(path, sizeof path, "/dev/snd/pcmC%dD%d%c", card, dev, play ? 'p' : 'c');
	int fd = open(path, (play ? O_WRONLY | O_NONBLOCK : O_RDONLY) | O_CLOEXEC);
	if (fd < 0) return -1;
	struct snd_pcm_hw_params p = {.rmask = ~0u, .info = ~0u};
	for (int i = 0; i <= SNDRV_PCM_HW_PARAM_LAST_MASK - SNDRV_PCM_HW_PARAM_FIRST_MASK; i++) memset(&p.masks[i], 0xff, sizeof p.masks[i]);
	for (int i = 0; i <= SNDRV_PCM_HW_PARAM_LAST_INTERVAL - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL; i++) p.intervals[i].max = ~0u;
	params(&p, SNDRV_PCM_HW_PARAM_ACCESS, SNDRV_PCM_ACCESS_RW_INTERLEAVED);
	params(&p, SNDRV_PCM_HW_PARAM_FORMAT, format);
	params(&p, SNDRV_PCM_HW_PARAM_CHANNELS, 2);
	params(&p, SNDRV_PCM_HW_PARAM_RATE, 48000);
	params(&p, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, SON_TRAME);
	if (ioctl(fd, SNDRV_PCM_IOCTL_HW_PARAMS, &p) || ioctl(fd, SNDRV_PCM_IOCTL_PREPARE)) { close(fd); return -1; }
	return fd;
}
static void shut(int *fd) { if (*fd >= 0) close(*fd); *fd = -1; }
// Vraie sortie : la boucle et la carte n'ont pas la meme horloge, on ajoute ou retire un echantillon de temps en temps.
static struct { int fd, card, dev, format; } hw = {-1, -1, -1, 0};
static void hw_write(const int16_t *s, int n) {
	static int32_t wide[(SON_TRAME + 1) * 2];
	const void *d = s;
	if (hw.format != SNDRV_PCM_FORMAT_S16_LE) { // certains appareils USB
		if (hw.format == SNDRV_PCM_FORMAT_S32_LE) for (int i = 0; i < n * 2; i++) wide[i] = s[i] * 65536;
		else for (int i = 0; i < n * 2; i++) { uint8_t *o = (uint8_t *)wide + i * 3; o[0] = 0; o[1] = s[i]; o[2] = s[i] >> 8; }
		d = wide;
	}
	struct snd_xferi x = {.buf = (void *)d, .frames = n};
	if (ioctl(hw.fd, SNDRV_PCM_IOCTL_WRITEI_FRAMES, &x) && errno != EAGAIN && ioctl(hw.fd, SNDRV_PCM_IOCTL_PREPARE)) shut(&hw.fd);
}
static void local(const int16_t *s, int n, int card, int dev) {
	static int16_t b[(SON_TRAME + 1) * 2];
	static double retry, level; // avance moyenne, en echantillons : un a-coup ne corrige rien
	snd_pcm_sframes_t delay = 0;
	if (hw.fd >= 0 && (hw.card != card || hw.dev != dev)) shut(&hw.fd);
	if (hw.fd < 0) {
		static const int formats[] = {SNDRV_PCM_FORMAT_S16_LE, SNDRV_PCM_FORMAT_S32_LE, SNDRV_PCM_FORMAT_S24_3LE};
		if (card < 0 || now() < retry) return;
		for (int i = 0; i < 3 && hw.fd < 0; i++) hw.fd = pcm_open(card, dev, true, hw.format = formats[i]);
		if (hw.fd < 0) { retry = now() + 1; return; }
		hw.card = card; hw.dev = dev;
	}
	if (ioctl(hw.fd, SNDRV_PCM_IOCTL_DELAY, &delay) || delay <= 0) { // depart ou sous-alimentation : 30 ms d'avance
		static const int16_t zero[SON_TRAME * 2];
		ioctl(hw.fd, SNDRV_PCM_IOCTL_PREPARE);
		for (int i = 0; i < 3 && hw.fd >= 0; i++) hw_write(zero, SON_TRAME);
		level = delay = 3 * SON_TRAME;
	}
	if (hw.fd < 0 || delay > 20 * SON_TRAME) return; // jamais plus de 200 ms de retard
	level += (delay - level) / 16;
	memcpy(b, s, n * 4);
	if (level > 4 * SON_TRAME) n--;
	else if (level < 2 * SON_TRAME) { memcpy(b + n * 2, b + n * 2 - 2, 4); n++; }
	hw_write(b, n);
}
static int active_open(int card, struct snd_ctl_elem_value *v) { // "PCM Slave Active" : une application joue
	char p[32];
	snprintf(p, sizeof p, "/dev/snd/controlC%d", card);
	int fd = open(p, O_RDWR | O_NONBLOCK | O_CLOEXEC), on = 1;
	*v = (struct snd_ctl_elem_value){.id = {.iface = SNDRV_CTL_ELEM_IFACE_PCM, .device = 1, .name = "PCM Slave Active"}};
	if (fd >= 0 && ioctl(fd, SNDRV_CTL_IOCTL_SUBSCRIBE_EVENTS, &on)) shut(&fd);
	return fd;
}
// Silence : rien a envoyer. Personne ne joue : le fil dort sans limite et les peripheriques sont fermes.
static void *carry(void *arg) {
	(void)arg;
	static int16_t b[4 * SON_TRAME * 2];
	int ctl = -1, cap = -1, loop = -1, quiet = 1 << 30;
	struct snd_ctl_elem_value active;
	bool playing = false;
	const char *fake = getenv("BUREAU_SON");
	struct sched_param rt = {.sched_priority = 10};
	pthread_setschedparam(pthread_self(), SCHED_FIFO, &rt); // jamais retarde par le dessin ou la compression
	for (;;) {
		pthread_mutex_lock(&rm);
		__typeof__(route) r = route;
		pthread_mutex_unlock(&rm);
		if (r.loop != loop) {
			shut(&ctl); shut(&cap); shut(&hw.fd);
			loop = r.loop; playing = false;
			if (loop == FAUX) playing = true;
			else if (loop >= 0 && (ctl = active_open(loop, &active)) >= 0) playing = !ioctl(ctl, SNDRV_CTL_IOCTL_ELEM_READ, &active) && active.value.integer.value[0];
		}
		if (ctl >= 0) {
			struct snd_ctl_event e;
			bool changed = false;
			while (read(ctl, &e, sizeof e) == sizeof e) changed = true;
			if (changed) playing = !ioctl(ctl, SNDRV_CTL_IOCTL_ELEM_READ, &active) && active.value.integer.value[0];
		}
		if (!playing) {
			shut(&cap); shut(&hw.fd); quiet = 1 << 30;
			struct pollfd p[2] = {{reveil, POLLIN, 0}, {ctl, POLLIN, 0}};
			uint64_t n;
			poll(p, 2, -1);
			if (p[0].revents) (void)!read(reveil, &n, sizeof n);
			if (p[1].revents & (POLLERR | POLLHUP | POLLNVAL)) shut(&ctl); // carte retiree
			continue;
		}
		int want = quiet > 24000 ? 4 * SON_TRAME : SON_TRAME, n = 0; // au calme, quatre fois moins de reveils
		if (cap < 0) cap = loop == FAUX ? open(fake, O_RDONLY | O_CLOEXEC) : pcm_open(loop, 1, false, SNDRV_PCM_FORMAT_S16_LE);
		if (cap < 0) { usleep(200000); continue; }
		if (want > SON_TRAME) { // on dort jusqu'a ce que tout soit la (sans prendre de retard) : un reveil au lieu de quatre
			snd_pcm_sframes_t ready = 0;
			int bytes = 0;
			if (loop == FAUX) ready = ioctl(cap, FIONREAD, &bytes) ? 0 : bytes / 4;
			else if (ioctl(cap, SNDRV_PCM_IOCTL_DELAY, &ready)) ready = 0;
			if (ready < want) usleep((want - imax(ready, 0)) * 1000 / 48);
		}
		if (loop == FAUX) {
			for (ssize_t k = 0, have = 0; have < want * 4; have += k, n = have / 4) if ((k = read(cap, (char *)b + have, want * 4 - have)) <= 0) { shut(&cap); usleep(100000); break; }
		} else {
			struct snd_xferi x = {.buf = b, .frames = want};
			if (ioctl(cap, SNDRV_PCM_IOCTL_READI_FRAMES, &x)) { if (ioctl(cap, SNDRV_PCM_IOCTL_PREPARE)) shut(&cap); usleep(10000); continue; } // jamais de boucle folle
			n = x.result;
		}
		for (int i = 0; i < n; i += SON_TRAME) {
			int k = imin(SON_TRAME, n - i);
			const int16_t *s = b + i * 2;
			bool sound = false;
			for (int j = 0; j < k * 2; j++) sound |= s[j] != 0;
			quiet = sound ? 0 : imin(quiet, 1 << 29) + k;
			if (r.pc) { shut(&hw.fd); if (quiet <= 9600) distant_sound(s, k); } // 200 ms de queue, puis plus rien
			else if (quiet < 144000 && (sound || hw.fd >= 0)) local(s, k, r.card, r.dev);
			else shut(&hw.fd); // 3 s de silence : le codec se rendort
		}
	}
	return NULL;
}
static void tell(int loc) { // transmet la decision au fil
	static bool started;
	pthread_mutex_lock(&rm);
	__typeof__(route) r = {boucle, loc < 0 ? -1 : out[loc].card, loc < 0 ? -1 : out[loc].dev, cur == PC};
	bool changed = r.loop != route.loop || r.card != route.card || r.dev != route.dev || r.pc != route.pc;
	route = r;
	pthread_mutex_unlock(&rm);
	if (!started && boucle >= 0) {
		pthread_t t;
		pthread_attr_t a;
		pthread_attr_init(&a); pthread_attr_setstacksize(&a, 128 << 10); pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
		if ((reveil = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK)) >= 0) started = !pthread_create(&t, &a, carry, NULL);
		pthread_attr_destroy(&a);
	}
	if (started && changed) (void)!write(reveil, &(uint64_t){1}, 8);
}

static int open_card(int c) {
	char p[32];
	snprintf(p, sizeof p, "/dev/snd/controlC%d", c);
	return open(p, O_RDWR | O_NONBLOCK | O_CLOEXEC);
}
static bool starts(const char *s, const char *p) { return !strncmp(s, p, strlen(p)); }
// Parcourt les controles d'une carte. open : ouvre les volumes de lecture ; sinon lit l'etat des prises.
static void walk(int fd, bool open_all, int card, bool usb) {
	struct snd_ctl_elem_list l = {0};
	if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_LIST, &l) || !l.count) return;
	l.space = l.count;
	l.pids = calloc(l.space, sizeof *l.pids);
	if (!l.pids || ioctl(fd, SNDRV_CTL_IOCTL_ELEM_LIST, &l)) { free(l.pids); return; }
	for (unsigned i = 0; i < l.used; i++) {
		const char *n = (char *)l.pids[i].name;
		struct snd_ctl_elem_value v = {.id = l.pids[i]};
		if (!open_all) {
			int pcm;
			if (!strstr(n, " Jack") || strstr(n, "Mic") || strstr(n, "Phantom") || ioctl(fd, SNDRV_CTL_IOCTL_ELEM_READ, &v) || !v.value.integer.value[0]) continue;
			if (sscanf(n, "HDMI/DP,pcm=%d", &pcm) == 1) { if (!out[SCREEN].plugged) { out[SCREEN].card = card; out[SCREEN].dev = pcm; out[SCREEN].plugged = true; } }
			else if (!usb && out[JACK].card == card) out[JACK].plugged = true;
			continue;
		}
		bool sw = strstr(n, "Playback Switch"), vol = strstr(n, "Playback Volume");
		if (!sw && !vol) continue;
		if (!starts(n, "Master") && !starts(n, "Headphone") && !starts(n, "Headset") && !starts(n, "Speaker") && !starts(n, "Front") && !starts(n, "PCM") && !starts(n, "Line Out") && !starts(n, "IEC958")) continue;
		struct snd_ctl_elem_info f = {.id = l.pids[i]};
		if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_INFO, &f)) continue;
		for (unsigned k = 0; k < f.count && k < 128; k++) v.value.integer.value[k] = sw ? 1 : f.value.integer.max;
		ioctl(fd, SNDRV_CTL_IOCTL_ELEM_WRITE, &v);
	}
	free(l.pids);
}
static int mixer = -1; // carte qui porte le volume logiciel
static void apply(void) {
	if (mixer < 0) return;
	int fd = open_card(mixer);
	if (fd < 0) return;
	struct snd_ctl_elem_info f = {.id = {.iface = SNDRV_CTL_ELEM_IFACE_MIXER, .name = "BeretOS"}};
	if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_INFO, &f)) { // memes bornes que softvol, qui le reprend tel quel
		f = (struct snd_ctl_elem_info){.id = {.iface = SNDRV_CTL_ELEM_IFACE_MIXER, .name = "BeretOS"}, .type = SNDRV_CTL_ELEM_TYPE_INTEGER, .count = 2, .owner = 1,
			.access = SNDRV_CTL_ELEM_ACCESS_READWRITE | SNDRV_CTL_ELEM_ACCESS_TLV_READWRITE, .value.integer = {.min = 0, .max = 255, .step = 1}};
		if (!ioctl(fd, SNDRV_CTL_IOCTL_ELEM_ADD, &f)) { // echelle en decibels exigee par softvol : -51 a 0 par pas de 0,2
			struct { unsigned numid, length; int data[4]; } t = {f.id.numid, sizeof t.data, {1, 8, -5100, 20}};
			ioctl(fd, SNDRV_CTL_IOCTL_TLV_WRITE, &t);
		}
	}
	int want = sound_mute ? 0 : lround(255 * pow(sound_volume / 100.0, 0.6));
	struct snd_ctl_elem_value v = {.id = {.iface = SNDRV_CTL_ELEM_IFACE_MIXER, .name = "BeretOS"}};
	if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_READ, &v) || v.value.integer.value[0] != want || v.value.integer.value[1] != want) {
		v.value.integer.value[0] = v.value.integer.value[1] = want;
		ioctl(fd, SNDRV_CTL_IOCTL_ELEM_WRITE, &v);
	}
	close(fd);
}
static void write_conf(int loc) {
	FILE *f = fopen("/run/beretos/asound.tmp", "we");
	if (!f) return;
	if (mixer >= 0) {
		char hwname[24];
		if (boucle >= 0) snprintf(hwname, sizeof hwname, "hw:%d,0,0", boucle);
		else snprintf(hwname, sizeof hwname, "hw:%d,%d", out[loc].card, out[loc].dev);
		fprintf(f,
			"pcm.!default { type plug slave.pcm \"volume\" }\n"
			"pcm.volume { type softvol slave.pcm \"melange\" control { name \"BeretOS\" card %d } }\n"
			"pcm.melange { type dmix ipc_key %d ipc_perm 0666 slave { pcm \"%s\" format %s rate 48000 channels 2 period_size 1024 buffer_size 8192 } }\n"
			"ctl.!default { type hw card %d }\n", mixer, boucle >= 0 ? 5679 : 5678, hwname, boucle >= 0 ? "S16_LE" : "unchanged", mixer);
	}
	fclose(f);
	rename("/run/beretos/asound.tmp", "/run/beretos/asound.conf");
}
void sound_scan(void) { // a chaque mesure : quelques appels systeme, rien si aucune carte
	const char *essai = getenv("BUREAU_SON");
	if (essai && !strcmp(essai, "non")) return; // second bureau d'essai : il ne touche a aucun reglage du son
	for (int i = 0; i < KINDS; i++) out[i].there = out[i].plugged = false, out[i].card = -1;
	boucle = getenv("BUREAU_SON") ? FAUX : -1;
	for (int c = 0; c < 8; c++) {
		int fd = open_card(c);
		if (fd < 0) continue;
		struct snd_ctl_card_info ci = {0};
		bool usb = !ioctl(fd, SNDRV_CTL_IOCTL_CARD_INFO, &ci) && starts((char *)ci.driver, "USB");
		if (starts((char *)ci.driver, "Loopback")) { // pas une sortie : le passage de toutes
			char n[40];
			boucle = c;
			snprintf(n, sizeof n, "/dev/snd/pcmC%dD0p", c);
			chmod(n, 0666);
			chmod("/dev/snd/timer", 0666);
			fchmod(fd, 0666);
			close(fd);
			continue;
		}
		for (int d = -1; !ioctl(fd, SNDRV_CTL_IOCTL_PCM_NEXT_DEVICE, &d) && d >= 0;) {
			struct snd_pcm_info p = {.device = d, .stream = SNDRV_PCM_STREAM_PLAYBACK};
			if (ioctl(fd, SNDRV_CTL_IOCTL_PCM_INFO, &p)) continue;
			int k = usb ? USB : strstr((char *)p.id, "HDMI") ? SCREEN : JACK;
			if (out[k].there || strstr((char *)p.id, "Digital")) continue;
			out[k].there = true; out[k].card = c; out[k].dev = d; out[k].plugged = usb;
			char n[40];
			snprintf(n, sizeof n, "/dev/snd/pcmC%dD%dp", c, d);
			chmod(n, 0666);
		}
		walk(fd, false, c, usb);
		fchmod(fd, 0666);
		close(fd);
	}
	if (out[SCREEN].plugged) { char n[40]; snprintf(n, sizeof n, "/dev/snd/pcmC%dD%dp", out[SCREEN].card, out[SCREEN].dev); chmod(n, 0666); }
	int best = -1;
	for (int i = KINDS - 1; i >= 0; i--) if (out[i].plugged) best = i;
	if (best < 0) for (int i = KINDS - 1; i >= 0; i--) if (out[i].there) best = i;
	if (sound_want >= 0 && out[sound_want].there) best = sound_want;
	cur = remote && !here && boucle >= 0 ? PC : best;
	mixer = boucle >= 0 ? boucle : best >= 0 ? out[best].card : -1;
	tell(best);
	int sig = best < 0 ? -1 : best * 1000 + out[best].card * 100 + out[best].dev;
	sig = sig * 100 + boucle;
	if (sig == last) { apply(); return; }
	last = sig;
	if (best >= 0 && out[best].card != last_card) {
		chmod("/dev/snd/timer", 0666);
		int fd = open_card(last_card = out[best].card);
		if (fd >= 0) { walk(fd, true, last_card, false); close(fd); }
	}
	write_conf(best);
	apply();
}
bool sound_on(void) { return cur >= 0; }
const char *sound_name(void) { return cur < 0 ? "Aucune" : names[cur]; }
void sound_set(int pct, bool mute) { sound_volume = iclamp(pct, 0, 100); sound_mute = mute; apply(); config_save(); }
void sound_next(void) { // sortie suivante parmi celles presentes
	for (int i = 1; i <= KINDS + 1; i++) {
		int k = (cur + i) % (KINDS + 1);
		if (k == PC && remote && boucle >= 0) { here = false; break; }
		if (k < KINDS && out[k].there) { sound_want = k; here = true; break; }
	}
	sound_scan();
	config_save();
}
void sound_remote(bool on) { // a chaque connexion, le son va au PC sans rien regler
	if (on == remote) return;
	remote = on; here = false;
	sound_scan();
}
