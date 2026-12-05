/* SPDX-License-Identifier: GPL-3.0-or-later
 * dcgl server, included by server.c: input and sound for a client with no
 * 32-bit SDL of its own (see sdlremote.inc). Runs on its own thread with its
 * own socket. Events are pumped by the main thread at each swap. */
#include <pthread.h>

static pthread_mutex_t g_sdl_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_sfd = -1;

static int (*sdl_InitSubSystem)(uint32_t);
static void (*sdl_QuitSubSystem)(uint32_t);
static int (*sdl_PeepEvents)(void *, int, int, uint32_t, uint32_t);
static const uint8_t *(*sdl_GetKeyboardState)(int *);
static int (*sdl_NumJoysticks)(void);
static int (*sdl_IsGameController)(int);
static void *(*sdl_GameControllerOpen)(int);
static uint8_t (*sdl_GameControllerGetButton)(void *, int);
static int16_t (*sdl_GameControllerGetAxis)(void *, int);
static const char *(*sdl_GameControllerName)(void *);
static char *(*sdl_GameControllerMapping)(void *);
static void *(*sdl_GameControllerGetJoystick)(void *);
static int (*sdl_JoystickNumButtons)(void *);
static uint8_t (*sdl_JoystickGetButton)(void *, int);
static int (*sdl_GameControllerAddMappingsFromRW)(void *, int);
static void *(*sdl_RWFromConstMem)(const void *, int);
static void (*sdl_free)(void *);
static uint32_t (*sdl_OpenAudioDevice)(const char *, int, const void *, void *, int);
static void (*sdl_PauseAudioDevice)(uint32_t, int);
static int (*sdl_QueueAudio)(uint32_t, const void *, uint32_t);
static uint32_t (*sdl_GetQueuedAudioSize)(uint32_t);
static void (*sdl_CloseAudioDevice)(uint32_t);
static const char *(*sdl_GetCurrentAudioDriver)(void);

static int load_sdl_input(void)
{
#define L(var, name)                                                   \
    if (!(*(void **)&var = dlsym(g_sdl, name))) {                      \
        fprintf(stderr, "[dcgl] server: SDL lacks %s\n", name);        \
        return -1;                                                     \
    }
    L(sdl_InitSubSystem, "SDL_InitSubSystem")
    L(sdl_QuitSubSystem, "SDL_QuitSubSystem")
    L(sdl_PeepEvents, "SDL_PeepEvents")
    L(sdl_GetKeyboardState, "SDL_GetKeyboardState")
    L(sdl_NumJoysticks, "SDL_NumJoysticks")
    L(sdl_IsGameController, "SDL_IsGameController")
    L(sdl_GameControllerOpen, "SDL_GameControllerOpen")
    L(sdl_GameControllerGetButton, "SDL_GameControllerGetButton")
    L(sdl_GameControllerGetAxis, "SDL_GameControllerGetAxis")
    L(sdl_GameControllerName, "SDL_GameControllerName")
    L(sdl_GameControllerMapping, "SDL_GameControllerMapping")
    L(sdl_GameControllerGetJoystick, "SDL_GameControllerGetJoystick")
    L(sdl_JoystickNumButtons, "SDL_JoystickNumButtons")
    L(sdl_JoystickGetButton, "SDL_JoystickGetButton")
    L(sdl_GameControllerAddMappingsFromRW, "SDL_GameControllerAddMappingsFromRW")
    L(sdl_RWFromConstMem, "SDL_RWFromConstMem")
    L(sdl_free, "SDL_free")
    L(sdl_OpenAudioDevice, "SDL_OpenAudioDevice")
    L(sdl_PauseAudioDevice, "SDL_PauseAudioDevice")
    L(sdl_QueueAudio, "SDL_QueueAudio")
    L(sdl_GetQueuedAudioSize, "SDL_GetQueuedAudioSize")
    L(sdl_CloseAudioDevice, "SDL_CloseAudioDevice")
    L(sdl_GetCurrentAudioDriver, "SDL_GetCurrentAudioDriver")
#undef L
    return 0;
}

static int s_io(int out, void *p, size_t n)
{
    uint8_t *b = p;
    while (n) {
        ssize_t r = out ? write(g_sfd, b, n) : read(g_sfd, b, n);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return -1;
        b += r;
        n -= (size_t)r;
    }
    return 0;
}

static void s_reply(const void *p, uint32_t n)
{
    if (s_io(1, &n, 4) == 0 && n)
        s_io(1, (void *)p, n);
}
static void s_reply_i32(int32_t v) { s_reply(&v, 4); }
static void s_reply_text(const char *t) { s_reply(t ? t : "", t ? (uint32_t)strlen(t) : 0); }

static void *g_pads[DCGL_MAX_PADS];

