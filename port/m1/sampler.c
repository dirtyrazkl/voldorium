/* Quest: a tiny sampling profiler for the game thread (the headset blocks simpleperf).
 * M1_SAMPLE=1 (quest_env.txt): 1000 times a second of the thread's own CPU time, the code address
 * it runs (pc) and its caller (lr) are noted; every 20 s the counts go to samples.txt in the
 * app's folder as "count  lib+offset  caller lib+offset", most first. Symbol names: on the PC
 * with llvm-symbolizer and the unstripped libraries (work/quest/symfs). Android only. */
#if defined(__ANDROID__)
#include <signal.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <dlfcn.h>
#include <ucontext.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/syscall.h>

#define NS (1 << 18)
static uint64_t s_pc[NS], s_lr[NS];
static volatile unsigned s_n;

static void on_prof(int sig, siginfo_t *si, void *uc_)
{
	(void)sig, (void)si;
	ucontext_t *uc = uc_;
	const unsigned i = s_n;
	if (i < NS)
	{
		s_pc[i] = uc->uc_mcontext.pc;
		s_lr[i] = uc->uc_mcontext.regs[30];
		s_n = i + 1;
	}
}

typedef struct { uint64_t pc, lr; unsigned n; } Ent;
static int ent_cmp(const void *a, const void *b) { return (int)((const Ent *)b)->n - (int)((const Ent *)a)->n; }
static int key_cmp(const void *a, const void *b)
{
	const Ent *x = a, *y = b;
	return x->pc != y->pc ? (x->pc < y->pc ? -1 : 1) : x->lr != y->lr ? (x->lr < y->lr ? -1 : 1) : 0;
}
static void where(char *o, size_t on, uint64_t a)
{
	Dl_info d;
	if (dladdr((void *)a, &d) && d.dli_fname)
	{
		const char *b = strrchr(d.dli_fname, '/');
		snprintf(o, on, "%s+0x%llx", b ? b + 1 : d.dli_fname, (unsigned long long)(a - (uint64_t)d.dli_fbase));
	}
	else
		snprintf(o, on, "?0x%llx", (unsigned long long)a);
}

static void *writer(void *arg)
{
	const char *path = arg;
	for (;;)
	{
		sleep(20);
		const unsigned n = s_n;
		Ent *e = malloc(sizeof(Ent) * (n ? n : 1));
		for (unsigned i = 0; i < n; i++)
			e[i] = (Ent){ s_pc[i], s_lr[i], 1 };
		qsort(e, n, sizeof(Ent), key_cmp);
		unsigned m = 0;
		for (unsigned i = 0; i < n; i++)
			if (m && e[m - 1].pc == e[i].pc && e[m - 1].lr == e[i].lr)
				e[m - 1].n++;
			else
				e[m++] = e[i];
		qsort(e, m, sizeof(Ent), ent_cmp);
		FILE *f = fopen(path, "w");
		if (f)
		{
			fprintf(f, "%u samples (1 ms of game-thread CPU each)\n", n);
			for (unsigned i = 0; i < m && i < 4000; i++)
			{
				char a[160], b[160];
				where(a, sizeof(a), e[i].pc), where(b, sizeof(b), e[i].lr);
				fprintf(f, "%u %s %s\n", e[i].n, a, b);
			}
			fclose(f);
		}
		free(e);
		if (n >= NS)
			return 0;
	}
}

/* call on the thread to be measured */
void m1_sampler_start(const char *dir)
{
	if (!getenv("M1_SAMPLE") || !atoi(getenv("M1_SAMPLE")))
		return;
	struct sigaction sa = { 0 };
	sa.sa_sigaction = on_prof;
	sa.sa_flags = SA_SIGINFO | SA_RESTART;
	sigaction(SIGPROF, &sa, 0);
	struct sigevent se = { 0 };
	se.sigev_notify = SIGEV_THREAD_ID;
	se.sigev_signo = SIGPROF;
	se._sigev_un._tid = (pid_t)syscall(SYS_gettid);
	timer_t t;
	if (timer_create(CLOCK_THREAD_CPUTIME_ID, &se, &t))
	{
		perror("sampler: timer_create");
		return;
	}
	struct itimerspec it = { { 0, 1000000 }, { 0, 1000000 } };
	timer_settime(t, 0, &it, 0);
	static char path[512];
	snprintf(path, sizeof(path), "%s/samples.txt", dir);
	pthread_t w;
	pthread_create(&w, 0, writer, path);
	printf("sampler: on (1 ms), %s every 20 s\n", path);
}
#endif
