/* Shared workload for the GL ES vs Vulkan draw-submission benchmark.
 * Mimics dcrt's per-frame pattern: many small textured draws, each with a
 * texture change, a uniform block update and streamed vertices, plus a
 * blend-state change every few draws. Rendering is offscreen (no present). */
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <math.h>

#define W 640
#define H 480
#define NTEX 32
#define TEXSZ 256
#define NUNI 8            /* vec4s of uniforms per draw (128 bytes) */
#define QUADS_PER_FRAME 1800
#define MAX_DRAWS 2048

typedef struct { float x, y, u, v; uint32_t rgba; } Vtx; /* 20 bytes */

static double now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

typedef struct { int draws, frames, warmup, blend_every; } Cfg;

static Cfg parse_cfg(int argc, char **argv) {
    Cfg c = { 60, 300, 30, 4 };
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-d") && i + 1 < argc) c.draws = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-f") && i + 1 < argc) c.frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-b") && i + 1 < argc) c.blend_every = atoi(argv[++i]);
    }
    if (c.draws < 1) c.draws = 1;
    if (c.draws > MAX_DRAWS) c.draws = MAX_DRAWS;
    return c;
}

static void make_tex(int t, uint32_t *px) {
    for (int y = 0; y < TEXSZ; y++)
        for (int x = 0; x < TEXSZ; x++)
            px[y * TEXSZ + x] = 0xff000000u | ((x * 7 + t * 13) & 255) |
                                (((y * 5 + t * 29) & 255) << 8) | (((x ^ y) + t) & 255) << 16;
}

/* Fill one draw's quads (clip-space coords). Vertex data changes every frame
 * so it has to be streamed like dcrt's batches. */
static void fill_quads(Vtx *v, int nquads, int draw, int frame) {
    uint32_t seed = (uint32_t)(draw * 2654435761u) ^ (uint32_t)frame * 40503u;
    for (int q = 0; q < nquads; q++) {
        seed = seed * 1664525u + 1013904223u;
        float x = (float)(seed & 1023) / 1023.f * 1.9f - 0.95f;
        float y = (float)((seed >> 10) & 1023) / 1023.f * 1.9f - 0.95f;
        float s = 0.05f; /* ~16x12 px quads: keeps the GPU cost low */
        uint32_t col = 0x80ffffffu | (seed & 0x00ff00ffu);
        Vtx *o = v + q * 4;
        o[0] = (Vtx){ x, y, 0, 0, col };
        o[1] = (Vtx){ x + s, y, 1, 0, col };
        o[2] = (Vtx){ x + s, y + s, 1, 1, col };
        o[3] = (Vtx){ x, y + s, 0, 1, col };
    }
}

static void fill_uniforms(float *u, int draw, int frame) {
    for (int i = 0; i < NUNI * 4; i++) u[i] = 0.f;
    u[0] = 1.f; u[5] = 1.f; u[10] = 1.f; u[15] = 1.f; /* identity mat4 */
    u[16] = 1.f; u[17] = 1.f; u[18] = 1.f; u[19] = 1.f; /* tint */
    u[20] = (float)(draw & 15) * 0.001f; u[21] = (float)(frame & 63) * 0.0001f;
}

static int cmp_d(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y;
}

static void report(const char *api, const Cfg *c, double *cpu, double *tot, int n) {
    double sc = 0, st = 0;
    for (int i = 0; i < n; i++) { sc += cpu[i]; st += tot[i]; }
    qsort(cpu, n, sizeof(double), cmp_d); qsort(tot, n, sizeof(double), cmp_d);
    printf("RESULT api=%s draws=%d quads=%d frames=%d cpu_submit_ms avg=%.2f p50=%.2f p95=%.2f "
           "frame_ms avg=%.2f p50=%.2f p95=%.2f\n",
           api, c->draws, QUADS_PER_FRAME, n, sc / n, cpu[n / 2], cpu[n * 95 / 100],
           st / n, tot[n / 2], tot[n * 95 / 100]);
    fflush(stdout);
}
