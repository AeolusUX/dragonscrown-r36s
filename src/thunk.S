/* SPDX-License-Identifier: GPL-2.0-or-later
 * Common entry for unimplemented imports. Each per-import thunk loads its
 * import index into r12 and jumps here. We save r0-r3 so the dispatcher can
 * log the first four arguments, call it, and return its r0 to the game.
 */
    .syntax unified
    .arm
    .text
    .global dc_import_trampoline
    .type dc_import_trampoline, %function
dc_import_trampoline:
    push    {r0-r3}
    push    {r4, lr}
    mov     r0, r12
    add     r1, sp, #8
    bl      dc_import_dispatch
    pop     {r4, lr}
    add     sp, sp, #16
    bx      lr
    .size dc_import_trampoline, .-dc_import_trampoline

/* Tracing entry for bound imports (DCRT_TRACE_HLE). Saves the integer and
 * VFP argument registers, logs the call, then tail-jumps to the real
 * implementation with the game's lr and stack untouched, so stack-passed
 * and floating-point arguments still arrive. regs[] seen by the dispatcher:
 * r0 r1 r2 r3 r12 lr. */
    .global dc_trace_trampoline
    .type dc_trace_trampoline, %function
dc_trace_trampoline:
    push    {r0-r3, r12, lr}
    vpush   {d0-d7}
    mov     r0, r12
    add     r1, sp, #64
    bl      dc_trace_dispatch
    mov     r12, r0
    vpop    {d0-d7}
    pop     {r0-r3}
    add     sp, sp, #4
    pop     {lr}
    bx      r12
    .size dc_trace_trampoline, .-dc_trace_trampoline
    .section .note.GNU-stack,"",%progbits
