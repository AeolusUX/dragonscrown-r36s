/* SPDX-License-Identifier: GPL-2.0-or-later
 * On-screen keyboard: see osk.h. The panel is drawn into a 960x544 RGBA
 * picture (the Vita's screen size, so it scales with the game's) that
 * video.c lays over each frame while the keyboard is open.
 */
#include "osk.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "video.h"

#define OW 960
#define OH 544
#define COLS 10
#define ROWS 5 /* 4 rows of characters, then the action row */
#define MAXLEN 512

#define B_SELECT 0x0001
#define B_START 0x0008
#define B_UP 0x0010
#define B_RIGHT 0x0020
#define B_DOWN 0x0040
#define B_LEFT 0x0080
#define B_TRIANGLE 0x1000
#define B_CIRCLE 0x2000
#define B_CROSS 0x4000
#define B_SQUARE 0x8000

static const char *const k_rows[2][4] = {
    {"1234567890", "qwertyuiop", "asdfghjkl'", "zxcvbnm,.?"},
    {"!\"#&()-+=/", "QWERTYUIOP", "ASDFGHJKL:", "ZXCVBNM;_!"},
};
/* Action row: Shift, Space, Delete, Done, spanning 2, 4, 2, 2 columns. */
enum { ACT_SHIFT, ACT_SPACE, ACT_DEL, ACT_DONE };
static const int k_act_start[4] = {0, 2, 6, 8};
static const int k_act_span[4] = {2, 4, 2, 2};
static const char *const k_act_label[4] = {"Shift", "Space", "Delete", "Done"};

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_open, g_state, g_shift, g_cx, g_cy, g_dirty;
static uint16_t g_title[128], g_text[MAXLEN + 1];
static uint32_t g_len, g_max;
static uint32_t g_prev, g_held_dir;
static uint64_t g_repeat_at;
static int g_select_alone, g_swallow;
static uint8_t *g_pic;

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + ts.tv_nsec / 1000000u;
}

static int act_at(int col)
{
    for (int i = 3; i >= 0; i--)
        if (col >= k_act_start[i])
            return i;
    return 0;
}

/* ---- drawing ------------------------------------------------------------ */

static void fill(int x, int y, int w, int h, uint32_t rgba)
{
    for (int yy = y; yy < y + h; yy++) {
        if (yy < 0 || yy >= OH)
            continue;
        for (int xx = x; xx < x + w; xx++) {
            if (xx < 0 || xx >= OW)
                continue;
            uint8_t *d = g_pic + 4 * (yy * OW + xx);
            d[0] = rgba & 0xff;
            d[1] = (rgba >> 8) & 0xff;
            d[2] = (rgba >> 16) & 0xff;
            d[3] = rgba >> 24;
        }
    }
}

static int ascii16(const char *s, uint16_t *out, int n)
{
    int i = 0;
    for (; s[i] && i < n; i++)
        out[i] = (uint8_t)s[i];
    return i;
}

static void label(int x, int y, int w, int h, const uint16_t *t, int n, int px, uint32_t rgb)
{
    int tw = pvf_ui_text(NULL, OW, OH, 0, 0, px, t, n, rgb);
    pvf_ui_text(g_pic, OW, OH, x + (w - tw) / 2, y + (h + px * 7 / 10) / 2, px, t, n, rgb);
}

#define PX 40
#define PY 132
#define KW 88
#define KH 54