static void poll_reply(void)
{
    static uint8_t buf[4 + DCGL_POLL_EVENTS * DCGL_EVENT_BYTES + 512 + 4 + DCGL_MAX_PADS * sizeof(DcglPad)];
    uint8_t ev[DCGL_POLL_EVENTS][DCGL_EVENT_BYTES];
    int got = sdl_PeepEvents(ev, DCGL_POLL_EVENTS, 2 /* SDL_GETEVENT */, 0, 0xFFFF);
    uint32_t n = 0;
    size_t off = 4;
    for (int i = 0; i < got; i++) {
        uint32_t type;
        memcpy(&type, ev[i], 4);
        /* Only events without pointers, which read the same on 32 bits:
         * quit, window, keyboard, joystick and controller. */
        if (type == 0x100 || type == 0x200 || type == 0x300 || type == 0x301 ||
            (type >= 0x600 && type <= 0x6FF)) {
            memcpy(buf + off, ev[i], DCGL_EVENT_BYTES);
            off += DCGL_EVENT_BYTES;
            n++;
        }
    }
    memcpy(buf, &n, 4);
    int nk = 0;
    const uint8_t *k = sdl_GetKeyboardState(&nk);
    memset(buf + off, 0, 512);
    if (k)
        memcpy(buf + off, k, (size_t)(nk < 512 ? nk : 512));
    off += 512;
    uint32_t np = 0;
    size_t np_off = off;
    off += 4;
    for (uint32_t id = 0; id < DCGL_MAX_PADS; id++) {
        if (!g_pads[id])
            continue;
        DcglPad p;
        memset(&p, 0, sizeof(p));
        p.id = id;
        for (int b = 0; b < 21; b++)
            if (sdl_GameControllerGetButton(g_pads[id], b))
                p.buttons |= 1u << b;
        for (int a = 0; a < 6; a++)
            p.axes[a] = sdl_GameControllerGetAxis(g_pads[id], a);
        void *js = sdl_GameControllerGetJoystick(g_pads[id]);
        int nb = js ? sdl_JoystickNumButtons(js) : 0;
        for (int b = 0; b < nb && b < 64; b++)
            if (sdl_JoystickGetButton(js, b))
                p.joy[b >> 5] |= 1u << (b & 31);
        memcpy(buf + off, &p, sizeof(p));
        off += sizeof(p);
        np++;
    }
    memcpy(buf + np_off, &np, 4);
    s_reply(buf, (uint32_t)off);
}

typedef struct {
    int freq;
    uint16_t format;
    uint8_t channels, silence;
    uint16_t samples, padding;
    uint32_t size;
    void *callback, *userdata;
} AudioSpec;

