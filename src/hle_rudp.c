/* SPDX-License-Identifier: GPL-3.0-or-later
 * SceLibRudp: the reliable messages the game sends during ad hoc play.
 *
 * After matching, each handheld opens a P2P socket (hle_adhoc.c, a plain UDP
 * socket), binds one Rudp context per other player and calls sceRudpInitiate
 * with that player's address. From then on the game only polls: every tick
 * sceRudpPollWait tells it which contexts can be read (1), written (2) or
 * have failed (8), and it moves whole messages with sceRudpRead/Write. The
 * game's use of the library was taken from Dragon's Crown Pro PC
 * (src/runtime_rudp.cpp, GPL-2.0-or-later), whose PS4 build drives Rudp the
 * same way.
 *
 * Both ends run this code, so the wire format is our own: every message is
 * one UDP datagram with a sequence number, the receiver acknowledges the
 * last message it delivered in order, and anything not acknowledged is sent
 * again. A link is up once a packet from the other end arrives, and down
 * after sceRudpTerminate on either side or a long silence.
 *
 *   DCRT_TRACE_ADHOC=1   also logs Rudp calls and link changes
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "hle.h"
#include "hle_adhoc.h"

#define R_ERR_NOT_INITIALIZED 0x80770001
#define R_ERR_INVALID_CONTEXT_ID 0x80770003
#define R_ERR_INVALID_ARGUMENT 0x80770004
#define R_ERR_MSG_TOO_LARGE 0x80770012
#define R_ERR_INVALID_POLL_ID 0x8077001f
#define R_ERR_TOO_MANY_CONTEXTS 0x80770020
#define R_ERR_WOULDBLOCK 0x80770016
#define R_ERR_END_OF_DATA 0x80770024

enum { EV_READ = 1, EV_WRITE = 2, EV_FLUSH = 4, EV_ERROR = 8 };

static int g_trace = -1;
static int tracing(void)
{
    if (g_trace < 0) {
        const char *t = getenv("DCRT_TRACE_ADHOC");
        g_trace = t && *t == '1';
    }
    return g_trace;
}
#define TRACE(...)                                                            \
    do {                                                                      \
        if (tracing())                                                        \
            fprintf(stderr, "[dcrt] rudp: " __VA_ARGS__);                     \
    } while (0)
#define NOTE(...) fprintf(stderr, "[dcrt] rudp: " __VA_ARGS__)

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

/* ---- wire format --------------------------------------------------------- */

#define PK_MAGIC 0x50445552u /* "RUDP" */
enum { PK_SYN = 1, PK_DATA, PK_ACK, PK_FIN };

typedef struct {
    uint32_t magic;
    uint8_t type, pad;
    uint16_t src_vport, dst_vport; /* network order */
    uint16_t pad2;
    uint32_t seq; /* DATA: its number (from 1) */
    uint32_t ack; /* last message delivered in order from the other end */
} RHeader;

#define MAX_MSG 65000
#define WINDOW 256          /* unacknowledged messages per link */
#define RTO_MS 60           /* resend after */
#define SYN_MS 100          /* hello while connecting */
#define IDLE_ACK_MS 250     /* keep the other end's timer fed */
#define LINK_TIMEOUT_MS 15000

typedef struct Msg {
    struct Msg *next;
    uint32_t seq;
    uint32_t len;
    uint64_t sent;
    uint8_t data[];
} Msg;

/* ---- contexts and polls ------------------------------------------------- */

#define MAX_CTX 16
#define MAX_POLL 8
#define CTX_BASE 1

typedef struct {
    int used;
    int sock; /* game socket id */
    uint16_t vport;
    int initiated, connected, closed, fin_sent;
    struct sockaddr_in peer;  /* real UDP address */
    uint16_t peer_vport;      /* host order */
    uint64_t last_rx, last_tx, last_syn;
    /* sending */
    uint32_t next_seq;
    Msg *tx_head, *tx_tail;
    int tx_count;
    /* receiving */
    uint32_t rx_done;            /* last seq delivered in order */
    Msg *ooo[WINDOW];            /* rx_done+1+i, out of order */
    Msg *rx_head, *rx_tail;      /* ready for sceRudpRead */
    int ack_due;
    uint64_t bytes_in, bytes_out, resends;
} RCtx;

typedef struct {
    int used;
    uint16_t events[MAX_CTX];
} RPoll;

typedef struct {
    int32_t ctx;
    uint16_t requested, returned;
} RPollEvent;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_inited;
static RCtx g_ctx[MAX_CTX];
static RPoll g_poll[MAX_POLL];
static pthread_t g_io;
static volatile int g_io_run;