static void redraw(void)
{
    memset(g_pic, 0, (size_t)OW * OH * 4);
    fill(0, 0, OW, OH, 0x80000000);             /* dim the game */
    fill(PX - 12, 16, OW - 2 * PX + 24, PY + 5 * KH + 44 - 16, 0xF0302018); /* panel */
    uint16_t t[64];
    if (g_title[0]) {
        int n = 0;
        while (n < 127 && g_title[n])
            n++;
        pvf_ui_text(g_pic, OW, OH, PX, 50, 26, g_title, n, 0xd0e8f0);
    }
    /* Text field with a caret. */
    fill(PX, 64, OW - 2 * PX, 52, 0xFF101010);
    fill(PX, 114, OW - 2 * PX, 2, 0xFF60b0e0);
    int pen = PX + 10;
    int w = pvf_ui_text(NULL, OW, OH, 0, 0, 28, g_text, (int)g_len, 0xffffff);
    if (w > OW - 2 * PX - 30)
        pen -= w - (OW - 2 * PX - 30); /* keep the end in view */
    pvf_ui_text(g_pic, OW, OH, pen, 100, 28, g_text, (int)g_len, 0xffffff);
    fill(pen + w + 2, 72, 3, 36, 0xFFffffff);
    {
        char cnt[32];
        int n = 0;
        unsigned v = g_len, m = g_max;
        char tmp[16];
        int k = 0;
        do tmp[k++] = (char)('0' + v % 10); while ((v /= 10));
        while (k) cnt[n++] = tmp[--k];
        cnt[n++] = '/';
        do tmp[k++] = (char)('0' + m % 10); while ((m /= 10));
        while (k) cnt[n++] = tmp[--k];
        cnt[n] = 0;
        n = ascii16(cnt, t, 63);
        int cw = pvf_ui_text(NULL, OW, OH, 0, 0, 20, t, n, 0);
        pvf_ui_text(g_pic, OW, OH, OW - PX - cw, 50, 20, t, n, 0xa0a0a0);
    }
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < COLS; c++) {
            int x = PX + c * KW, y = PY + r * KH;
            int sel = g_cy == r && g_cx == c;
            fill(x + 3, y + 3, KW - 6, KH - 6, sel ? 0xFFe0a040 : 0xFF484038);
            t[0] = (uint8_t)k_rows[g_shift][r][c];
            label(x, y, KW, KH, t, 1, 30, sel ? 0x101010 : 0xffffff);
        }
    for (int a = 0; a < 4; a++) {
        int x = PX + k_act_start[a] * KW, y = PY + 4 * KH;
        int sel = g_cy == 4 && act_at(g_cx) == a;
        uint32_t base = a == ACT_DONE ? 0xFF407040 : (a == ACT_SHIFT && g_shift) ? 0xFF706040 : 0xFF383430;
        fill(x + 3, y + 3, k_act_span[a] * KW - 6, KH - 6, sel ? 0xFFe0a040 : base);
        int n = ascii16(k_act_label[a], t, 63);
        label(x, y, k_act_span[a] * KW, KH, t, n, 26, sel ? 0x101010 : 0xffffff);
    }
    static const char *help =
        "A type    B delete    X space    Y shift    Start done    Select cancel";
    uint16_t h16[96];
    int n = ascii16(help, h16, 95);
    label(PX, PY + 5 * KH + 4, OW - 2 * PX, 30, h16, n, 20, 0xb0b0b0);
    g_dirty = 1;
}

/* ---- input -------------------------------------------------------------- */

static void type_char(uint16_t c)
{
    if (g_len < g_max && g_len < MAXLEN)
        g_text[g_len++] = c;
}

static void press(void)
{
    if (g_cy < 4) {
        type_char((uint8_t)k_rows[g_shift][g_cy][g_cx]);
        return;
    }
    switch (act_at(g_cx)) {
    case ACT_SHIFT: g_shift ^= 1; break;
    case ACT_SPACE: type_char(' '); break;
    case ACT_DEL: if (g_len) g_len--; break;
    case ACT_DONE: g_state = 1; break;
    }
}

static void move(uint32_t dir)
{
    if (dir & B_UP)
        g_cy = (g_cy + ROWS - 1) % ROWS;
    if (dir & B_DOWN)
        g_cy = (g_cy + 1) % ROWS;
    if (dir & (B_LEFT | B_RIGHT)) {
        if (g_cy == 4) {
            int a = act_at(g_cx);
            a = (a + ((dir & B_LEFT) ? 3 : 1)) % 4;
            g_cx = k_act_start[a];
        } else {
            g_cx = (g_cx + ((dir & B_LEFT) ? COLS - 1 : 1)) % COLS;
        }
    }
}

