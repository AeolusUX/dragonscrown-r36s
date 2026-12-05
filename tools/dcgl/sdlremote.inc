/* SPDX-License-Identifier: GPL-3.0-or-later
 * dcgl client, included by client.c: the SDL calls dcrt makes besides window
 * and GL ones. They go to the firmware's 32-bit SDL when there is one (muOS),
 * or over a second socket to dcgl-server's 64-bit SDL when there is none
 * (Knulli on PowerVR devices). DCGL_REMOTE_SDL=1 or 0 forces either. */

static int start_server(void);
static int g_sfd = -1;
static pthread_mutex_t g_smu = PTHREAD_MUTEX_INITIALIZER;

static int sdl_remote(void)
{
    static int v = -1;
    if (v < 0) {
        const char *e = getenv("DCGL_REMOTE_SDL");
        if (e && *e) {
            v = *e == '1';
        } else {
            const char *p = getenv("DCGL_REAL_SDL");
            v = access(p && *p ? p : "/usr/lib32/libSDL2-2.0.so.0", F_OK) != 0;
        }
        if (v)
            fprintf(stderr, "[dcgl] client: no 32-bit SDL, input and sound go through the server too\n");
    }
    return v;
}

static int s_io(int out, void *p, size_t n)
{
    uint8_t *b = p;
    while (n) {
        ssize_t r = out ? send(g_sfd, b, n, MSG_NOSIGNAL) : recv(g_sfd, b, n, 0);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return -1;
        b += r;
        n -= (size_t)r;
    }
    return 0;
}

/* Send op with `an` bytes of arguments and `dn` bytes of data. With `out`,
 * wait for the reply and copy at most `max` bytes of it; returns its size,
 * or -1 when the server is gone. Must hold g_smu. */
static int s_call_locked(uint32_t op, const void *a, uint32_t an, const void *data, uint32_t dn, void *out,
                         uint32_t max)
{
    if (g_sfd < 0) {
        LOCK();
        int bad = start_server();
        UNLOCK();
        if (bad || g_sfd < 0)
            return -1;
    }
    uint32_t h[2] = {op, an + dn};
    if (s_io(1, h, 8) || (an && s_io(1, (void *)a, an)) || (dn && s_io(1, (void *)data, dn)))
        return -1;
    if (!out)
        return 0;
    uint32_t n = 0;
    if (s_io(0, &n, 4))
        return -1;
    uint32_t keep = n < max ? n : max;
    if (keep && s_io(0, out, keep))
        return -1;
    uint8_t sink[256];
    for (uint32_t left = n - keep; left;) {
        uint32_t k = left < sizeof(sink) ? left : (uint32_t)sizeof(sink);
        if (s_io(0, sink, k))
            return -1;
        left -= k;
    }
    return (int)keep;
}

static int s_call(uint32_t op, const void *a, uint32_t an, const void *data, uint32_t dn, void *out, uint32_t max)
{
    pthread_mutex_lock(&g_smu);
    int r = s_call_locked(op, a, an, data, dn, out, max);
    pthread_mutex_unlock(&g_smu);
    return r;
}

static int32_t s_i32(uint32_t op, int32_t arg, int has_arg)
{
    int32_t r = -1;
    if (s_call(op, &arg, has_arg ? 4 : 0, NULL, 0, &r, 4) < 4)
        return -1;
    return r;
}

static const char *s_text(uint32_t op, int32_t arg, int has_arg, char *buf, uint32_t cap)
{
    int n = s_call(op, &arg, has_arg ? 4 : 0, NULL, 0, buf, cap - 1);
    if (n <= 0)
        return NULL;
    buf[n] = 0;
    return buf;
}

/* ---- init --------------------------------------------------------------- */

static int remote_init(uint32_t flags)
{
    LOCK();
    int bad = start_server();
    UNLOCK();
    if (bad)
        return -1;
    flags &= ~0x20u; /* SDL_INIT_VIDEO: the server starts it with the window */
    if (!flags)
        return 0;
    struct { int32_t r; char err[200]; } rep;
    memset(&rep, 0, sizeof(rep));
    if (s_call(SOP_INIT, &flags, 4, NULL, 0, &rep, sizeof(rep) - 1) < 4)
        return -1;
    if (rep.r)
        snprintf(g_err, sizeof(g_err), "dcgl server: %s", rep.err);
    return rep.r;
}

