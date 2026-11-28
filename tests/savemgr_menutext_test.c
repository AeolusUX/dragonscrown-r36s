/* SPDX-License-Identifier: GPL-2.0-or-later
 * Host test for savemgr.c (safe writes, backups, manifest check, import) and
 * menutext.c (the Exit Game label edit), on synthetic data only.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/menutext.h"
#include "../src/savemgr.h"

/* Stubs for hle.c / hle_kernel.c. */
static char g_save[512];
const char *hle_save_dir(void) { return g_save; }
static void *g_block;
static uint32_t g_block_size;
unsigned hle_memblocks(void **base, uint32_t *size, unsigned max)
{
    if (!g_block || !max)
        return 0;
    base[0] = g_block;
    size[0] = g_block_size;
    return 1;
}

int guest_save_rows_active(void) { return 1; }

static int failures;
#define CHECK(c)                                                         \
    do {                                                                 \
        if (!(c)) {                                                      \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            failures++;                                                  \
        }                                                                \
    } while (0)

static void put(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    fputs(text, f);
    fclose(f);
}

static int slurp(const char *path, char *out, size_t n)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return -1;
    size_t k = fread(out, 1, n - 1, f);
    out[k] = 0;
    fclose(f);
    return 0;
}

static int count_prefix(const char *dir, const char *prefix)
{
    DIR *d = opendir(dir);
    int n = 0;
    struct dirent *e;
    while (d && (e = readdir(d)))
        if (!strncmp(e->d_name, prefix, strlen(prefix)))
            n++;
    if (d)
        closedir(d);
    return n;
}