static void s_handle(uint32_t op, uint8_t *p, uint32_t n)
{
    int32_t *a = (int32_t *)p;
    switch (op) {
    case SOP_INIT: {
        struct { int32_t r; char err[200]; } rep;
        memset(&rep, 0, sizeof(rep));
        pthread_mutex_lock(&g_sdl_mu);
        if (!g_sdl && load_sdl()) {
            rep.r = -1;
            snprintf(rep.err, sizeof(rep.err), "64-bit SDL not found");
        } else if (load_sdl_input()) {
            rep.r = -1;
            snprintf(rep.err, sizeof(rep.err), "64-bit SDL lacks a function");
        } else {
            sdl_SetHint("SDL_NO_SIGNAL_HANDLERS", "1");
            sdl_SetHint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1");
            rep.r = sdl_InitSubSystem((uint32_t)a[0]);
            if (rep.r)
                snprintf(rep.err, sizeof(rep.err), "%s", sdl_GetError());
        }
        pthread_mutex_unlock(&g_sdl_mu);
        s_reply(&rep, sizeof(rep));
        return;
    }
    case SOP_VIDEO_DRIVER:
        s_reply_text(g_sdl && sdl_GetCurrentVideoDriver ? sdl_GetCurrentVideoDriver() : NULL);
        return;
    }
    if (!sdl_InitSubSystem) { /* nothing started yet: answer calls that wait */
        if (op == SOP_POLL) {
            uint32_t z[130] = {0};
            s_reply(z, 4 + 512 + 4);
        } else if (op == SOP_NUM_JOYSTICKS || op == SOP_IS_GC || op == SOP_JOY_NUM_BUTTONS ||
                   op == SOP_ADD_MAPPINGS || op == SOP_AUDIO_QUEUED) {
            s_reply_i32(op == SOP_GC_OPEN ? -1 : 0);
        } else if (op == SOP_GC_OPEN) {
            s_reply_i32(-1);
        } else if (op == SOP_AUDIO_OPEN) {
            uint32_t z[7] = {0};
            s_reply(z, sizeof(z));
        } else if (op == SOP_GC_NAME || op == SOP_GC_MAPPING || op == SOP_AUDIO_DRIVER) {
            s_reply_text(NULL);
        }
        return;
    }
    void *pad = (op == SOP_GC_NAME || op == SOP_GC_MAPPING || op == SOP_JOY_NUM_BUTTONS) && a[0] >= 0 &&
                        a[0] < DCGL_MAX_PADS
                    ? g_pads[a[0]]
                    : NULL;
    switch (op) {
    case SOP_QUIT_SUB:
        pthread_mutex_lock(&g_sdl_mu);
        sdl_QuitSubSystem((uint32_t)a[0]);
        pthread_mutex_unlock(&g_sdl_mu);
        break;
    case SOP_POLL:
        poll_reply();
        break;
    case SOP_NUM_JOYSTICKS:
        s_reply_i32(sdl_NumJoysticks());
        break;
    case SOP_IS_GC:
        s_reply_i32(sdl_IsGameController(a[0]));
        break;
    case SOP_GC_OPEN: {
        int id = -1;
        for (int i = 0; i < DCGL_MAX_PADS && id < 0; i++)
            if (!g_pads[i])
                id = i;
        void *c = id >= 0 ? sdl_GameControllerOpen(a[0]) : NULL;
        if (c)
            g_pads[id] = c;
        s_reply_i32(c ? id : -1);
        break;
    }
    case SOP_GC_NAME:
        s_reply_text(pad ? sdl_GameControllerName(pad) : NULL);
        break;
    case SOP_GC_MAPPING: {
        char *m = pad ? sdl_GameControllerMapping(pad) : NULL;
        s_reply_text(m);
        if (m)
            sdl_free(m);
        break;
    }
    case SOP_JOY_NUM_BUTTONS: {
        void *js = pad ? sdl_GameControllerGetJoystick(pad) : NULL;
        s_reply_i32(js ? sdl_JoystickNumButtons(js) : -1);
        break;
    }
    case SOP_ADD_MAPPINGS: {
        void *rw = sdl_RWFromConstMem(p, (int)n);
        s_reply_i32(rw ? sdl_GameControllerAddMappingsFromRW(rw, 1) : -1);
        break;
    }
    case SOP_AUDIO_OPEN: {
        AudioSpec want, have;
        memset(&want, 0, sizeof(want));
        memset(&have, 0, sizeof(have));
        want.freq = a[0];
        want.format = (uint16_t)a[1];
        want.channels = (uint8_t)a[2];
        want.samples = (uint16_t)a[3];
        uint32_t r[7] = {0};
        r[0] = sdl_OpenAudioDevice(NULL, 0, &want, &have, a[4]);
        if (!r[0])
            fprintf(stderr, "[dcgl] server: no sound device: %s\n", sdl_GetError());
        r[1] = (uint32_t)have.freq;
        r[2] = have.format;
        r[3] = have.channels;
        r[4] = have.silence;
        r[5] = have.samples;
        r[6] = have.size;
        s_reply(r, sizeof(r));
        break;
    }
    case SOP_AUDIO_PAUSE:
        sdl_PauseAudioDevice((uint32_t)a[0], a[1]);
        break;
    case SOP_AUDIO_QUEUE:
        if (n >= 4)
            sdl_QueueAudio((uint32_t)a[0], p + 4, n - 4);
        break;
    case SOP_AUDIO_QUEUED:
        s_reply_i32((int32_t)sdl_GetQueuedAudioSize((uint32_t)a[0]));
        break;
    case SOP_AUDIO_CLOSE:
        sdl_CloseAudioDevice((uint32_t)a[0]);
        break;
    case SOP_AUDIO_DRIVER:
        s_reply_text(sdl_GetCurrentAudioDriver());
        break;
    default:
        fprintf(stderr, "[dcgl] server: unknown SDL op %u\n", op);
        exit(5);
    }
}

static void *sdl_thread(void *arg)
{
    (void)arg;
    uint8_t *msg = NULL;
    size_t cap = 0;
    for (;;) {
        uint32_t h[2];
        if (s_io(0, h, 8))
            return NULL; /* dcrt went away; the GL socket ends the process */
        if (h[1] + 4 > cap) {
            cap = (size_t)h[1] * 2 + 64;
            msg = realloc(msg, cap);
        }
        memset(msg, 0, 32);
        if (h[1] && s_io(0, msg, h[1]))
            return NULL;
        s_handle(h[0], msg, h[1]);
    }
}

static void sdl_thread_start(int fd)
{
    g_sfd = fd;
    pthread_t t;
    if (pthread_create(&t, NULL, sdl_thread, NULL)) {
        fprintf(stderr, "[dcgl] server: no SDL thread: %s\n", strerror(errno));
        exit(6);
    }
    pthread_detach(t);
}