static RCtx *ctx_get(int id)
{
    const int i = id - CTX_BASE;
    return i >= 0 && i < MAX_CTX && g_ctx[i].used ? &g_ctx[i] : NULL;
}

static void free_list(Msg **head, Msg **tail)
{
    for (Msg *m = *head, *n; m; m = n) {
        n = m->next;
        free(m);
    }
    *head = NULL;
    if (tail)
        *tail = NULL;
}

static void ctx_clear(RCtx *c)
{
    free_list(&c->tx_head, &c->tx_tail);
    free_list(&c->rx_head, &c->rx_tail);
    for (int i = 0; i < WINDOW; i++) {
        free(c->ooo[i]);
        c->ooo[i] = NULL;
    }
    memset(c, 0, sizeof(*c));
}

static void send_pk(RCtx *c, int type, uint32_t seq, const void *data, uint32_t len)
{
    const int fd = adhoc_socket_fd(c->sock, NULL);
    if (fd < 0)
        return;
    uint8_t buf[sizeof(RHeader) + MAX_MSG];
    RHeader h = {0};
    h.magic = PK_MAGIC;
    h.type = (uint8_t)type;
    /* both ends bind their context to the same Rudp vport (the game uses
     * 20); the address's vport (4649) is the P2P socket's, not the
     * context's, so it is not used to tell links apart */
    h.src_vport = htons(c->vport);
    h.dst_vport = htons(c->vport);
    h.seq = seq;
    h.ack = c->rx_done;
    memcpy(buf, &h, sizeof(h));
    if (len)
        memcpy(buf + sizeof(h), data, len);
    sendto(fd, buf, sizeof(h) + len, MSG_DONTWAIT, (struct sockaddr *)&c->peer, sizeof(c->peer));
    c->last_tx = now_ms();
    if (type == PK_DATA || type == PK_ACK || type == PK_SYN)
        c->ack_due = 0;
}

static void link_down(RCtx *c, const char *why)
{
    if (c->closed)
        return;
    c->closed = 1;
    NOTE("context %d link down (%s): in %llu B, out %llu B, %llu resends\n",
         (int)(c - g_ctx) + CTX_BASE, why, (unsigned long long)c->bytes_in,
         (unsigned long long)c->bytes_out, (unsigned long long)c->resends);
}

/* Drops acknowledged messages. */
static void take_ack(RCtx *c, uint32_t ack)
{
    while (c->tx_head && (int32_t)(ack - c->tx_head->seq) >= 0) {
        Msg *m = c->tx_head;
        c->tx_head = m->next;
        if (!c->tx_head)
            c->tx_tail = NULL;
        c->tx_count--;
        free(m);
    }
}

static void deliver(RCtx *c, Msg *m)
{
    m->next = NULL;
    if (c->rx_tail)
        c->rx_tail->next = m;
    else
        c->rx_head = m;
    c->rx_tail = m;
    c->bytes_in += m->len;
}

static void on_packet(const struct sockaddr_in *from, const uint8_t *buf, size_t n)
{
    if (n < sizeof(RHeader))
        return;
    RHeader h;
    memcpy(&h, buf, sizeof(h));
    if (h.magic != PK_MAGIC)
        return;
    const uint16_t dst = ntohs(h.dst_vport);
    RCtx *c = NULL;
    for (int i = 0; i < MAX_CTX; i++) {
        RCtx *k = &g_ctx[i];
        if (k->used && k->initiated && !k->closed && k->peer.sin_addr.s_addr == from->sin_addr.s_addr &&
            k->vport == dst) {
            c = k;
            break;
        }
    }
    if (!c)
        return;
    c->last_rx = now_ms();
    if (!c->connected) {
        c->connected = 1;
        /* answer from wherever the other end really sends */
        c->peer.sin_port = from->sin_port;
        NOTE("context %d connected to %s:%u\n", (int)(c - g_ctx) + CTX_BASE,
             inet_ntoa(from->sin_addr), ntohs(from->sin_port));
    }
    take_ack(c, h.ack);
    switch (h.type) {
    case PK_SYN:
        c->ack_due = 1;
        break;
    case PK_FIN:
        link_down(c, "closed by the other end");
        break;
    case PK_DATA: {
        const uint32_t len = (uint32_t)(n - sizeof(h));
        const int32_t ahead = (int32_t)(h.seq - c->rx_done);
        c->ack_due = 1;
        if (ahead <= 0 || ahead > WINDOW)
            break; /* old, or too far ahead: the ack makes it come again */
        Msg *m = malloc(sizeof(Msg) + len);
        if (!m)
            break;
        m->seq = h.seq;
        m->len = len;
        memcpy(m->data, buf + sizeof(h), len);
        if (ahead == 1) {
            /* each step forward shifts the waiting list by one; ooo[i]
             * holds rx_done + 2 + i */
            for (;;) {
                deliver(c, m);
                c->rx_done++;
                m = c->ooo[0];
                memmove(c->ooo, c->ooo + 1, sizeof(c->ooo[0]) * (WINDOW - 1));
                c->ooo[WINDOW - 1] = NULL;
                if (!m)
                    break;
            }
        } else if (!c->ooo[ahead - 2]) {
            c->ooo[ahead - 2] = m;
        } else {
            free(m);
        }
        break;
    }
    default:
        break;
    }
}

