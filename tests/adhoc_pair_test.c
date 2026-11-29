/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Host test: two processes in separate network namespaces play host and
 * joiner through the HLE matching functions. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include "hle.h"
#include "hle_adhoc.h"

static void *fn(const char *name)
{
    for (unsigned i = 0; i < hle_adhoc_count; i++)
        if (!strcmp(hle_adhoc_table[i].name, name))
            return (void *)hle_adhoc_table[i].fn;
    fprintf(stderr, "missing %s\n", name);
    exit(2);
}
typedef int (*f_init)(unsigned, void *);
typedef int (*f_create)(int, int, unsigned, int, unsigned, unsigned, int, unsigned, void *);
typedef int (*f_start)(int, int, int, int, int, const void *);
typedef int (*f_sel)(int, const uint32_t *, int, const void *);
typedef int (*f_send)(int, const uint32_t *, int, const void *);
typedef int (*f_stop)(int);

static int is_parent, got_est, got_data, got_ack;
static volatile int done;

static void handler(int id, int ev, uint32_t *addr, int optlen, void *opt)
{
    char a[16];
    inet_ntop(AF_INET, addr, a, 16);
    printf("%s: event %d from %s len %d %.*s\n", is_parent ? "host" : "join", ev, a, optlen,
           optlen, opt ? (char *)opt : "");
    fflush(stdout);
    if (ev == 1 && !is_parent) /* HELLO */
        ((f_sel)fn("sceNetAdhocMatchingSelectTarget"))(id, addr, 5, "join!");
    if (ev == 2 && is_parent) /* REQUEST */
        ((f_sel)fn("sceNetAdhocMatchingSelectTarget"))(id, addr, 3, "ok!");
    if (ev == 7) {
        got_est = 1;
        if (is_parent)
            ((f_send)fn("sceNetAdhocMatchingSendData"))(id, addr, 6, "hello1");
    }
    if (ev == 11) {
        got_data = 1;
        if (!is_parent)
            done = 1;
    }
    if (ev == 12) {
        got_ack = 1;
        done = 1;
    }
}

int main(int argc, char **argv)
{
    is_parent = argc > 1 && !strcmp(argv[1], "host");
    static unsigned char param[0xE0];
    param[0x50] = 1;
    adhoc_netcheck_init(param);
    if (!adhoc_netcheck_ok()) { printf("no address\n"); return 1; }
    ((f_init)fn("sceNetAdhocMatchingInit"))(0x20000, NULL);
    int id = ((f_create)fn("sceNetAdhocMatchingCreate"))(is_parent ? 1 : 2, 4, 101, 2048,
                                                         200000, 200000, 5, 100000, handler);
    int rc = ((f_start)fn("sceNetAdhocMatchingStart"))(id, 0, 0, 0, 4, "room");
    printf("create %d start %d\n", id, rc);
    for (int i = 0; i < 100 && !done; i++)
        usleep(50000);
    usleep(300000);
    ((f_stop)fn("sceNetAdhocMatchingStop"))(id);
    printf("%s result est=%d data=%d ack=%d\n", is_parent ? "host" : "join", got_est, got_data, got_ack);
    return !(got_est && (is_parent ? got_ack : got_data));
}
