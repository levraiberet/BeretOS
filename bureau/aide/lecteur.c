// Aide de lecture : decode un son ou une video avec les bibliotheques des logiciels du SSD (FFmpeg, ALSA).
// Programme a part, lance par le Lecteur multimedia le temps d'une lecture. Le fichier est une donnee non fiable :
// la carte de rendu et le son sont ouverts d'abord, puis plus aucun droit (compte « nobody », pas de reseau, pas
// d'execution), et seulement ensuite le fichier est lu, par le descripteur recu.
// Entree 0 : socket du bureau ; 3 : memoire partagee (deux images) ; 4 : le fichier.
// Arguments : largeur et hauteur de la place, volume (0 a 100).
#define _GNU_SOURCE
#include <alsa/asoundlib.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/display.h>
#include <libavutil/hwcontext.h>
#include <libavutil/imgutils.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <poll.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include "lecteur.h"

#define RATE 48000
#define QMAX 4096
typedef struct { AVPacket *p[QMAX]; int head, n; size_t bytes; } Queue;

static uint8_t *shm;
static AVFormatContext *fmt;
static AVCodecContext *vc, *ac;
static int vs = -1, as = -1;
static Queue vq, aq;
static AVFrame *vf, *af, *tmp;
static struct SwsContext *sws;
static SwrContext *swr;
static snd_pcm_t *pcm;
static AVBufferRef *hw;
static bool paused, eof, ended, cover, puce, hidden; // hidden : fenetre reduite, la video n'est plus decodee
static int volume = 100, box_w = 640, box_h = 360, turn;
static bool busy[2];             // images prises par le bureau
static int16_t *pend;            // son converti en attente d'ecriture
static int pend_n, pend_at, pend_cap;
static double apos;              // fin du son ecrit, en secondes
static double base, base_at;     // horloge : position base a l'instant base_at
static double skip_to = -1;      // apres un saut : ce qui precede est jete
static double vpts;              // image en attente
static bool vready, want_frame = true, vdone, adone;

static double mono(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
static double position(void) { return paused || ended ? base : base + mono() - base_at; }
static void anchor(double p) { base = p; base_at = mono(); }
static void send_msg(int type, int a, int b, int c, int64_t t, const char *s) {
	LecMsg m = {type, a, b, c, t, ""};
	if (s) snprintf(m.s, sizeof m.s, "%s", s);
	if (send(0, &m, sizeof m, MSG_NOSIGNAL) != sizeof m) _exit(0); // le bureau est parti
}
static void die(const char *why) { send_msg(E_ERR, 0, 0, 0, 0, why); _exit(1); }

// --- plus aucun droit -----------------------------------------------------------------------------
static void confine(void) {
	if (!getuid() && (setgroups(0, NULL) || setresgid(65534, 65534, 65534) || setresuid(65534, 65534, 65534)) && !getenv("LECTEUR_ESSAI"))
		die("Le décodeur n'a pas pu quitter ses droits.");
	struct rlimit none = {0, 0}, mem = {3ull << 30, 3ull << 30};
	setrlimit(RLIMIT_CORE, &none);
	setrlimit(RLIMIT_AS, &mem);
	if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0)) die("Bac à sable impossible.");
#define NO(n) BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_##n, 0, 1), BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM)
	static struct sock_filter f[] = {
		BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch)),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_X86_64, 1, 0), BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
		BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
		BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, 0x40000000, 0, 1), BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS), // appels x32
		NO(socket), NO(connect), NO(execve), NO(execveat), NO(ptrace), NO(process_vm_readv), NO(process_vm_writev), NO(mount), NO(umount2),
		NO(unshare), NO(setns), NO(bpf), NO(keyctl), NO(add_key), NO(io_uring_setup), NO(perf_event_open), NO(userfaultfd), NO(kill), NO(tkill),
		BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
	};
	struct sock_fprog prog = {sizeof f / sizeof *f, f};
	if (prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &prog)) die("Bac à sable impossible.");
}

