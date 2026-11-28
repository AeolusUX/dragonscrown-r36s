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

/* The title menu's Store row, shown as "Exit Game". 0x812f839c is the
 * game's handler for that row: it runs every game tick from the moment the
 * row is chosen, through the "Exit the game?" prompt, until shortly after
 * YES, and for no other row. After YES the game starts the network check
 * (sceNetCheckDialogInit, hle_net.c), which also comes before uploading or
 * downloading a save, but only the Store row has its handler running then.
 * So the game quits at the network check when the handler ran within the
 * last two seconds: after YES, never on NO, never on the save rows.
 *   DCRT_STORE_ROW unset or "confirm": that (default)
 *   DCRT_STORE_ROW=now     quit as soon as the row is chosen, no prompt
 *   DCRT_STORE_ROW=probe   only log each handler call
 *   DCRT_STORE_ROW=0       leave the game code alone */
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

void dc_store_row_tramp(void);
void dcrt_perf_summary(const char *why) __attribute__((weak));

enum { ROW_OFF, ROW_CONFIRM, ROW_NOW, ROW_PROBE };
static int g_store_row_mode;
static volatile int64_t g_store_row_last_ms = -1000000;

static int64_t now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void quit(const char *where)
{
    fprintf(stderr, "[dcrt] Exit Game (%s): quitting\n", where);
    if (dcrt_perf_summary)
        dcrt_perf_summary("Exit Game");
    fflush(NULL);
    _exit(0);
}

void dc_store_row_hit(const uint32_t *regs)
{
    const int64_t ms = now_ms();
    if (g_store_row_mode == ROW_PROBE)
        fprintf(stderr, "[dcrt] store row: hit at %lld ms r0=%#x r1=%#x r2=%#x r3=%#x lr=%#x\n",
                (long long)ms, regs[0], regs[1], regs[2], regs[3], regs[5]);
    else if (g_store_row_last_ms < ms - 2000)
        fprintf(stderr, "[dcrt] Exit Game chosen\n");
    g_store_row_last_ms = ms;
    if (g_store_row_mode == ROW_NOW)
        quit("store row");
}

void guest_store_row_netcheck(void)
{
    if (g_store_row_mode == ROW_CONFIRM && now_ms() - g_store_row_last_ms <= 2000)
        quit("confirmed");
}

void guest_patch_install(uint32_t base, uint32_t size)
{
    const char *v = getenv("DCRT_STORE_ROW");
    g_store_row_mode = !v || !*v || !strcmp(v, "confirm") ? ROW_CONFIRM
                       : !strcmp(v, "now")                ? ROW_NOW
                       : !strcmp(v, "probe")              ? ROW_PROBE
                                                          : ROW_OFF;
    const char *e = getenv("DCRT_STORE_EXIT");
    if (e && !strcmp(e, "0"))
        g_store_row_mode = ROW_OFF;
    if (g_store_row_mode == ROW_OFF)
        return;
    /* Only in the game itself: another executable (the synthetic test,
     * another build) may not even map this address. */
    if (0x812f839cu < base || 0x812f839cu + 8 > (uint64_t)base + size) {
        g_store_row_mode = ROW_OFF;
        return;
    }
    static const uint8_t k_store_row[8] = {0x2d, 0xe9, 0xf0, 0x47, 0x07, 0x1c, 0x88, 0x46};
    if (guest_hook_thumb(0x812f839c, k_store_row, (void *)dc_store_row_tramp))
        g_store_row_mode = ROW_OFF;
}
