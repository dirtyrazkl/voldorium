/* Android (Quest) stand-ins for getcontext / makecontext / setcontext / swapcontext, which
   Bionic does not have: just what threads.c and netplay.c use (start a function on its own stack,
   switch between two stacks). arm64 only: saves the callee-saved registers x19-x30, sp, d8-d15. */
#ifndef M1_CTX_ARM64_H
#define M1_CTX_ARM64_H
#include <stddef.h>
#include <string.h>
typedef struct
{
	unsigned long long r[13];	/* x19..x28, x29 (fp), x30 (lr = where to continue), sp */
	double d[8];				/* d8..d15 */
	struct { void *ss_sp; size_t ss_size; } uc_stack;
	void *uc_link;
} m1_ucontext_t;
#define ucontext_t m1_ucontext_t
__attribute__((naked, noinline, used)) static int m1_swapcontext(m1_ucontext_t *from, const m1_ucontext_t *to)
{
	__asm__ volatile(
		"stp x19, x20, [x0, #0]\n stp x21, x22, [x0, #16]\n stp x23, x24, [x0, #32]\n"
		"stp x25, x26, [x0, #48]\n stp x27, x28, [x0, #64]\n stp x29, x30, [x0, #80]\n"
		"mov x9, sp\n str x9, [x0, #96]\n"
		"stp d8, d9, [x0, #104]\n stp d10, d11, [x0, #120]\n stp d12, d13, [x0, #136]\n stp d14, d15, [x0, #152]\n"
		"ldp x19, x20, [x1, #0]\n ldp x21, x22, [x1, #16]\n ldp x23, x24, [x1, #32]\n"
		"ldp x25, x26, [x1, #48]\n ldp x27, x28, [x1, #64]\n ldp x29, x30, [x1, #80]\n"
		"ldr x9, [x1, #96]\n mov sp, x9\n"
		"ldp d8, d9, [x1, #104]\n ldp d10, d11, [x1, #120]\n ldp d12, d13, [x1, #136]\n ldp d14, d15, [x1, #152]\n"
		"mov x0, #0\n ret\n");
}
static inline int m1_getcontext(m1_ucontext_t *uc) { memset(uc, 0, sizeof(*uc)); return 0; }	/* only used before makecontext */
static inline void m1_makecontext(m1_ucontext_t *uc, void (*fn)(void), int argc)
{
	(void)argc;
	memset(uc->r, 0, sizeof(uc->r));
	memset(uc->d, 0, sizeof(uc->d));
	uc->r[11] = (unsigned long long)(size_t)fn;	/* lr: "returns" into fn, which never returns */
	uc->r[12] = ((unsigned long long)(size_t)uc->uc_stack.ss_sp + uc->uc_stack.ss_size) & ~15ull;
}
static inline int m1_setcontext(const m1_ucontext_t *uc)
{
	m1_ucontext_t dummy;
	m1_swapcontext(&dummy, uc);
	return -1;
}
#define getcontext m1_getcontext
#define makecontext m1_makecontext
#define setcontext m1_setcontext
#define swapcontext m1_swapcontext
#endif