// --- lecture du descripteur 4 ------------------------------------------------------------------------
static int io_read(void *o, uint8_t *b, int n) {
	(void)o;
	ssize_t r = read(4, b, n);
	return r > 0 ? r : r == 0 ? AVERROR_EOF : AVERROR(errno);
}
static int64_t io_seek(void *o, int64_t at, int whence) {
	(void)o;
	if (whence & AVSEEK_SIZE) { struct stat s; return fstat(4, &s) ? -1 : s.st_size; }
	int64_t r = lseek(4, at, whence & ~AVSEEK_FORCE);
	return r < 0 ? AVERROR(errno) : r;
}
// Un fichier qui en designe d'autres (liste HLS, piste externe) n'ouvre rien.
static int io_refuse(AVFormatContext *s, AVIOContext **pb, const char *url, int flags, AVDictionary **o) { (void)s; (void)pb; (void)url; (void)flags; (void)o; return AVERROR(EPERM); }

static enum AVPixelFormat pick_format(AVCodecContext *c, const enum AVPixelFormat *f) {
	for (int i = 0; c->hw_device_ctx && f[i] >= 0; i++) if (f[i] == AV_PIX_FMT_VAAPI) return f[i];
	for (int i = 0; f[i] >= 0; i++) if (f[i] != AV_PIX_FMT_VAAPI && f[i] != AV_PIX_FMT_VDPAU && f[i] != AV_PIX_FMT_DRM_PRIME && f[i] != AV_PIX_FMT_VULKAN) return f[i];
	return f[0];
}
static AVCodecContext *decoder(int i, bool video) {
	const AVCodecParameters *p = fmt->streams[i]->codecpar;
	const AVCodec *c = avcodec_find_decoder(p->codec_id);
	AVCodecContext *x = c ? avcodec_alloc_context3(c) : NULL;
	if (!x || avcodec_parameters_to_context(x, p) < 0) { avcodec_free_context(&x); return NULL; }
	x->pkt_timebase = fmt->streams[i]->time_base;
	x->max_pixels = 8192 * 4352;
	x->thread_count = video && cover ? 1 : 0;
	if (video && hw && !cover) { x->hw_device_ctx = av_buffer_ref(hw); x->get_format = pick_format; }
	if (avcodec_open2(x, c, NULL) < 0) avcodec_free_context(&x);
	return x;
}

static void open_media(void) {
	uint8_t *buf = av_malloc(1 << 16);
	AVIOContext *io = buf ? avio_alloc_context(buf, 1 << 16, 0, NULL, io_read, NULL, io_seek) : NULL;
	fmt = avformat_alloc_context();
	if (!io || !fmt) die("Mémoire insuffisante.");
	fmt->pb = io;
	fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
	fmt->io_open = io_refuse;
	AVDictionary *o = NULL; // les seuls formats attendus : moins de code expose a un fichier piege
	av_dict_set(&o, "format_whitelist", "mp3,wav,flac,ogg,mov,mp4,m4a,3gp,3g2,mj2,matroska,webm,aac,avi,mpeg,mpegts,mpegvideo,flv,asf,aiff,h264,hevc", 0);
	if (avformat_open_input(&fmt, NULL, NULL, &o) < 0 || avformat_find_stream_info(fmt, NULL) < 0) die("Ce fichier n'est pas un son ou une vidéo lisible.");
	av_dict_free(&o);
	vs = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
	as = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, vs, NULL, 0);
	cover = vs >= 0 && fmt->streams[vs]->disposition & AV_DISPOSITION_ATTACHED_PIC;
	if (vs >= 0 && !(vc = decoder(vs, true))) vs = -1;
	if (as >= 0 && !(ac = decoder(as, false))) as = -1;
	if (vs < 0 && as < 0) die("Format non pris en charge.");
	if (vs >= 0) {
		const AVCodecParameters *p = fmt->streams[vs]->codecpar;
		const AVPacketSideData *d = av_packet_side_data_get(p->coded_side_data, p->nb_coded_side_data, AV_PKT_DATA_DISPLAYMATRIX);
		if (d && d->size >= 36) { // videos de telephone : tournees a l'affichage
			double a = -av_display_rotation_get((const int32_t *)d->data);
			if (a == a) turn = ((int)(a + (a < 0 ? -45 : 45)) / 90 % 4 + 4) % 4;
		}
	}
	for (unsigned i = 0; i < fmt->nb_streams; i++) if ((int)i != vs && (int)i != as) fmt->streams[i]->discard = AVDISCARD_ALL;
}