static void tick(void)
{
    const uint64_t t = now_ms();
    for (int i = 0; i < MAX_CTX; i++) {
        RCtx *c = &g_ctx[i];
        if (!c->used || !c->initiated || c->closed)
            continue;
        if (adhoc_socket_fd(c->sock, NULL) < 0) {
            link_down(c, "socket closed");
            continue;
        }
        if (!c->connected) {
            if (t - c->last_syn >= SYN_MS) {
                c->last_syn = t;
                send_pk(c, PK_SYN, 0, NULL, 0);
            }
            if (t - c->last_rx > LINK_TIMEOUT_MS * 2) /* last_rx = initiate time */
                link_down(c, "no answer");
            continue;
        }
        if (t - c->last_rx > LINK_TIMEOUT_MS) {
            link_down(c, "timed out");
            continue;
        }
        int sent = 0;
        for (Msg *m = c->tx_head; m && sent < 32; m = m->next) {
            if (t - m->sent >= RTO_MS) {
                m->sent = t;
                c->resends++;
                send_pk(c, PK_DATA, m->seq, m->data, m->len);
                sent++;
            }
        }
        if (c->ack_due || t - c->last_tx >= IDLE_ACK_MS)
            send_pk(c, PK_ACK, 0, NULL, 0);
    }
}

static void *io_thread(void *arg)
{
    (void)arg;
    uint8_t *buf = malloc(sizeof(RHeader) + MAX_MSG + 16);
    while (g_io_run) {
        struct pollfd pf[MAX_CTX];
        int nfd = 0;
        pthread_mutex_lock(&g_lock);
        for (int i = 0; i < MAX_CTX; i++) {
            if (!g_ctx[i].used || !g_ctx[i].sock)
                continue;
            const int fd = adhoc_socket_fd(g_ctx[i].sock, NULL);
            int dup = fd < 0;
            for (int k = 0; k < nfd && !dup; k++)
                dup = pf[k].fd == fd;
            if (!dup) {
                pf[nfd].fd = fd;
                pf[nfd].events = POLLIN;
                pf[nfd++].revents = 0;
            }
        }
        pthread_mutex_unlock(&g_lock);
        if (!nfd) {
            usleep(10000);
        } else if (poll(pf, (nfds_t)nfd, 10) > 0) {
            for (int k = 0; k < nfd; k++) {
                if (!(pf[k].revents & POLLIN))
                    continue;
                for (;;) {
                    struct sockaddr_in from;
                    socklen_t fl = sizeof(from);
                    const ssize_t n = recvfrom(pf[k].fd, buf, sizeof(RHeader) + MAX_MSG + 16,
                                               MSG_DONTWAIT, (struct sockaddr *)&from, &fl);
                    if (n < 0)
                        break;
                    pthread_mutex_lock(&g_lock);
                    on_packet(&from, buf, (size_t)n);
                    pthread_mutex_unlock(&g_lock);
                }
            }
        }
        pthread_mutex_lock(&g_lock);
        tick();
        pthread_mutex_unlock(&g_lock);
    }
    free(buf);
    return NULL;
}

static uint16_t ctx_events(RCtx *c)
{
    uint16_t ev = 0;
    if (c->rx_head)
        ev |= EV_READ;
    if (c->closed) {
        if (!c->rx_head)
            ev |= EV_ERROR;
        return ev;
    }
    if (c->connected) {
        if (c->tx_count < WINDOW)
            ev |= EV_WRITE;
        if (!c->tx_head)
            ev |= EV_FLUSH;
    }
    return ev;
}