static void test_savemgr(const char *root)
{
    char p[2048], q[2048], buf[256];
    snprintf(g_save, sizeof(g_save), "%s/save", root);
    mkdir(g_save, 0755);
    snprintf(p, sizeof(p), "%s/sce_sys", g_save);
    mkdir(p, 0755);
    savemgr_init(); /* empty save: nothing to do */

    /* Safe writes: whole file, then a write at an offset keeps the rest. */
    snprintf(p, sizeof(p), "%s/SAVE0.DAT", g_save);
    CHECK(savemgr_write_file(p, "hello world", 11, 0, 1) == 0);
    CHECK(savemgr_write_file(p, "THERE", 5, 6, 0) == 0);
    CHECK(slurp(p, buf, sizeof(buf)) == 0 && !strcmp(buf, "hello THERE"));
    snprintf(q, sizeof(q), "%s/sce_sys/dcrt_slot0", g_save);
    CHECK(savemgr_write_file(q, "slot", 4, 0, 1) == 0);
    snprintf(q, sizeof(q), "%s/.dcrt-tmp-SAVE0.DAT", g_save);
    CHECK(access(q, F_OK) != 0); /* no temporary file left */

    /* Backups: the first save makes an automatic one, a second right after
     * doesn't; overwriting a slot always does. */
    char backups[1024];
    snprintf(backups, sizeof(backups), "%s/save-backups", root);
    savemgr_before_save(-1);
    savemgr_after_save();
    savemgr_before_save(-1);
    savemgr_after_save();
    CHECK(count_prefix(backups, "auto-") == 1);
    savemgr_before_save(0);
    CHECK(count_prefix(backups, "before-overwrite-slot0-") == 1);
    char name[256];
    CHECK(savemgr_backup("manual", name, sizeof(name)) == 0 && !strncmp(name, "manual-", 7));
    snprintf(q, sizeof(q), "%s/%s/SAVE0.DAT", backups, name);
    CHECK(slurp(q, buf, sizeof(buf)) == 0 && !strcmp(buf, "hello THERE"));

    /* The manifest matches; an outside change is noticed and kept. */
    savemgr_after_save();
    savemgr_init();
    CHECK(count_prefix(backups, "check-failed-") == 0);
    put(p, "changed outside");
    savemgr_init();
    CHECK(count_prefix(backups, "check-failed-") == 1);

    /* Import: a backup folder dropped into save-import replaces the save,
     * the old one is backed up and save-import is emptied. */
    char imp[1024], sub[1100];
    snprintf(imp, sizeof(imp), "%s/save-import", root);
    mkdir(imp, 0755);
    snprintf(sub, sizeof(sub), "%s/mysave", imp);
    mkdir(sub, 0755);
    snprintf(q, sizeof(q), "%s/sce_sys", sub);
    mkdir(q, 0755);
    snprintf(q, sizeof(q), "%s/sce_sys/dcrt_slot0", sub);
    put(q, "slot");
    snprintf(q, sizeof(q), "%s/SAVE0.DAT", sub);
    put(q, "imported");
    savemgr_init(); /* only notes it */
    CHECK(slurp(p, buf, sizeof(buf)) == 0 && !strcmp(buf, "changed outside"));
    char why[128];
    CHECK(savemgr_import_now(why, sizeof(why)) == 1);
    CHECK(slurp(p, buf, sizeof(buf)) == 0 && !strcmp(buf, "imported"));
    CHECK(count_prefix(backups, "before-import-") == 1);
    CHECK(count_prefix(backups, "imported-") == 1);
    CHECK(count_prefix(imp, "mysave") == 0);

    /* A PS Vita save (sdslot.dat, no dcrt slot files) gets slot files. */
    snprintf(sub, sizeof(sub), "%s/PCSE00019", imp);
    mkdir(sub, 0755);
    snprintf(q, sizeof(q), "%s/sce_sys", sub);
    mkdir(q, 0755);
    snprintf(q, sizeof(q), "%s/sce_sys/sdslot.dat", sub);
    {
        static uint8_t sd[0x400 + 256 * 0x400];
        memcpy(sd, "SDSL\0\0\0\0\0\1", 10);
        sd[0x200] = 1;
        memcpy(sd + 0x400 + 0x304, "\x07\0\0\0", 4);
        FILE *f = fopen(q, "wb");
        fwrite(sd, 1, sizeof(sd), f);
        fclose(f);
    }
    snprintf(q, sizeof(q), "%s/SAVE0.DAT", sub);
    put(q, "from vita");
    CHECK(savemgr_import_now(why, sizeof(why)) == 1);
    CHECK(slurp(p, buf, sizeof(buf)) == 0 && !strcmp(buf, "from vita"));
    snprintf(q, sizeof(q), "%s/sce_sys/dcrt_slot0", g_save);
    {
        struct stat st;
        CHECK(stat(q, &st) == 0 && st.st_size == 0x34C);
    }
    CHECK(savemgr_import_now(why, sizeof(why)) == 0); /* emptied */

    /* A save manager's zip export (PCSE00019/ inside, deflated). */
    snprintf(q, sizeof(q),
             "python3 -c \"import zipfile,sys; z=zipfile.ZipFile(sys.argv[1]+'/PCSE00019-00000000.zip','w',"
             "zipfile.ZIP_DEFLATED); z.writestr('PCSE00019/SAVE0.DAT','zipped'*100); "
             "z.writestr('PCSE00019/sce_sys/param.sfo','x'); z.writestr('../evil','x'); z.close()\" '%s'",
             imp);
    CHECK(system(q) == 0);
    CHECK(savemgr_import_now(why, sizeof(why)) == 1);
    CHECK(slurp(p, buf, sizeof(buf)) == 0 && !strncmp(buf, "zippedzipped", 12));
    snprintf(q, sizeof(q), "%s/sce_sys/dcrt_slot0", g_save);
    CHECK(access(q, F_OK) == 0); /* kept from the save it replaced */
    snprintf(q, sizeof(q), "%s/../evil", imp);
    CHECK(access(q, F_OK) != 0);

    /* An encrypted (unreadable) slot table is refused, the save kept. */
    snprintf(sub, sizeof(sub), "%s/enc", imp);
    mkdir(sub, 0755);
    snprintf(q, sizeof(q), "%s/sce_sys", sub);
    mkdir(q, 0755);
    snprintf(q, sizeof(q), "%s/sce_sys/sdslot.dat", sub);
    put(q, "garbage");
    snprintf(q, sizeof(q), "%s/SAVE0.DAT", sub);
    put(q, "enc");
    CHECK(savemgr_import_now(why, sizeof(why)) == -1);
    CHECK(slurp(p, buf, sizeof(buf)) == 0 && !strncmp(buf, "zippedzipped", 12));
    snprintf(q, sizeof(q), "rm -rf '%s'/enc", imp);
    CHECK(system(q) == 0);
    /* Same with no slot table but a noise-like SAVE0.DAT. */
    snprintf(q, sizeof(q), "mkdir -p '%s'/enc2 && head -c 100000 /dev/urandom > '%s'/enc2/SAVE0.DAT", imp, imp);
    CHECK(system(q) == 0);
    CHECK(savemgr_import_now(why, sizeof(why)) == -1);
    CHECK(slurp(p, buf, sizeof(buf)) == 0 && !strncmp(buf, "zippedzipped", 12));
    snprintf(q, sizeof(q), "rm -rf '%s'/enc2", imp);
    CHECK(system(q) == 0);

    /* Something that isn't a dcrt save is left alone. */
    snprintf(q, sizeof(q), "%s/notes.txt", imp);
    put(q, "x");
    CHECK(savemgr_import_now(why, sizeof(why)) == -1);
    CHECK(slurp(p, buf, sizeof(buf)) == 0 && !strncmp(buf, "zippedzipped", 12));
    CHECK(access(q, F_OK) == 0);
}

