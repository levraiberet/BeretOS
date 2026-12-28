// Commandes en arriere-plan : la sortie est rendue en une fois, l'interface n'attend jamais.
#include "bureau.h"
#include "gel.h"
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>

#define JOBS 8
#define MAX_OUT (1 << 20)
static struct { int fd; pid_t pid; char *buf; size_t len; void (*done)(char *, int, int); int arg; } job[JOBS];

static void launch(const char *const argv[], void (*fn)(void), void (*done)(char *, int, int), int arg) {
	for (int i = 0; i < JOBS; i++) {
		if (job[i].pid) continue;
		int p[2];
		if (argv) gel_job_launch(argv);
		if (pipe2(p, O_CLOEXEC)) break;
		pid_t pid = fork();
		if (pid == 0) {
			sigset_t none;
			sigemptyset(&none);
			sigprocmask(SIG_SETMASK, &none, NULL);
			signal(SIGPIPE, SIG_DFL);
			int null = open("/dev/null", O_RDONLY);
			dup2(null, 0); dup2(p[1], 1); dup2(p[1], 2);
			if (fn) { fn(); fflush(NULL); _exit(0); }
			gel_job_join(argv);
			execvp(argv[0], (char *const *)argv);
			_exit(127);
		}
		close(p[1]);
		if (pid < 0) { close(p[0]); break; }
		fcntl(p[0], F_SETFL, O_NONBLOCK);
		job[i].fd = p[0]; job[i].pid = pid; job[i].buf = calloc(1, 1); job[i].len = 0;
		job[i].done = done; job[i].arg = arg;
		return;
	}
	char none[] = "";
	if (done) done(none, -1, arg);
}
void job_run(const char *const argv[], void (*done)(char *, int, int), int arg) { launch(argv, NULL, done, arg); }
void job_call(void (*fn)(void), void (*done)(char *, int, int), int arg) { launch(NULL, fn, done, arg); }

int job_poll_fds(struct pollfd *p, int max) {
	int n = 0;
	for (int i = 0; i < JOBS && n < max; i++) if (job[i].pid) p[n++] = (struct pollfd){job[i].fd, POLLIN, 0};
	return n;
}
void job_handle(void) {
	for (int i = 0; i < JOBS; i++) {
		if (!job[i].pid) continue;
		char tmp[16384];
		ssize_t r = 0;
		while (job[i].fd >= 0 && (r = read(job[i].fd, tmp, sizeof tmp)) > 0) {
			if (job[i].len + r > MAX_OUT) continue; // au-dela, on vide sans garder
			char *b = realloc(job[i].buf, job[i].len + r + 1);
			if (!b) continue;
			memcpy(b + job[i].len, tmp, r);
			job[i].buf = b; job[i].len += r; b[job[i].len] = 0;
		}
		if (r < 0) continue; // EAGAIN
		int st = 0;
		if (job[i].fd >= 0) { close(job[i].fd); job[i].fd = -1; }
		// Sortie fermee mais programme encore la : on repassera, sans jamais attendre.
		if (waitpid(job[i].pid, &st, WNOHANG) == 0) continue;
		char *buf = job[i].buf;
		job[i].pid = 0;
		if (job[i].done) job[i].done(buf, WIFEXITED(st) ? WEXITSTATUS(st) : -1, job[i].arg);
		free(buf);
	}
}