/* ---- the library ---------------------------------------------------------- */

static int hle_sceRudpInit(void *pool, int size)
{
    TRACE("Init pool %p size %d\n", pool, size);
    pthread_mutex_lock(&g_lock);
    g_inited = 1;
    if (!g_io_run) {
        g_io_run = 1;
        if (pthread_create(&g_io, NULL, io_thread, NULL))
            g_io_run = 0;
    }
    pthread_mutex_unlock(&g_lock);
    return 0;
}

static int hle_sceRudpEnd(void)
{
    TRACE("End\n");
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_CTX; i++)
        if (g_ctx[i].used) {
            if (g_ctx[i].connected && !g_ctx[i].closed)
                send_pk(&g_ctx[i], PK_FIN, 0, NULL, 0);
            ctx_clear(&g_ctx[i]);
        }
    memset(g_poll, 0, sizeof(g_poll));
    g_inited = 0;
    pthread_mutex_unlock(&g_lock);
    return 0;
}

static int hle_sceRudpEnableInternalIOThread(unsigned stack, unsigned prio)
{
    TRACE("EnableInternalIOThread %u %u\n", stack, prio);
    return 0;
}

static int hle_sceRudpSetEventHandler(void *handler, void *arg)
{
    TRACE("SetEventHandler %p %p\n", handler, arg);
    return 0;
}

static int hle_sceRudpCreateContext(void *handler, void *arg, int *id)
{
    if (!id)
        return (int)R_ERR_INVALID_ARGUMENT;
    pthread_mutex_lock(&g_lock);
    if (!g_inited) {
        pthread_mutex_unlock(&g_lock);
        return (int)R_ERR_NOT_INITIALIZED;
    }
    int i = 0;
    while (i < MAX_CTX && g_ctx[i].used)
        i++;
    if (i == MAX_CTX) {
        pthread_mutex_unlock(&g_lock);
        return (int)R_ERR_TOO_MANY_CONTEXTS;
    }
    memset(&g_ctx[i], 0, sizeof(g_ctx[i]));
    g_ctx[i].used = 1;
    g_ctx[i].next_seq = 1;
    *id = CTX_BASE + i;
    pthread_mutex_unlock(&g_lock);
    TRACE("CreateContext handler %p arg %p -> %d\n", handler, arg, CTX_BASE + i);
    return 0;
}

static int hle_sceRudpBind(int id, int sock, unsigned vport, unsigned mux)
{
    pthread_mutex_lock(&g_lock);
    RCtx *c = ctx_get(id);
    int r = 0;
    if (!c || adhoc_socket_fd(sock, NULL) < 0) {
        r = (int)R_ERR_INVALID_ARGUMENT;
    } else {
        c->sock = sock;
        c->vport = (uint16_t)vport;
    }
    pthread_mutex_unlock(&g_lock);
    TRACE("Bind ctx %d sock %#x vport %u mux %u -> %#x\n", id, sock, vport & 0xffff, mux & 0xff, r);
    return r;
}

static int hle_sceRudpSetOption(int id, int option, const void *val, unsigned len)
{
    TRACE("SetOption ctx %d opt %d val %d len %u\n", id, option,
          val && len >= 4 ? *(const int *)val : -1, len);
    pthread_mutex_lock(&g_lock);
    const int ok = ctx_get(id) != NULL;
    pthread_mutex_unlock(&g_lock);
    return ok ? 0 : (int)R_ERR_INVALID_CONTEXT_ID;
}

/* The PS4 build reads option 14 (last error) once writable and drops the
 * player unless the call works; zero is "no error". */
static int hle_sceRudpGetOption(int id, int option, void *val, unsigned len)
{
    TRACE("GetOption ctx %d opt %d len %u\n", id, option, len);
    pthread_mutex_lock(&g_lock);
    const int ok = ctx_get(id) != NULL;
    pthread_mutex_unlock(&g_lock);
    if (!ok)
        return (int)R_ERR_INVALID_CONTEXT_ID;
    if (val && len)
        memset(val, 0, len);
    return 0;
}