// --- files de paquets --------------------------------------------------------------------------------
static void push(Queue *q, AVPacket *p) { q->p[(q->head + q->n++) % QMAX] = p; q->bytes += p->size; }
static AVPacket *pop(Queue *q) {
	if (!q->n) return NULL;
	AVPacket *p = q->p[q->head];
	q->head = (q->head + 1) % QMAX; q->n--; q->bytes -= p->size;
	return p;
}
static void drain(Queue *q) { AVPacket *p; while ((p = pop(q))) av_packet_free(&p); }
static void demux(void) {
	while (!eof && vq.bytes + aq.bytes < 32 << 20 && vq.n < QMAX && aq.n < QMAX && ((vs >= 0 && !hidden && !vdone && vq.n < 8) || (as >= 0 && aq.n < 16))) {
		AVPacket *p = av_packet_alloc();
		if (!p) die("Mémoire insuffisante.");
		if (av_read_frame(fmt, p) < 0) { av_packet_free(&p); eof = true; break; }
		if (p->stream_index == vs && !hidden) push(&vq, p);
		else if (p->stream_index == as) push(&aq, p);
		else av_packet_free(&p);
	}
}
// Image decodee suivante : 1, rien pour l'instant : 0, fini : -1.
static int next_frame(AVCodecContext *c, Queue *q, AVFrame *f) {
	for (int tries = 0; tries < 64; tries++) {
		int r = avcodec_receive_frame(c, f);
		if (!r) return 1;
		if (r == AVERROR_EOF) return -1;
		if (r != AVERROR(EAGAIN)) continue; // paquet abime : on passe au suivant
		AVPacket *p = pop(q);
		if (!p && !eof && !(cover && c == vc)) return 0; // la pochette : une seule image
		avcodec_send_packet(c, p); // NULL : on vide le decodeur
		av_packet_free(&p);
	}
	return 0;
}
static double seconds(const AVFrame *f, int stream) {
	int64_t t = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp : f->pts;
	if (t == AV_NOPTS_VALUE) return -1;
	int64_t start = fmt->start_time != AV_NOPTS_VALUE ? fmt->start_time : 0;
	return t * av_q2d(fmt->streams[stream]->time_base) - start / (double)AV_TIME_BASE;
}

