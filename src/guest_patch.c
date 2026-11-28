/* SPDX-License-Identifier: GPL-2.0-or-later
 * See guest_patch.h.
 */
#include "guest_patch.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

int guest_hook_thumb(uint32_t addr, const uint8_t expect[8], void *fn)
{
    uint8_t *p = (uint8_t *)(uintptr_t)addr;
    if (addr & 3) {
        fprintf(stderr, "[dcrt] patch %#x: not 4-byte aligned\n", addr);
        return -1;
    }
    if (memcmp(p, expect, 8)) {
        fprintf(stderr, "[dcrt] patch %#x: unexpected code, left as is (another game version?)\n", addr);
        return -1;
    }
    uint8_t *page = (uint8_t *)((uintptr_t)p & ~(uintptr_t)4095);
    const size_t len = (size_t)(p + 8 - page + 4095) & ~(size_t)4095;
    if (mprotect(page, len, PROT_READ | PROT_WRITE | PROT_EXEC)) {
        fprintf(stderr, "[dcrt] patch %#x: mprotect: %s\n", addr, strerror(errno));
        return -1;
    }
    /* ldr.w pc, [pc, #0]: Thumb-2 F8DF F000. In Thumb state pc reads as
     * the instruction's address + 4, which is the literal here. Loading pc
     * with an even address switches to ARM state, where fn runs. */
    const uint8_t code[4] = {0xDF, 0xF8, 0x00, 0xF0};
    const uint32_t target = (uint32_t)(uintptr_t)fn;
    memcpy(p, code, 4);
    memcpy(p + 4, &target, 4);
    mprotect(page, len, PROT_READ | PROT_EXEC);
    __builtin___clear_cache((char *)p, (char *)p + 8);
    fprintf(stderr, "[dcrt] patch %#x: now calls %p\n", addr, fn);
    return 0;
}

/* The title menu's Store row (shown as "Exit Game"). The game's row handler
 * at 0x812f839c runs the network check and then the store; it is the only
 * path to sceAppUtilStoreBrowse. DCRT_STORE_ROW=probe logs each call,
 * DCRT_STORE_ROW=exit quits there. */
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

void dc_store_row_tramp(void);
void dcrt_perf_summary(const char *why) __attribute__((weak));

static int g_store_row_mode; /* 1 probe, 2 exit */

void dc_store_row_hit(const uint32_t *regs)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    fprintf(stderr, "[dcrt] store row: hit at %ld.%03ld s r0=%#x r1=%#x r2=%#x r3=%#x lr=%#x\n",
            (long)t.tv_sec, t.tv_nsec / 1000000, regs[0], regs[1], regs[2], regs[3], regs[5]);
    if (g_store_row_mode == 2) {
        fprintf(stderr, "[dcrt] Exit Game (store row): quitting\n");
        if (dcrt_perf_summary)
            dcrt_perf_summary("Exit Game");
        fflush(stdout);
        fflush(stderr);
        _exit(0);
    }
}

void guest_patch_install(void)
{
    const char *v = getenv("DCRT_STORE_ROW");
    if (!v)
        return;
    g_store_row_mode = !strcmp(v, "exit") ? 2 : !strcmp(v, "probe") ? 1 : 0;
    if (!g_store_row_mode)
        return;
    static const uint8_t k_store_row[8] = {0x2d, 0xe9, 0xf0, 0x47, 0x07, 0x1c, 0x88, 0x46};
    guest_hook_thumb(0x812f839c, k_store_row, (void *)dc_store_row_tramp);
}