/* SceNetSockaddrIn: len, family, port (net order) @2, addr @4, vport (net order) @8. */
static int hle_sceRudpInitiate(int id, const uint8_t *sa, unsigned len, int flags)
{
    if (!sa || len < 10)
        return (int)R_ERR_INVALID_ARGUMENT;
    uint16_t port, vport;
    uint32_t addr;
    memcpy(&port, sa + 2, 2);
    memcpy(&addr, sa + 4, 4);
    memcpy(&vport, sa + 8, 2);
    pthread_mutex_lock(&g_lock);
    RCtx *c = ctx_get(id);
    if (!c || !c->sock) {
        pthread_mutex_unlock(&g_lock);
        return (int)R_ERR_INVALID_ARGUMENT;
    }
    c->peer.sin_family = AF_INET;
    c->peer.sin_addr.s_addr = addr;
    c->peer.sin_port = htons(adhoc_real_port(ntohs(port)));
    c->peer_vport = ntohs(vport);
    c->initiated = 1;
    c->last_rx = now_ms();
    c->last_syn = 0;
    pthread_mutex_unlock(&g_lock);
    struct in_addr a = {addr};
    NOTE("context %d initiate to %s:%u vport %u (flags %#x)\n", id, inet_ntoa(a), ntohs(port),
         ntohs(vport), flags);
    return 0;
}

static int hle_sceRudpRead(int id, void *buf, unsigned len, unsigned flags, void *info)
{
    (void)flags;
    pthread_mutex_lock(&g_lock);
    RCtx *c = ctx_get(id);
    if (!c) {
        pthread_mutex_unlock(&g_lock);
        return (int)R_ERR_INVALID_CONTEXT_ID;
    }
    Msg *m = c->rx_head;
    if (!m) {
        const int closed = c->closed;
        pthread_mutex_unlock(&g_lock);
        return closed ? (int)R_ERR_END_OF_DATA : (int)R_ERR_WOULDBLOCK;
    }
    c->rx_head = m->next;
    if (!c->rx_head)
        c->rx_tail = NULL;
    pthread_mutex_unlock(&g_lock);
    uint32_t n = m->len < len ? m->len : len;
    if (m->len > len)
        NOTE("context %d: a %u-byte message was cut to %u bytes\n", id, m->len, len);
    if (n && buf)
        memcpy(buf, m->data, n);
    (void)info;
    free(m);
    return (int)n;
}