// --- son ---------------------------------------------------------------------------------------------
static void open_sound(void) {
	const char *dev = getenv("LECTEUR_PCM") ?: "default";
	if (snd_pcm_open(&pcm, dev, SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK) < 0) { pcm = NULL; return; }
	if (snd_pcm_set_params(pcm, SND_PCM_FORMAT_S16_LE, SND_PCM_ACCESS_RW_INTERLEAVED, 2, RATE, 1, 200000) < 0) { snd_pcm_close(pcm); pcm = NULL; }
}
static double queued(void) { // son ecrit et pas encore entendu, en secondes
	snd_pcm_sframes_t d = 0;
	if (!pcm || snd_pcm_delay(pcm, &d) < 0 || d < 0) return 0;
	return (double)d / RATE;
}
static void flush_sound(void) {
	pend_n = pend_at = 0;
	if (pcm) { snd_pcm_drop(pcm); snd_pcm_prepare(pcm); }
}
static void convert_sound(void) {
	static AVChannelLayout in; static int rate, form = -1;
	if (!swr || rate != af->sample_rate || form != af->format || av_channel_layout_compare(&in, &af->ch_layout)) {
		AVChannelLayout out = AV_CHANNEL_LAYOUT_STEREO;
		swr_free(&swr);
		if (swr_alloc_set_opts2(&swr, &out, AV_SAMPLE_FMT_S16, RATE, &af->ch_layout, af->format, af->sample_rate, 0, NULL) < 0 || swr_init(swr) < 0) { swr_free(&swr); return; }
		rate = af->sample_rate; form = af->format;
		av_channel_layout_uninit(&in);
		av_channel_layout_copy(&in, &af->ch_layout);
	}
	int max = swr_get_out_samples(swr, af->nb_samples);
	if (max <= 0 || max > 10 * RATE) return;
	if (max > pend_cap) { free(pend); if (!(pend = malloc((size_t)max * 4))) die("Mémoire insuffisante."); pend_cap = max; }
	uint8_t *o = (uint8_t *)pend;
	int n = swr_convert(swr, &o, max, (const uint8_t **)af->extended_data, af->nb_samples);
	pend_n = n > 0 ? n : 0;
	pend_at = 0;
	int v = volume * volume * 256 / 10000; // courbe douce
	for (int i = 0; i < pend_n * 2; i++) pend[i] = pend[i] * v >> 8;
}
static void feed_sound(void) {
	if (as < 0 || adone) return;
	for (int i = 0; i < 32; i++) {
		if (pend_at == pend_n) {
			if (queued() > 0.18 || (!pcm && apos > position() + 0.2)) return;
			int r = next_frame(ac, &aq, af);
			if (r < 0) { adone = true; return; }
			if (!r) return;
			double t = seconds(af, as), len = af->sample_rate > 0 ? (double)af->nb_samples / af->sample_rate : 0;
			if (t < 0) t = apos;
			if (skip_to >= 0 && t + len < skip_to) { av_frame_unref(af); continue; }
			convert_sound();
			av_frame_unref(af);
			apos = t;
		}
		if (!pcm) { apos += (double)(pend_n - pend_at) / RATE; pend_at = pend_n; continue; } // sans sortie : l'horloge seule
		snd_pcm_sframes_t w = snd_pcm_writei(pcm, pend + pend_at * 2, pend_n - pend_at);
		if (w == -EAGAIN) return;
		if (w < 0) { if (snd_pcm_recover(pcm, w, 1) < 0) { snd_pcm_close(pcm); pcm = NULL; } return; }
		pend_at += w;
		apos += (double)w / RATE;
		if (snd_pcm_state(pcm) == SND_PCM_STATE_PREPARED) snd_pcm_start(pcm);
		double heard = apos - queued(); // le son donne l'heure aux images
		if (heard >= 0 && (heard - position() > 0.05 || position() - heard > 0.05)) anchor(heard);
	}
}