/* A synthetic message sheet with the three strings in their places. */
static void test_menutext(int filled_table)
{
    const uint32_t size = 0xbbe0, count = 0x57f, strings = 0x20 + count * 4;
    g_block_size = 4 << 20;
    g_block = mmap(NULL, g_block_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    uint8_t *s = (uint8_t *)g_block + 0x123450; /* not aligned to the scan chunks */
    memcpy(s, "FMSB", 4);
    memcpy(s + 4, &size, 4);
    const uint32_t header = 0x20;
    memcpy(s + 8, &header, 4);
    memcpy(s + 0x14, &count, 4);
    uint32_t at = strings;
    for (unsigned i = 0; i < count && at < size - 256; i++) {
        char t[256];
        if (i == 353)
            strcpy(t, "PlayStation$Store");
        else if (i == 360)
            strcpy(t, "Accessing ##(PSSTORE).");
        else if (i == 426)
            strcpy(t, "Connect to ##(PSSTORE)?");
        else if (i == 349)
            strcpy(t, "Download Save Data");
        else if (i == 356)
            strcpy(t, "You can share save data between ##(PSV) and ##(PS3) systems.\nAfter signing into ##(PSN),\n##(DOWNLOAD) save data from the server.");
        else if (i == 422)
            strcpy(t, "In order to share save data between ##(PSV) and ##(PS3),\nyou must choose save data to ##(DOWNLOAD) from the server.\nTo ##(DOWNLOAD), you must be signed in to ##(PSN) with the same online ID as the ##(UPLOAD).");
        else
            snprintf(t, sizeof(t), "s%u", i);
        if (filled_table)
            memcpy(s + 0x20 + i * 4, &at, 4);
        strcpy((char *)s + at, t);
        at += (uint32_t)strlen(t) + 1;
    }
    menutext_note_open(5, "app0:DRACRO.CPK");
    menutext_note_read(5, 0, 2048);
    /* The worker scans after a second. */
    for (int i = 0; i < 40; i++) {
        usleep(100000);
        if (memmem(s, size, "Exit Game", 9))
            break;
    }
    usleep(100000);
    const char *label = memmem(s, size, "Exit Game", 9);
    CHECK(label != NULL);
    if (label && filled_table)
        CHECK(!strcmp(label, "Exit Game"));
    if (label && !filled_table)
        CHECK(!strcmp(label, "Exit Game        ")); /* padded to 17 */
    CHECK(memmem(s, size, "Quit to the launcher.", 21) != NULL);
    CHECK(memmem(s, size, "Exit the game?", 14) != NULL);
    CHECK(memmem(s, size, "Import Save", 11) != NULL);
    CHECK(memmem(s, size, "Download Save Data", 18) == NULL);
    CHECK(memmem(s, size, "Load a save from the save-import folder.", 40) != NULL);
    CHECK(memmem(s, size, "Imports the save in the save-import folder.", 43) != NULL);
    /* The number of strings is unchanged. */
    unsigned n = 0;
    for (uint32_t p = strings; p < at; p++)
        n += s[p] == 0;
    if (!filled_table)
        CHECK(n == count || n == (at - strings ? n : 0));
    munmap(g_block, g_block_size);
    g_block = NULL;
}

int main(void)
{
    char root[] = "/tmp/dcrt-savemgr-XXXXXX";
    if (!mkdtemp(root))
        return 1;
    test_savemgr(root);
    test_menutext(1);
    printf(failures ? "FAILED (%d)\n" : "PASS\n", failures);
    return failures ? 1 : 0;
}