static int input_hook(uint32_t b, uint8_t lx, uint8_t ly)
{
    pthread_mutex_lock(&g_lock);
    /* The button that finished the keyboard (Cross on Done, Start) is kept
     * from the game until everything is released; otherwise the game saw
     * Cross still held and picked the message slot again at once. */
    if (g_swallow) {
        if (b) {
            pthread_mutex_unlock(&g_lock);
            return 1;
        }
        g_swallow = 0;
    }
    if (!g_open || g_state) {
        pthread_mutex_unlock(&g_lock);
        return 0;
    }
    if (lx < 48) b |= B_LEFT;
    if (lx > 208) b |= B_RIGHT;
    if (ly < 48) b |= B_UP;
    if (ly > 208) b |= B_DOWN;
    uint32_t down = b & ~g_prev;
    uint32_t dir = b & (B_UP | B_DOWN | B_LEFT | B_RIGHT);
    uint64_t now = now_ms();
    int changed = 0;
    if (dir != g_held_dir) {
        g_held_dir = dir;
        if (dir) {
            move(dir);
            changed = 1;
        }
        g_repeat_at = now + 300;
    } else if (dir && now >= g_repeat_at) {
        move(dir);
        changed = 1;
        g_repeat_at = now + 90;
    }
    if (down & B_CROSS) { press(); changed = 1; }
    if ((down & B_CIRCLE) && g_len) { g_len--; changed = 1; }
    if (down & B_TRIANGLE) { type_char(' '); changed = 1; }
    if (down & B_SQUARE) { g_shift ^= 1; changed = 1; }
    if (down & B_START) g_state = 1;
    /* Select cancels on release, unless Start joined it (that quits). */
    if (down & B_SELECT)
        g_select_alone = 1;
    if (b & B_START)
        g_select_alone = 0;
    if ((g_prev & B_SELECT) && !(b & B_SELECT) && g_select_alone)
        g_state = 2;
    g_prev = b;
    if (g_state)
        g_swallow = 1;
    if (changed && !g_state)
        redraw();
    pthread_mutex_unlock(&g_lock);
    return 1;
}

static const uint8_t *overlay_hook(int *dirty)
{
    pthread_mutex_lock(&g_lock);
    const uint8_t *p = g_open && !g_state ? g_pic : NULL;
    *dirty = g_dirty;
    g_dirty = 0;
    pthread_mutex_unlock(&g_lock);
    return p;
}

/* ---- API ---------------------------------------------------------------- */

int osk_open(const uint16_t *title, const uint16_t *text, uint32_t max)
{
    if (!video_active())
        return -1;
    pthread_mutex_lock(&g_lock);
    if (!g_pic)
        g_pic = malloc((size_t)OW * OH * 4);
    g_title[0] = 0;
    if (title) {
        int i = 0;
        for (; i < 127 && title[i]; i++)
            g_title[i] = title[i];
        g_title[i] = 0;
    }
    g_max = max ? max : MAXLEN;
    g_len = 0;
    if (text)
        while (g_len < g_max && g_len < MAXLEN && text[g_len]) {
            g_text[g_len] = text[g_len];
            g_len++;
        }
    g_open = 1;
    g_state = 0;
    g_shift = 0;
    g_cx = 0;
    g_cy = 1;
    /* Buttons held when the keyboard opens (the Cross that opened it)
     * don't count until released. */
    g_prev = ~0u;
    g_held_dir = B_UP | B_DOWN | B_LEFT | B_RIGHT;
    g_select_alone = 0;
    redraw();
    pthread_mutex_unlock(&g_lock);
    video_set_hooks(input_hook, overlay_hook);
    return 0;
}

int osk_state(void)
{
    pthread_mutex_lock(&g_lock);
    int s = g_state;
    pthread_mutex_unlock(&g_lock);
    return s;
}

void osk_text(uint16_t *out, uint32_t max)
{
    pthread_mutex_lock(&g_lock);
    uint32_t n = g_len < max ? g_len : max;
    memcpy(out, g_text, n * 2);
    out[n] = 0;
    pthread_mutex_unlock(&g_lock);
}

void osk_close(void)
{
    pthread_mutex_lock(&g_lock);
    g_open = 0;
    pthread_mutex_unlock(&g_lock);
}