// --- images ------------------------------------------------------------------------------------------
// L'image decodee, a la taille de la place, dans la memoire partagee.
static void show(void) {
	int k = !busy[0] ? 0 : !busy[1] ? 1 : -1;
	if (k < 0) return;
	AVFrame *f = vf;
	if (f->format == AV_PIX_FMT_VAAPI) {
		av_frame_unref(tmp);
		if (av_hwframe_transfer_data(tmp, f, 0) < 0) { vready = false; return; }
		tmp->sample_aspect_ratio = f->sample_aspect_ratio;
		f = tmp;
		puce = true;
	}
	int sw = f->width, sh = f->height;
	double wide = sw * (f->sample_aspect_ratio.num > 0 && f->sample_aspect_ratio.den > 0 ? av_q2d(f->sample_aspect_ratio) : 1);
	if (wide < 1 || sh < 1 || wide > 16384) { vready = false; return; }
	int bw = turn & 1 ? box_h : box_w, bh = turn & 1 ? box_w : box_h; // la place, avant rotation
	double z = bw / wide < bh / (double)sh ? bw / wide : bh / (double)sh;
	int w = wide * z + .5, h = sh * z + .5;
	w = w < 2 ? 2 : w > (turn & 1 ? LEC_H : LEC_W) ? (turn & 1 ? LEC_H : LEC_W) : w;
	h = h < 2 ? 2 : h > (turn & 1 ? LEC_W : LEC_H) ? (turn & 1 ? LEC_W : LEC_H) : h;
	sws = sws_getCachedContext(sws, sw, sh, f->format, w, h, AV_PIX_FMT_BGRA, SWS_BILINEAR, NULL, NULL, NULL);
	if (!sws) { vready = false; return; }
	static uint32_t *turned;
	uint8_t *out = shm + k * LEC_IMAGE;
	if (turn && !turned && !(turned = malloc(LEC_IMAGE))) die("Mémoire insuffisante.");
	uint8_t *dst[4] = {turn ? (uint8_t *)turned : out};
	int line[4] = {w * 4};
	sws_scale(sws, (const uint8_t *const *)f->data, f->linesize, 0, sh, dst, line);
	int rw = turn & 1 ? h : w, rh = turn & 1 ? w : h;
	if (turn) for (int y = 0; y < rh; y++) for (int x = 0; x < rw; x++) {
		int sx = turn == 1 ? y : turn == 2 ? w - 1 - x : w - 1 - y, sy = turn == 1 ? h - 1 - x : turn == 2 ? h - 1 - y : x;
		((uint32_t *)out)[y * rw + x] = turned[sy * w + sx];
	}
	busy[k] = true;
	send_msg(E_FRAME, k, rw, rh, 0, NULL);
	vready = false;
	want_frame = false;
}
static void feed_video(void) {
	if (vs < 0 || hidden) return;
	for (int i = 0; i < 16; i++) {
		if (!vready) {
			if (vdone) return;
			av_frame_unref(vf);
			int r = next_frame(vc, &vq, vf);
			if (r < 0) { vdone = true; return; }
			if (!r) return;
			vpts = seconds(vf, vs);
			if (vpts < 0 || cover) vpts = position();
			if (skip_to >= 0 && !cover && vpts < skip_to - 0.02) continue;
			vready = true;
			if (cover) vdone = true;
		}
		if (!want_frame && vpts > position() + 0.004) return;
		if (!want_frame && position() - vpts > 0.1 && vq.n > 1) { vready = false; continue; } // en retard : on saute
		show();
		return;
	}
}

static void seek(double t) {
	double dur = fmt->duration > 0 ? fmt->duration / (double)AV_TIME_BASE : 0;
	if (t < 0) t = 0;
	if (dur > 0 && t > dur) t = dur;
	int64_t start = fmt->start_time != AV_NOPTS_VALUE ? fmt->start_time : 0;
	if (av_seek_frame(fmt, -1, (int64_t)(t * AV_TIME_BASE) + start, AVSEEK_FLAG_BACKWARD) < 0 && t > 0) return;
	drain(&vq); drain(&aq);
	if (vc) avcodec_flush_buffers(vc);
	if (ac) avcodec_flush_buffers(ac);
	flush_sound();
	swr_free(&swr);
	eof = adone = false;
	if (!cover) { vdone = vready = false; want_frame = true; }
	ended = false;
	skip_to = apos = t;
	anchor(t);
}
static void command(const LecMsg *m) {
	if (m->type == L_PAUSE) {
		if (!m->a && ended) seek(0);
		double p = position();
		if (m->a && !paused && pcm) flush_sound();
		paused = m->a != 0;
		anchor(p);
	} else if (m->type == L_SEEK) seek(m->t / 1000.0);
	else if (m->type == L_VOL) volume = m->a < 0 ? 0 : m->a > 100 ? 100 : m->a;
	else if (m->type == L_BOX && !m->a && !cover) { hidden = true; drain(&vq); vready = false; }
	else if (m->type == L_BOX && m->a > 0 && m->b > 0) {
		box_w = m->a; box_h = m->b;
		if (hidden) { hidden = false; if (vs >= 0) seek(position()); } // on repart de l'image cle, au meme instant
		else if (vs >= 0 && cover) { vready = vf->data[0] || vf->data[3]; want_frame = true; }
		else if (vs >= 0 && paused) seek(position());
	} else if (m->type == L_ACK && (m->a == 0 || m->a == 1)) busy[m->a] = false;
}

