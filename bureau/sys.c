// Mesures lues directement dans /proc et /sys, sans lancer de programme.
#include "bureau.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <sys/statvfs.h>

Sys sys;

int read_file(const char *path, char *buf, size_t n) {
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	ssize_t r = fd < 0 ? -1 : read(fd, buf, n - 1);
	if (fd >= 0) close(fd);
	if (r < 0) r = 0;
	buf[r] = 0;
	return r;
}
static void read_line(const char *path, char *buf, size_t n) { read_file(path, buf, n); buf[strcspn(buf, "\n")] = 0; }
static uint64_t read_num(const char *path) { char b[64]; read_file(path, b, sizeof b); return strtoull(b, NULL, 10); }

void fmt_bytes(char *buf, size_t n, double v) {
	static const char *const u[] = {"o", "Ko", "Mo", "Go", "To"};
	int i = 0;
	while (v >= 1000 && i < 4) { v /= 1024; i++; }
	snprintf(buf, n, i && v < 10 ? "%.1f %s" : "%.0f %s", v, u[i]);
	for (char *p = buf; *p; p++) if (*p == '.') *p = ',';
}

void fmt_pct(char *b, size_t n, double v) {
	snprintf(b, n, "%.1f %%", v);
	for (char *p = b; *p; p++) if (*p == '.') *p = ',';
}

static void push(int s, float v) {
	memmove(sys.h[s], sys.h[s] + 1, (HIST - 1) * sizeof(float));
	sys.h[s][HIST - 1] = v;
}
float sys_last(int s) { return sys.h[s][HIST - 1]; }

// Mode d'energie : preference du processeur et plafond de frequence. La protection
// thermique agit sur d'autres reglages (turbo, max_perf_pct) et garde la main.
int power_mode = 1;
void power_mode_set(int m) {
	static const char *const epp[] = {"power", "balance_performance", "performance"};
	power_mode = iclamp(m, 0, 2);
	for (int c = 0; c < 64; c++) {
		char p[96], v[32];
		snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", c);
		uint64_t top = read_num(p);
		if (!top) break;
		snprintf(v, sizeof v, "%llu", (unsigned long long)(power_mode ? top : top * 3 / 4));
		const char *const f[2][2] = {{"scaling_max_freq", v}, {"energy_performance_preference", epp[power_mode]}};
		for (int i = 0; i < 2; i++) {
			snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpufreq/%s", c, f[i][0]);
			int fd = open(p, O_WRONLY | O_CLOEXEC);
			if (fd < 0) continue;
			if (write(fd, f[i][1], strlen(f[i][1])) < 0) perror(p);
			close(fd);
		}
	}
}

// Une application qui dessine image par image laisse du repos entre deux images : le processeur reste alors a mi-vitesse
// (1,8 GHz mesures au lieu de 3,5) et chaque image prend deux fois plus de temps. Il donne tout pendant les deux secondes
// qui suivent un clic, une touche ou la molette, puis revient a l'economie. Seulement en mode equilibre.
#define ELAN 2.0
bool power_elan; // mis par main : ni un essai, ni un jeu qui contient le bureau ne doit regler le processeur
static double elan_fin;
static void preference(const char *v) {
	static int fd[64], n = -1;
	if (n < 0) for (n = 0; n < 64; n++) {
		char p[96];
		snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpufreq/energy_performance_preference", n);
		if ((fd[n] = open(p, O_WRONLY | O_CLOEXEC)) < 0) break;
	}
	for (int c = 0; c < n; c++) if (pwrite(fd[c], v, strlen(v), 0) < 0) return;
}
void power_boost(void) {
	if (!power_elan || power_mode != 1) return;
	if (!elan_fin) preference("performance");
	elan_fin = now() + ELAN;
}
int power_timeout(void) { // ms avant la fin de l'elan, -1 : aucun
	if (!elan_fin) return -1;
	double left = elan_fin - now();
	if (left > 0) return left * 1000 + 1;
	elan_fin = 0;
	if (power_mode == 1) preference("balance_performance");
	return -1;
}

static float cpu_temp(void) {
	float best = 0;
	for (int i = 0; i < 10; i++) {
		char p[80], name[32];
		snprintf(p, sizeof p, "/sys/class/hwmon/hwmon%d/name", i);
		read_line(p, name, sizeof name);
		if (strcmp(name, "coretemp")) continue;
		for (int k = 1; k < 10; k++) {
			snprintf(p, sizeof p, "/sys/class/hwmon/hwmon%d/temp%d_input", i, k);
			float t = read_num(p) / 1000.f;
			if (t > best && t < 125) best = t;
		}
	}
	return best;
}

