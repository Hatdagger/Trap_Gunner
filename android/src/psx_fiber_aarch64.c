/*
 * psx_fiber_aarch64.c — AArch64 backend for psx_fiber.h (Android build).
 *
 * Android's libc (bionic) has no getcontext/makecontext/swapcontext, so the
 * framework's POSIX ucontext backend cannot link there. This file replaces
 * psx_fiber.c in the Android build (cmake/tg_android.cmake) with a small
 * hand-written context switch that saves exactly what the AAPCS64 calling
 * convention says a callee must preserve: x19-x28, the frame pointer (x29),
 * the link register (x30), sp, and the low halves of v8-v15 (d8-d15).
 *
 * Same contract as the framework backends: cooperative, one thread, the
 * entry function never returns.
 */
#include "psx_fiber.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if !defined(__aarch64__)
#  error "psx_fiber_aarch64.c is for AArch64 only"
#endif

/* Saved callee context. Field order is fixed by the assembly below. */
typedef struct psx_fiber_regs {
    uint64_t x19_x28[10]; /*   0 .. 72  */
    uint64_t fp;          /*  80        */
    uint64_t lr;          /*  88        */
    uint64_t sp;          /*  96        */
    uint64_t pad;         /* 104        */
    uint64_t d8_d15[8];   /* 112 .. 168 */
} psx_fiber_regs;

typedef struct psx_fiber_impl {
    psx_fiber_regs  regs;   /* must stay first */
    void*           stack;  /* NULL for the thread-fiber */
    psx_fiber_entry entry;
    void*           arg;
} psx_fiber_impl;

/* void psx_fiber_swap_regs(psx_fiber_regs* save, const psx_fiber_regs* load) */
void psx_fiber_swap_regs(psx_fiber_regs* save, const psx_fiber_regs* load);
__asm__(
    ".text\n"
    ".p2align 4\n"
    ".globl psx_fiber_swap_regs\n"
    ".hidden psx_fiber_swap_regs\n"
    ".type psx_fiber_swap_regs, %function\n"
    "psx_fiber_swap_regs:\n"
    "    stp x19, x20, [x0, #0]\n"
    "    stp x21, x22, [x0, #16]\n"
    "    stp x23, x24, [x0, #32]\n"
    "    stp x25, x26, [x0, #48]\n"
    "    stp x27, x28, [x0, #64]\n"
    "    stp x29, x30, [x0, #80]\n"
    "    mov x9, sp\n"
    "    str x9, [x0, #96]\n"
    "    stp d8,  d9,  [x0, #112]\n"
    "    stp d10, d11, [x0, #128]\n"
    "    stp d12, d13, [x0, #144]\n"
    "    stp d14, d15, [x0, #160]\n"
    "    ldp x19, x20, [x1, #0]\n"
    "    ldp x21, x22, [x1, #16]\n"
    "    ldp x23, x24, [x1, #32]\n"
    "    ldp x25, x26, [x1, #48]\n"
    "    ldp x27, x28, [x1, #64]\n"
    "    ldp x29, x30, [x1, #80]\n"
    "    ldr x9, [x1, #96]\n"
    "    mov sp, x9\n"
    "    ldp d8,  d9,  [x1, #112]\n"
    "    ldp d10, d11, [x1, #128]\n"
    "    ldp d12, d13, [x1, #144]\n"
    "    ldp d14, d15, [x1, #160]\n"
    "    ret\n"
    ".size psx_fiber_swap_regs, .-psx_fiber_swap_regs\n"
);

/* First entry into a new fiber lands here (its lr), with the fiber in x19. */
void psx_fiber_first_entry(void);
__asm__(
    ".text\n"
    ".p2align 4\n"
    ".globl psx_fiber_first_entry\n"
    ".hidden psx_fiber_first_entry\n"
    ".type psx_fiber_first_entry, %function\n"
    "psx_fiber_first_entry:\n"
    "    mov x29, #0\n"          /* terminate frame-pointer chains (unwinders) */
    "    mov x0, x19\n"
    "    bl  psx_fiber_run\n"
    "    brk #0\n"
    ".size psx_fiber_first_entry, .-psx_fiber_first_entry\n"
);

/* Cooperative + single-threaded, so a plain static tracks who's running. */
static psx_fiber_impl* s_current = NULL;

__attribute__((visibility("hidden"), noreturn, used))
void psx_fiber_run(psx_fiber_impl* f)
{
    f->entry(f->arg);
    /* The BIOS thread entry never returns normally. Reaching here is a bug. */
    abort();
}

psx_fiber_t psx_fiber_convert_thread(void)
{
    if (!s_current) {
        psx_fiber_impl* f = (psx_fiber_impl*)calloc(1, sizeof(*f));
        if (!f) return NULL;
        s_current = f;   /* runs on the real thread stack */
    }
    return (psx_fiber_t)s_current;
}

psx_fiber_t psx_fiber_current(void) { return (psx_fiber_t)s_current; }

psx_fiber_t psx_fiber_create(size_t stack_size, psx_fiber_entry entry, void* arg)
{
    if (stack_size < 64 * 1024) stack_size = 64 * 1024;
    stack_size = (stack_size + 15) & ~(size_t)15;
    psx_fiber_impl* f = (psx_fiber_impl*)calloc(1, sizeof(*f));
    if (!f) return NULL;
    f->stack = malloc(stack_size);
    if (!f->stack) { free(f); return NULL; }
    f->entry = entry;
    f->arg   = arg;
    uintptr_t top = ((uintptr_t)f->stack + stack_size) & ~(uintptr_t)15;
    memset(&f->regs, 0, sizeof(f->regs));
    f->regs.x19_x28[0] = (uint64_t)(uintptr_t)f;            /* x19 = fiber */
    f->regs.lr = (uint64_t)(uintptr_t)&psx_fiber_first_entry;
    f->regs.sp = (uint64_t)top;
    return (psx_fiber_t)f;
}

void psx_fiber_switch(psx_fiber_t target)
{
    psx_fiber_impl* to   = (psx_fiber_impl*)target;
    psx_fiber_impl* from = s_current;
    if (!to || !from || to == from) return;
    s_current = to;
    psx_fiber_swap_regs(&from->regs, &to->regs);
    /* Resumed: s_current was set back to `from` by whoever switched here. */
}

void psx_fiber_destroy(psx_fiber_t fiber)
{
    psx_fiber_impl* f = (psx_fiber_impl*)fiber;
    if (!f) return;
    if (f == s_current) s_current = NULL;
    free(f->stack);
    free(f);
}