static int hle_sceRudpWrite(int id, const void *buf, unsigned len, unsigned flags)
{
    (void)flags;
    if (!buf && len)
        return (int)R_ERR_INVALID_ARGUMENT;
    if (len > MAX_MSG)
        return (int)R_ERR_MSG_TOO_LARGE;
    pthread_mutex_lock(&g_lock);
    RCtx *c = ctx_get(id);
    int r;
    if (!c) {
        r = (int)R_ERR_INVALID_CONTEXT_ID;
    } else if (c->closed) {
        r = (int)R_ERR_END_OF_DATA;
    } else if (!c->connected || c->tx_count >= WINDOW) {
        r = (int)R_ERR_WOULDBLOCK;
    } else {
        Msg *m = malloc(sizeof(Msg) + len);
        if (!m) {
            r = (int)R_ERR_WOULDBLOCK;
        } else {
            m->next = NULL;
            m->seq = c->next_seq++;
            m->len = len;
            m->sent = now_ms();
            memcpy(m->data, buf, len);
            if (c->tx_tail)
                c->tx_tail->next = m;
            else
                c->tx_head = m;
            c->tx_tail = m;
            c->tx_count++;
            c->bytes_out += len;
            send_pk(c, PK_DATA, m->seq, m->data, len);
            r = (int)len;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return r;
}

static int hle_sceRudpTerminate(int id)
{
    pthread_mutex_lock(&g_lock);
    RCtx *c = ctx_get(id);
    if (!c) {
        pthread_mutex_unlock(&g_lock);
        return (int)R_ERR_INVALID_CONTEXT_ID;
    }
    if (c->initiated && !c->closed)
        for (int k = 0; k < 3; k++)
            send_pk(c, PK_FIN, 0, NULL, 0);
    if (c->initiated)
        link_down(c, "terminated");
    ctx_clear(c);
    for (int p = 0; p < MAX_POLL; p++)
        g_poll[p].events[id - CTX_BASE] = 0;
    pthread_mutex_unlock(&g_lock);
    TRACE("Terminate ctx %d\n", id);
    return 0;
}

static int hle_sceRudpGetStatus(void *status, unsigned len)
{
    if (status && len)
        memset(status, 0, len);
    return 0;
}

static int hle_sceRudpPollCreate(unsigned size)
{
    pthread_mutex_lock(&g_lock);
    int i = 0;
    while (i < MAX_POLL && g_poll[i].used)
        i++;
    if (i < MAX_POLL) {
        memset(&g_poll[i], 0, sizeof(g_poll[i]));
        g_poll[i].used = 1;
    }
    pthread_mutex_unlock(&g_lock);
    TRACE("PollCreate %u -> %d\n", size, i < MAX_POLL ? i + 1 : -1);
    return i < MAX_POLL ? i + 1 : (int)R_ERR_INVALID_POLL_ID;
}

static int hle_sceRudpPollDestroy(int poll_id)
{
    pthread_mutex_lock(&g_lock);
    const int i = poll_id - 1, ok = i >= 0 && i < MAX_POLL && g_poll[i].used;
    if (ok)
        g_poll[i].used = 0;
    pthread_mutex_unlock(&g_lock);
    return ok ? 0 : (int)R_ERR_INVALID_POLL_ID;
}

/* op 1 add, 2 modify, 3 remove */
static int hle_sceRudpPollControl(int poll_id, int op, int id, unsigned events)
{
    TRACE("PollControl %d op %d ctx %d events %#x\n", poll_id, op, id, events & 0xffff);
    pthread_mutex_lock(&g_lock);
    const int i = poll_id - 1, k = id - CTX_BASE;
    int r = 0;
    if (i < 0 || i >= MAX_POLL || !g_poll[i].used)
        r = (int)R_ERR_INVALID_POLL_ID;
    else if (k < 0 || k >= MAX_CTX)
        r = (int)R_ERR_INVALID_CONTEXT_ID;
    else if (op == 3)
        g_poll[i].events[k] = 0;
    else if (op == 1 || op == 2)
        g_poll[i].events[k] = (uint16_t)events;
    else
        r = (int)R_ERR_INVALID_ARGUMENT;
    pthread_mutex_unlock(&g_lock);
    return r;
}

/* The game polls with no wait every tick. The timeout's width (32 or 64
 * bits) isn't known here, so it is not used: with nothing ready this waits
 * at most a millisecond. */
static int hle_sceRudpPollWait(int poll_id, RPollEvent *out, unsigned max)
{
    for (int pass = 0; pass < 2; pass++) {
        int n = 0;
        pthread_mutex_lock(&g_lock);
        const int i = poll_id - 1;
        if (i < 0 || i >= MAX_POLL || !g_poll[i].used) {
            pthread_mutex_unlock(&g_lock);
            return (int)R_ERR_INVALID_POLL_ID;
        }
        for (int k = 0; k < MAX_CTX && out && (unsigned)n < max; k++) {
            const uint16_t want = g_poll[i].events[k];
            if (!want)
                continue;
            const uint16_t ev = g_ctx[k].used ? ctx_events(&g_ctx[k]) : EV_ERROR;
            const uint16_t hit = ev & (want | EV_ERROR);
            if (!hit)
                continue;
            out[n].ctx = CTX_BASE + k;
            out[n].requested = want;
            out[n].returned = hit;
            n++;
        }
        pthread_mutex_unlock(&g_lock);
        if (n || pass)
            return n;
        usleep(1000);
    }
    return 0;
}

/* The game turns the other player's address into text after matching and
 * gives up on the join when this fails (returns NULL). AF_INET only. */
static const char *hle_sceNetInetNtop(int af, const void *src, char *dst, unsigned size)
{
    if (af != 2 || !src || !dst)
        return NULL;
    return inet_ntop(AF_INET, src, dst, size);
}

const HleNamed hle_rudp_table[] = {
    HLE("SceNet", sceNetInetNtop),
    HLE("SceLibRudp", sceRudpInit),
    HLE("SceLibRudp", sceRudpEnd),
    HLE("SceLibRudp", sceRudpEnableInternalIOThread),
    HLE("SceLibRudp", sceRudpSetEventHandler),
    HLE("SceLibRudp", sceRudpCreateContext),
    HLE("SceLibRudp", sceRudpBind),
    HLE("SceLibRudp", sceRudpSetOption),
    HLE("SceLibRudp", sceRudpGetOption),
    HLE("SceLibRudp", sceRudpInitiate),
    HLE("SceLibRudp", sceRudpRead),
    HLE("SceLibRudp", sceRudpWrite),
    HLE("SceLibRudp", sceRudpTerminate),
    HLE("SceLibRudp", sceRudpGetStatus),
    HLE("SceLibRudp", sceRudpPollCreate),
    HLE("SceLibRudp", sceRudpPollDestroy),
    HLE("SceLibRudp", sceRudpPollControl),
    HLE("SceLibRudp", sceRudpPollWait),
};
const unsigned hle_rudp_count = sizeof(hle_rudp_table) / sizeof(hle_rudp_table[0]);
