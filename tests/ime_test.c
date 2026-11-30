/* SPDX-License-Identifier: GPL-3.0-or-later
 * Tests ime.c: Hangul composition and the Zhuyin / Pinyin lookup. */
#include <stdio.h>
#include <string.h>

#include "../src/ime.h"

static int failures;

static int utf16(const char *s, uint16_t *out)
{
    int n = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        int c = *p, k = 1;
        if (c >= 0xe0) { c = ((c & 15) << 12) | ((p[1] & 0x3f) << 6) | (p[2] & 0x3f); k = 3; }
        else if (c >= 0xc0) { c = ((c & 31) << 6) | (p[1] & 0x3f); k = 2; }
        out[n++] = (uint16_t)c;
        p += k;
    }
    return n;
}

static void hangul(const char *keys, const char *want)
{
    uint16_t k[64], w[64], out[64];
    int nk = utf16(keys, k), nw = utf16(want, w);
    int n = ime_hangul_compose(k, nk, out, 64);
    if (n != nw || memcmp(out, w, (size_t)n * 2)) {
        printf("FAIL hangul %s -> want %s, got", keys, want);
        for (int i = 0; i < n; i++)
            printf(" U+%04X", out[i]);
        printf("\n");
        failures++;
    }
}

static void first(const char *what, int n, const uint16_t *got, const char *want)
{
    uint16_t w[8];
    utf16(want, w);
    if (n < 1 || got[0] != w[0]) {
        printf("FAIL %s: want %s first, got U+%04X (%d candidates)\n", what, want, n ? got[0] : 0, n);
        failures++;
    }
}

int main(void)
{
    hangul("ㅎㅏㄴㄱㅡㄹ", "한글");
    hangul("ㄷㅏㄹㄱ", "닭");        /* double final */
    hangul("ㄷㅏㄹㄱㅇㅣ", "닭이");
    hangul("ㄷㅏㄹㄱㅣ", "달기");    /* second half moves on */
    hangul("ㅇㅏㄴㅕㅇ", "아녕");      /* final moves to the next syllable */
    hangul("ㅇㅏㄴㄴㅕㅇ", "안녕");
    hangul("ㄱㅗㅏ", "과");          /* double vowel */
    hangul("ㅇㅜㅣ", "위");
    hangul("ㄱㄱ", "ㄱㄱ");
    hangul("ㅏ", "ㅏ");
    hangul("ㅃㅏㅇ", "빵");
    hangul("ㄱㅏㅃ", "가ㅃ");        /* ㅃ can't be a final */
    hangul("ㅅㅏㄹㅁ", "삶");
    hangul("ㄱㅏㅄ", "값");

    uint16_t c[256];
    uint16_t zy[3] = {0x3113, 0x3128, 0x3125}; /* ㄓㄨㄥ */
    first("zhuyin zhong", ime_lookup_zhuyin(zy, 0, c, 256), c, "中");
    first("pinyin zhong", ime_lookup_pinyin("zhong", 0, c, 256), c, "中");
    first("pinyin shi4", ime_lookup_pinyin("shi", 4, c, 256), c, "是");
    first("pinyin wo", ime_lookup_pinyin("wo", 0, c, 256), c, "我");
    first("pinyin ni", ime_lookup_pinyin("ni", 0, c, 256), c, "你");
    first("pinyin nv", ime_lookup_pinyin("nv", 0, c, 256), c, "女");
    first("pinyin lue", ime_lookup_pinyin("lue", 0, c, 256), c, "略");
    uint16_t de[3] = {0x3109, 0, 0x311c}; /* ㄉㄜ */
    first("zhuyin de5", ime_lookup_zhuyin(de, 5, c, 256), c, "的");
    if (ime_lookup_pinyin("xyz", 0, c, 256) != 0) {
        printf("FAIL xyz has candidates\n");
        failures++;
    }
    printf(failures ? "FAILED (%d)\n" : "PASS\n", failures);
    return failures ? 1 : 0;
}