#define REAL(ret, name, params) \
    static ret(*fn) params;     \
    if (!fn)                    \
        fn = (ret(*) params)real(#name);

EXPORT int SDL_Init(uint32_t f)
{
    if (sdl_remote())
        return remote_init(f);
    REAL(int, SDL_Init, (uint32_t))
    return fn(f);
}

EXPORT int SDL_InitSubSystem(uint32_t f)
{
    if (sdl_remote())
        return remote_init(f);
    REAL(int, SDL_InitSubSystem, (uint32_t))
    return fn(f);
}

EXPORT void SDL_QuitSubSystem(uint32_t f)
{
    if (sdl_remote()) {
        f &= ~0x20u;
        if (f)
            s_call(SOP_QUIT_SUB, &f, 4, NULL, 0, NULL, 0);
        return;
    }
    REAL(void, SDL_QuitSubSystem, (uint32_t))
    fn(f);
}

EXPORT const char *SDL_GetCurrentVideoDriver(void)
{
    if (sdl_remote()) {
        static char buf[64];
        return s_text(SOP_VIDEO_DRIVER, 0, 0, buf, sizeof(buf));
    }
    REAL(const char *, SDL_GetCurrentVideoDriver, (void))
    return fn();
}

EXPORT const char *SDL_GetCurrentAudioDriver(void)
{
    if (sdl_remote()) {
        static char buf[64];
        return s_text(SOP_AUDIO_DRIVER, 0, 0, buf, sizeof(buf));
    }
    REAL(const char *, SDL_GetCurrentAudioDriver, (void))
    return fn();
}

EXPORT int SDL_ShowCursor(int t)
{
    if (sdl_remote())
        return 0; /* the server hides it with the window */
    REAL(int, SDL_ShowCursor, (int))
    return fn(t);
}

/* ---- events, keyboard and controllers ---------------------------------- */

static uint8_t g_evq[DCGL_POLL_EVENTS][DCGL_EVENT_BYTES];
static int g_evn, g_evi, g_ev_fetched;
static uint8_t g_keys[512];
static DcglPad g_pads[DCGL_MAX_PADS];
static pthread_mutex_t g_evmu = PTHREAD_MUTEX_INITIALIZER;

static void remote_fetch(void)
{
    static uint8_t buf[4 + DCGL_POLL_EVENTS * DCGL_EVENT_BYTES + 512 + 4 + DCGL_MAX_PADS * sizeof(DcglPad)];
    int n = s_call(SOP_POLL, NULL, 0, NULL, 0, buf, sizeof(buf));
    g_evn = g_evi = 0;
    if (n < 4)
        return;
    uint32_t nev;
    memcpy(&nev, buf, 4);
    if (nev > DCGL_POLL_EVENTS)
        nev = DCGL_POLL_EVENTS;
    size_t off = 4;
    if ((size_t)n < off + nev * DCGL_EVENT_BYTES + 512 + 4)
        return;
    memcpy(g_evq, buf + off, nev * DCGL_EVENT_BYTES);
    off += nev * DCGL_EVENT_BYTES;
    g_evn = (int)nev;
    memcpy(g_keys, buf + off, 512);
    off += 512;
    uint32_t np;
    memcpy(&np, buf + off, 4);
    off += 4;
    for (uint32_t i = 0; i < np && off + sizeof(DcglPad) <= (size_t)n; i++, off += sizeof(DcglPad)) {
        DcglPad p;
        memcpy(&p, buf + off, sizeof(p));
        if (p.id < DCGL_MAX_PADS)
            g_pads[p.id] = p;
    }
}

EXPORT int SDL_PollEvent(void *e)
{
    if (!sdl_remote()) {
        REAL(int, SDL_PollEvent, (void *))
        return fn(e);
    }
    /* One round trip per "while (SDL_PollEvent(&e))" loop: fetch when the
     * queue is empty, and report the end of the queue before fetching again. */
    pthread_mutex_lock(&g_evmu);
    if (g_evi == g_evn && !g_ev_fetched) {
        remote_fetch();
        g_ev_fetched = 1;
    }
    int got = 0;
    if (g_evi < g_evn) {
        if (e)
            memcpy(e, g_evq[g_evi], DCGL_EVENT_BYTES);
        g_evi++;
        got = 1;
    } else {
        g_ev_fetched = 0;
    }
    pthread_mutex_unlock(&g_evmu);
    return got;
}

EXPORT const uint8_t *SDL_GetKeyboardState(int *n)
{
    if (sdl_remote()) {
        if (n)
            *n = 512;
        return g_keys;
    }
    REAL(const uint8_t *, SDL_GetKeyboardState, (int *))
    return fn(n);
}

#define PAD_BASE 0x1000u
#define JOY_BASE 0x2000u
static int pad_id(void *c, uintptr_t base)
{
    uintptr_t v = (uintptr_t)c;
    return v >= base && v < base + DCGL_MAX_PADS ? (int)(v - base) : -1;
}

EXPORT int SDL_NumJoysticks(void)
{
    if (sdl_remote())
        return s_i32(SOP_NUM_JOYSTICKS, 0, 0);
    REAL(int, SDL_NumJoysticks, (void))
    return fn();
}

EXPORT int SDL_IsGameController(int i)
{
    if (sdl_remote())
        return s_i32(SOP_IS_GC, i, 1) > 0;
    REAL(int, SDL_IsGameController, (int))
    return fn(i);
}

EXPORT void *SDL_GameControllerOpen(int i)
{
    if (sdl_remote()) {
        int id = s_i32(SOP_GC_OPEN, i, 1);
        return id >= 0 && id < DCGL_MAX_PADS ? (void *)(uintptr_t)(PAD_BASE + (uint32_t)id) : NULL;
    }
    REAL(void *, SDL_GameControllerOpen, (int))
    return fn(i);
}

EXPORT uint8_t SDL_GameControllerGetButton(void *c, int b)
{
    if (sdl_remote()) {
        int id = pad_id(c, PAD_BASE);
        return id >= 0 && b >= 0 && b < 32 ? (g_pads[id].buttons >> b) & 1 : 0;
    }
    REAL(uint8_t, SDL_GameControllerGetButton, (void *, int))
    return fn(c, b);
}

EXPORT int16_t SDL_GameControllerGetAxis(void *c, int a)
{
    if (sdl_remote()) {
        int id = pad_id(c, PAD_BASE);
        return id >= 0 && a >= 0 && a < 6 ? g_pads[id].axes[a] : 0;
    }
    REAL(int16_t, SDL_GameControllerGetAxis, (void *, int))
    return fn(c, a);
}

EXPORT const char *SDL_GameControllerName(void *c)
{
    if (sdl_remote()) {
        static char names[DCGL_MAX_PADS][128];
        int id = pad_id(c, PAD_BASE);
        if (id < 0)
            return NULL;
        if (!names[id][0] && !s_text(SOP_GC_NAME, id, 1, names[id], sizeof(names[id])))
            return NULL;
        return names[id];
    }
    REAL(const char *, SDL_GameControllerName, (void *))
    return fn(c);
}

EXPORT char *SDL_GameControllerMapping(void *c)
{
    if (sdl_remote()) {
        int id = pad_id(c, PAD_BASE);
        static char buf[2048];
        return id >= 0 && s_text(SOP_GC_MAPPING, id, 1, buf, sizeof(buf)) ? strdup(buf) : NULL;
    }
    REAL(char *, SDL_GameControllerMapping, (void *))
    return fn(c);
}

EXPORT void SDL_free(void *p)
{
    if (sdl_remote()) {
        free(p); /* only SDL_GameControllerMapping's strdup and our SDL_RWFromFile */
        return;
    }
    REAL(void, SDL_free, (void *))
    fn(p);
}

EXPORT void *SDL_GameControllerGetJoystick(void *c)
{
    if (sdl_remote()) {
        int id = pad_id(c, PAD_BASE);
        return id >= 0 ? (void *)(uintptr_t)(JOY_BASE + (uint32_t)id) : NULL;
    }
    REAL(void *, SDL_GameControllerGetJoystick, (void *))
    return fn(c);
}

EXPORT int SDL_JoystickNumButtons(void *j)
{
    if (sdl_remote()) {
        int id = pad_id(j, JOY_BASE);
        return id >= 0 ? s_i32(SOP_JOY_NUM_BUTTONS, id, 1) : -1;
    }
    REAL(int, SDL_JoystickNumButtons, (void *))
    return fn(j);
}

EXPORT uint8_t SDL_JoystickGetButton(void *j, int b)
{
    if (sdl_remote()) {
        int id = pad_id(j, JOY_BASE);
        return id >= 0 && b >= 0 && b < 64 ? (g_pads[id].joy[b >> 5] >> (b & 31)) & 1 : 0;
    }
    REAL(uint8_t, SDL_JoystickGetButton, (void *, int))
    return fn(j, b);
}

/* Remote SDL_RWFromFile only remembers the path; the mapping call reads it. */
struct remote_rw { uint32_t magic; char path[]; };
#define RW_MAGIC 0x64634757u

EXPORT void *SDL_RWFromFile(const char *f, const char *m)
{
    if (sdl_remote()) {
        if (!f || access(f, R_OK))
            return NULL;
        struct remote_rw *rw = malloc(sizeof(*rw) + strlen(f) + 1);
        rw->magic = RW_MAGIC;
        strcpy(rw->path, f);
        return rw;
    }
    REAL(void *, SDL_RWFromFile, (const char *, const char *))
    return fn(f, m);
}

EXPORT int SDL_GameControllerAddMappingsFromRW(void *rwp, int freesrc)
{
    if (sdl_remote()) {
        struct remote_rw *rw = rwp;
        if (!rw || rw->magic != RW_MAGIC)
            return -1;
        int r = -1;
        FILE *fp = fopen(rw->path, "rb");
        if (fp) {
            fseek(fp, 0, SEEK_END);
            long n = ftell(fp);
            fseek(fp, 0, SEEK_SET);
            char *data = n > 0 ? malloc((size_t)n) : NULL;
            if (data && fread(data, 1, (size_t)n, fp) == (size_t)n &&
                s_call(SOP_ADD_MAPPINGS, NULL, 0, data, (uint32_t)n, &r, 4) < 4)
                r = -1;
            free(data);
            fclose(fp);
        }
        if (freesrc)
            free(rw);
        return r;
    }
    REAL(int, SDL_GameControllerAddMappingsFromRW, (void *, int))
    return fn(rwp, freesrc);
}

/* ---- sound -------------------------------------------------------------- */

typedef struct {
    int freq;
    uint16_t format;
    uint8_t channels, silence;
    uint16_t samples, padding;
    uint32_t size;
    void *callback, *userdata;
} AudioSpec;

EXPORT uint32_t SDL_OpenAudioDevice(const char *d, int c, const void *wantp, void *havep, int ch)
{
    if (!sdl_remote()) {
        REAL(uint32_t, SDL_OpenAudioDevice, (const char *, int, const void *, void *, int))
        return fn(d, c, wantp, havep, ch);
    }
    const AudioSpec *want = wantp;
    if (c || !want || want->callback) {
        snprintf(g_err, sizeof(g_err), "dcgl: only queued playback is bridged");
        return 0;
    }
    int32_t a[5] = {want->freq, want->format, want->channels, want->samples, ch};
    uint32_t r[7] = {0};
    if (s_call(SOP_AUDIO_OPEN, a, sizeof(a), NULL, 0, r, sizeof(r)) < (int)sizeof(r) || !r[0]) {
        snprintf(g_err, sizeof(g_err), "dcgl: no sound device on the server");
        return 0;
    }
    AudioSpec *have = havep;
    if (have) {
        memset(have, 0, sizeof(*have));
        have->freq = (int)r[1];
        have->format = (uint16_t)r[2];
        have->channels = (uint8_t)r[3];
        have->silence = (uint8_t)r[4];
        have->samples = (uint16_t)r[5];
        have->size = r[6];
    }
    return r[0];
}

EXPORT void SDL_PauseAudioDevice(uint32_t d, int p)
{
    if (sdl_remote()) {
        int32_t a[2] = {(int32_t)d, p};
        s_call(SOP_AUDIO_PAUSE, a, sizeof(a), NULL, 0, NULL, 0);
        return;
    }
    REAL(void, SDL_PauseAudioDevice, (uint32_t, int))
    fn(d, p);
}

EXPORT int SDL_QueueAudio(uint32_t d, const void *b, uint32_t n)
{
    if (sdl_remote())
        return s_call(SOP_AUDIO_QUEUE, &d, 4, b, n, NULL, 0);
    REAL(int, SDL_QueueAudio, (uint32_t, const void *, uint32_t))
    return fn(d, b, n);
}

EXPORT uint32_t SDL_GetQueuedAudioSize(uint32_t d)
{
    if (sdl_remote()) {
        uint32_t r = 0;
        s_call(SOP_AUDIO_QUEUED, &d, 4, NULL, 0, &r, 4);
        return r;
    }
    REAL(uint32_t, SDL_GetQueuedAudioSize, (uint32_t))
    return fn(d);
}

EXPORT void SDL_CloseAudioDevice(uint32_t d)
{
    if (sdl_remote()) {
        s_call(SOP_AUDIO_CLOSE, &d, 4, NULL, 0, NULL, 0);
        return;
    }
    REAL(void, SDL_CloseAudioDevice, (uint32_t))
    fn(d);
}
#undef REAL