void sys_sample(void) {
	static uint64_t p_total[33], p_idle[33], p_rx, p_tx, p_rd, p_wr, p_uj;
	static double p_time;
	static int round;
	char buf[16384];
	double t = now(), dt = t - p_time;
	bool first = p_time == 0;
	p_time = t;

	if (first) {
		read_line("/etc/beretos-version", sys.version, sizeof sys.version);
		read_file("/proc/cpuinfo", buf, sizeof buf);
		char *m = strstr(buf, "model name");
		if (m && (m = strchr(m, ':'))) snprintf(sys.cpu_name, sizeof sys.cpu_name, "%.*s", (int)strcspn(m + 2, "\n"), m + 2);
	}

	read_file("/proc/stat", buf, sizeof buf);
	float total_pct = 0;
	int core = 0;
	for (char *l = buf; l && !strncmp(l, "cpu", 3); l = strchr(l, '\n'), l = l ? l + 1 : NULL) {
		char *p = l + 3;
		int idx = isdigit((unsigned char)*p) ? (int)strtol(p, &p, 10) + 1 : 0;
		uint64_t sum = 0, idle = 0;
		for (int i = 0; i < 8; i++) { uint64_t v = strtoull(p, &p, 10); sum += v; if (i == 3 || i == 4) idle += v; }
		if (idx > 32) continue;
		uint64_t ds = sum - p_total[idx], di = idle - p_idle[idx];
		float pct = first || !ds ? 0 : 100.f * (ds - imin(di, ds)) / ds;
		p_total[idx] = sum; p_idle[idx] = idle;
		if (idx == 0) total_pct = pct;
		else { sys.core[idx - 1] = pct; core = imax(core, idx); }
	}
	sys.cores = core;

	read_file("/proc/meminfo", buf, sizeof buf);
	static const char *const keys[] = {"MemTotal:", "MemAvailable:", "SwapTotal:", "SwapFree:"};
	long *const vals[] = {&sys.mem_total, &sys.mem_avail, &sys.swap_total, &sys.swap_free};
	for (int i = 0; i < 4; i++) { char *p = strstr(buf, keys[i]); if (p) *vals[i] = strtol(p + strlen(keys[i]), NULL, 10); }

	read_file("/proc/uptime", buf, sizeof buf);
	sys.uptime = strtod(buf, NULL);
	sys.mhz = read_num("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq") / 1000;

	if (round++ % 15 == 0 || !sys.ip[0]) { // toutes les 30 s
		read_line("/run/beretos/iface", sys.ifc, sizeof sys.ifc);
		sys.ip[0] = 0;
		struct ifaddrs *ifa, *i;
		if (!getifaddrs(&ifa)) {
			for (i = ifa; i; i = i->ifa_next)
				if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && !strcmp(i->ifa_name, sys.ifc))
					inet_ntop(AF_INET, &((struct sockaddr_in *)i->ifa_addr)->sin_addr, sys.ip, sizeof sys.ip);
			for (i = ifa; i && !sys.ip[0]; i = i->ifa_next) // sans cable : le Wi-Fi
				if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && i->ifa_name[0] == 'w') {
					inet_ntop(AF_INET, &((struct sockaddr_in *)i->ifa_addr)->sin_addr, sys.ip, sizeof sys.ip);
					snprintf(sys.ifc, sizeof sys.ifc, "%s", i->ifa_name);
				}
			freeifaddrs(ifa);
		}
		struct statvfs v;
		if (!statvfs("/var/lib/containers", &v)) {
			sys.disk_total = (uint64_t)v.f_blocks * v.f_frsize;
			sys.disk_used = (uint64_t)(v.f_blocks - v.f_bfree) * v.f_frsize;
		}
	}
	read_file("/proc/net/route", buf, sizeof buf);
	sys.online = false;
	for (char *l = strchr(buf, '\n'); l && l[1]; l = strchr(l + 1, '\n')) { char *t = strchr(l + 1, '\t'); if (t && !strncmp(t + 1, "00000000\t", 9)) sys.online = true; }
	sys.wifi[0] = 0;
	if (read_num("/sys/class/net/wlan0/carrier") == 1) read_line("/run/beretos/wifi.nom", sys.wifi, sizeof sys.wifi);
	sound_scan();
	read_line("/run/beretos/health", sys.health, sizeof sys.health);
	read_line("/run/beretos/thermal", sys.thermal, sizeof sys.thermal);

	char p[96];
	snprintf(p, sizeof p, "/sys/class/net/%s/statistics/rx_bytes", sys.ifc);
	uint64_t rx = read_num(p);
	snprintf(p, sizeof p, "/sys/class/net/%s/statistics/tx_bytes", sys.ifc);
	uint64_t tx = read_num(p), rd = 0, wr = 0;
	read_file("/proc/diskstats", buf, sizeof buf);
	for (char *l = strtok(buf, "\n"); l; l = strtok(NULL, "\n")) {
		char name[32];
		unsigned long long r, w;
		if (sscanf(l, "%*d %*d %31s %*u %*u %llu %*u %*u %*u %llu", name, &r, &w) != 3) continue;
		size_t n = strlen(name);
		bool whole = (!strncmp(name, "sd", 2) && n == 3) || (!strncmp(name, "nvme", 4) && !strchr(name, 'p'));
		if (whole) { rd += r * 512; wr += w * 512; if (!sys.disk[0]) snprintf(sys.disk, sizeof sys.disk, "%s", name); }
	}