int main(int argc, char **argv) {
	struct stat st;
	if (argc != 4 || fstat(3, &st) || st.st_size < (off_t)(2 * LEC_IMAGE)) return 2;
	box_w = atoi(argv[1]); box_h = atoi(argv[2]); volume = atoi(argv[3]);
	shm = mmap(NULL, 2 * LEC_IMAGE, PROT_READ | PROT_WRITE, MAP_SHARED, 3, 0);
	if (shm == MAP_FAILED || box_w < 1 || box_h < 1) return 1;
	av_log_set_level(AV_LOG_ERROR);
	if (av_hwdevice_ctx_create(&hw, AV_HWDEVICE_TYPE_VAAPI, "/dev/dri/renderD128", NULL, 0) < 0) hw = NULL;
	open_sound();
	confine();
	open_media();
	vf = av_frame_alloc(); af = av_frame_alloc(); tmp = av_frame_alloc();
	if (!vf || !af || !tmp) die("Mémoire insuffisante.");
	AVDictionaryEntry *t = av_dict_get(fmt->metadata, "title", NULL, 0), *who = av_dict_get(fmt->metadata, "artist", NULL, 0);
	char title[128] = "";
	if (t) snprintf(title, sizeof title, "%s%s%s", who ? who->value : "", who ? " - " : "", t->value);
	int flags = (vs >= 0 ? E_VIDEO : 0) | (as >= 0 ? E_AUDIO : 0) | (as >= 0 && !pcm ? E_MUET : 0);
	send_msg(E_INFO, 0, 0, flags, fmt->duration > 0 ? fmt->duration / 1000 : 0, title);
	anchor(0);
	double told = -1;
	bool told_puce = false;
	for (;;) {
		if (!ended) {
			demux();
			if (!paused) feed_sound();
			if (!paused || want_frame) feed_video();
		}
		if (puce && !told_puce) { told_puce = true; send_msg(E_INFO, 0, 0, flags | E_PUCE, fmt->duration > 0 ? fmt->duration / 1000 : 0, title); }
		double p = position();
		if (told < 0 || p - told > 0.25 || told - p > 0.25) { told = p; send_msg(E_POS, paused, 0, 0, (int64_t)(p * 1000), NULL); }
		bool sound_over = as < 0 || (adone && pend_at == pend_n && queued() <= 0.01);
		bool image_over = vs < 0 || cover || hidden || (vdone && !vready);
		if (hidden && as < 0 && fmt->duration > 0 && position() * AV_TIME_BASE >= fmt->duration) eof = true;
		// une video sans son finit avec sa derniere image ; un son seul, quand tout est entendu
		if (!ended && !paused && eof && sound_over && image_over && (pcm || as < 0 || position() >= apos)) {
			double dur = fmt->duration > 0 ? fmt->duration / (double)AV_TIME_BASE : p;
			ended = true; base = dur;
			send_msg(E_POS, 1, 0, 0, (int64_t)(dur * 1000), NULL);
			send_msg(E_END, 0, 0, 0, 0, NULL);
		}
		// en pause ou fini : on dort jusqu'a la prochaine demande (0 % de processeur)
		int wait = -1;
		if (!ended && !paused) {
			wait = vs >= 0 && !cover && !hidden ? 8 : 30;
			if (vready && vpts - position() > 0.001) { int ms = (vpts - position()) * 1000; if (ms < wait) wait = ms; }
		} else if (!ended && want_frame && vs >= 0 && !hidden && !(busy[0] && busy[1]) && !(vdone && !vready)) wait = 2;
		struct pollfd fd = {0, POLLIN, 0};
		if (poll(&fd, 1, wait) > 0) {
			LecMsg m;
			ssize_t n;
			while ((n = recv(0, &m, sizeof m, MSG_DONTWAIT)) == sizeof m) command(&m);
			if (!n || (n < 0 && errno != EAGAIN && errno != EINTR)) return 0;
		}
	}
}