#define RATE(v, p) (first || v < p || dt <= 0 ? 0 : (v - p) / dt)
	push(S_CPU, total_pct);
	push(S_MEM, sys.mem_total ? 100.f * (sys.mem_total - sys.mem_avail) / sys.mem_total : 0);
	push(S_TEMP, cpu_temp());
	push(S_RX, RATE(rx, p_rx)); push(S_TX, RATE(tx, p_tx));
	push(S_READ, RATE(rd, p_rd)); push(S_WRITE, RATE(wr, p_wr));
	uint64_t uj = read_num("/sys/class/powercap/intel-rapl:0/energy_uj");
	push(S_WATT, RATE(uj, p_uj) / 1e6);
	p_uj = uj;
	p_rx = rx; p_tx = tx; p_rd = rd; p_wr = wr;
	if (sys.n < HIST) sys.n++;
}

// Le noyau coupe les noms a 15 lettres : la ligne de commande les donne entiers, et celui du .exe lance par la passerelle.
static void full_name(Proc *p) {
	char path[40], b[600];
	snprintf(path, sizeof path, "/proc/%d/cmdline", p->pid);
	int n = read_file(path, b, sizeof b);
	if (n <= 0) return;
	const char *a = b, *s = strrchr(a, '/');
	s = s ? s + 1 : a;
	if (!strcmp(s, "passerelle")) {
		const char *x = a + strlen(a) + 1;
		if (x < b + n && *x && *x != '-') { s = strrchr(x, '/'); s = s ? s + 1 : x; }
	} else if (strncmp(s, p->name, strlen(p->name))) return; // le programme a choisi son nom
	snprintf(p->name, sizeof p->name, "%.39s", s);
}
static int by_use(const void *a, const void *b) {
	const Proc *p = a, *q = b;
	if (p->cpu != q->cpu) return p->cpu < q->cpu ? 1 : -1;
	return p->rss < q->rss ? 1 : p->rss > q->rss ? -1 : p->pid - q->pid;
}
int sys_procs(Proc **out) {
	static Proc *cur, *old;
	static int ncur, nold, cap;
	static double t_old;
	Proc *tmp = old; old = cur; cur = tmp; nold = ncur; ncur = 0;
	double t = now(), dt = t - t_old;
	bool first = t_old == 0;
	t_old = t;
	long hz = sysconf(_SC_CLK_TCK), page = sysconf(_SC_PAGESIZE);
	DIR *d = opendir("/proc");
	struct dirent *e;
	while (d && (e = readdir(d))) {
		if (!isdigit((unsigned char)e->d_name[0])) continue;
		if (ncur == cap) {
			int c = cap ? cap * 2 : 512;
			Proc *a = realloc(cur, c * sizeof *a), *b = realloc(old, c * sizeof *b);
			if (a) cur = a;
			if (b) old = b;
			if (!a || !b) break;
			cap = c;
		}
		char path[300], b[1024];
		snprintf(path, sizeof path, "/proc/%s/stat", e->d_name);
		if (!read_file(path, b, sizeof b)) continue;
		char *l = strchr(b, '('), *r = strrchr(b, ')');
		if (!l || !r) continue;
		Proc *p = &cur[ncur];
		memset(p, 0, sizeof *p);
		p->pid = atoi(e->d_name);
		snprintf(p->name, sizeof p->name, "%.*s", (int)(r - l - 1), l + 1);
		unsigned long ut, st;
		long rss;
		if (sscanf(r + 2, "%*c %d %*d %d %d %*d %*u %*u %*u %*u %*u %lu %lu %*d %*d %*d %*d %*d %*d %*u %*u %ld", &p->ppid, &p->sid, &p->tty, &ut, &st, &rss) != 6) continue;
		p->kernel = p->ppid == 2 || p->pid == 2;
		if (p->kernel) continue;
		p->ticks = ut + st;
		p->rss = rss * page / 1024;
		snprintf(path, sizeof path, "/proc/%d/statm", p->pid); // memoire propre : sans les fichiers relus du disque (programmes, bibliotheques), que le noyau reprend quand il veut
		long all, shared;
		if (read_file(path, b, sizeof b) && sscanf(b, "%*d %ld %ld", &all, &shared) == 2 && all >= shared) p->rss = (all - shared) * page / 1024;
		snprintf(path, sizeof path, "/proc/%d/io", p->pid);
		if (read_file(path, b, sizeof b)) {
			char *x = strstr(b, "\nread_bytes: "), *y = strstr(b, "\nwrite_bytes: ");
			p->iob = (x ? strtoull(x + 13, NULL, 10) : 0) + (y ? strtoull(y + 14, NULL, 10) : 0);
		}
		int i = 0;
		while (i < nold && old[i].pid != p->pid) i++;
		if (i < nold) {
			snprintf(p->name, sizeof p->name, "%s", old[i].name);
			if (!first && dt > 0 && p->ticks >= old[i].ticks) p->cpu = 100.f * (p->ticks - old[i].ticks) / hz / dt;
			if (!first && dt > 0 && p->iob >= old[i].iob) p->io = (p->iob - old[i].iob) / dt;
		} else full_name(p);
		ncur++;
	}
	if (d) closedir(d);
	if (ncur) qsort(cur, ncur, sizeof *cur, by_use);
	*out = cur;
	return ncur;
}
