/* GL ES 2 side of the benchmark. Loads EGL/GLES with dlopen so one binary
 * works with libmali or Mesa. Offscreen FBO; glFinish ends each frame. */
#include "common.h"
#include <dlfcn.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>

#define EGLF(X) X(eglGetProcAddress) X(eglGetDisplay) X(eglInitialize) X(eglBindAPI) \
  X(eglChooseConfig) X(eglCreateContext) X(eglCreatePbufferSurface) X(eglMakeCurrent) \
  X(eglQueryString) X(eglGetError) X(eglTerminate)
#define GLF(X) X(glGetString) X(glGenTextures) X(glBindTexture) X(glTexImage2D) X(glTexParameteri) \
  X(glGenFramebuffers) X(glBindFramebuffer) X(glFramebufferTexture2D) X(glCheckFramebufferStatus) \
  X(glViewport) X(glClearColor) X(glClear) X(glCreateShader) X(glShaderSource) X(glCompileShader) \
  X(glGetShaderiv) X(glGetShaderInfoLog) X(glCreateProgram) X(glAttachShader) X(glBindAttribLocation) \
  X(glLinkProgram) X(glGetProgramiv) X(glUseProgram) X(glGetUniformLocation) X(glUniform1i) \
  X(glUniform4fv) X(glGenBuffers) X(glBindBuffer) X(glBufferData) X(glBufferSubData) \
  X(glVertexAttribPointer) X(glEnableVertexAttribArray) X(glDrawElements) X(glEnable) X(glDisable) \
  X(glBlendFunc) X(glFinish) X(glActiveTexture) X(glGetError)

#define DECL(n) static __typeof__(&n) p_##n;
EGLF(DECL) GLF(DECL)

static void *load(void *h, const char *n) {
    void *f = h ? dlsym(h, n) : NULL;
    if (!f && p_eglGetProcAddress) f = (void *)p_eglGetProcAddress(n);
    if (!f) { fprintf(stderr, "missing %s\n", n); exit(2); }
    return f;
}

static const char *VS =
  "attribute vec2 a_pos; attribute vec2 a_uv; attribute vec4 a_col;\n"
  "uniform vec4 u[8]; varying vec2 v_uv; varying vec4 v_col;\n"
  "void main(){ vec4 p = vec4(a_pos,0.0,1.0);\n"
  "  gl_Position = vec4(dot(u[0],p), dot(u[1],p), dot(u[2],p), dot(u[3],p)) + vec4(u[5].xy,0.0,0.0);\n"
  "  v_uv = a_uv; v_col = a_col * u[4]; }\n";
static const char *FS =
  "precision mediump float; uniform sampler2D t; varying vec2 v_uv; varying vec4 v_col;\n"
  "void main(){ gl_FragColor = texture2D(t, v_uv) * v_col; }\n";

static GLuint sh(GLenum ty, const char *src) {
    GLuint s = p_glCreateShader(ty); p_glShaderSource(s, 1, &src, NULL); p_glCompileShader(s);
    GLint ok; p_glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char l[1024]; p_glGetShaderInfoLog(s, 1024, NULL, l); fprintf(stderr, "shader: %s\n", l); exit(3); }
    return s;
}

int main(int argc, char **argv) {
    Cfg c = parse_cfg(argc, argv);
    const char *egln = getenv("BENCH_EGL") ? getenv("BENCH_EGL") : "libEGL.so.1";
    const char *glesn = getenv("BENCH_GLES") ? getenv("BENCH_GLES") : "libGLESv2.so.2";
    void *he = dlopen(egln, RTLD_NOW | RTLD_GLOBAL);
    if (!he) he = dlopen("libEGL.so", RTLD_NOW | RTLD_GLOBAL);
    if (!he) { fprintf(stderr, "no EGL: %s\n", dlerror()); return 2; }
    void *hg = dlopen(glesn, RTLD_NOW | RTLD_GLOBAL);
    if (!hg) hg = dlopen("libGLESv2.so", RTLD_NOW | RTLD_GLOBAL);
#define LE(n) p_##n = (__typeof__(p_##n))load(he, #n);
    p_eglGetProcAddress = (__typeof__(p_eglGetProcAddress))dlsym(he, "eglGetProcAddress");
    EGLF(LE)
#define LG(n) p_##n = (__typeof__(p_##n))load(hg, #n);
    GLF(LG)

    EGLDisplay dpy = EGL_NO_DISPLAY;
    const char *cext = p_eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS);
    PFNEGLGETPLATFORMDISPLAYEXTPROC gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)p_eglGetProcAddress("eglGetPlatformDisplayEXT");
    const char *how = "default";
    if (!getenv("BENCH_GBM")) { dpy = p_eglGetDisplay(EGL_DEFAULT_DISPLAY); how = "default";
        EGLint a, b; if (dpy != EGL_NO_DISPLAY && !p_eglInitialize(dpy, &a, &b)) dpy = EGL_NO_DISPLAY; }
    if (dpy == EGL_NO_DISPLAY && cext && strstr(cext, "EGL_MESA_platform_surfaceless") && gpd && !getenv("BENCH_NO_SURFACELESS")) {
        dpy = gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL); how = "surfaceless";
    }
    if (dpy == EGL_NO_DISPLAY && cext && strstr(cext, "EGL_KHR_platform_gbm") && gpd) {
        void *hgbm = dlopen("libgbm.so.1", RTLD_NOW);
        if (hgbm) {
            void *(*cdev)(int) = (void *(*)(int))dlsym(hgbm, "gbm_create_device");
            const char *nodes[] = { "/dev/dri/card0" }; /* renderD128 crashes the 4.4 Rockchip kernel (DRM_IOCTL_SET_VERSION) */
            for (int i = 0; i < 1 && dpy == EGL_NO_DISPLAY; i++) {
                FILE *f = fopen(nodes[i], "r+"); if (!f) continue;
                void *g = cdev ? cdev(fileno(f)) : NULL;
                if (g) { dpy = gpd(EGL_PLATFORM_GBM_KHR, g, NULL); how = nodes[i]; }
            }
        }
    }
    if (dpy == EGL_NO_DISPLAY) { dpy = p_eglGetDisplay(EGL_DEFAULT_DISPLAY); how = "default"; }
    EGLint maj, min;
    if (!p_eglInitialize(dpy, &maj, &min)) { fprintf(stderr, "eglInitialize failed 0x%x (%s)\n", p_eglGetError(), how); return 2; }
    p_eglBindAPI(EGL_OPENGL_ES_API);
    const char *dext = p_eglQueryString(dpy, EGL_EXTENSIONS);
    int surfless = dext && strstr(dext, "EGL_KHR_surfaceless_context");
    EGLint ca[] = { EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, surfless ? 0 : EGL_PBUFFER_BIT,
                    EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE };
    EGLConfig cfg; EGLint n = 0;
    if (!p_eglChooseConfig(dpy, ca, &cfg, 1, &n) || n < 1) {
        ca[3] = EGL_PBUFFER_BIT; surfless = 0;
        if (!p_eglChooseConfig(dpy, ca, &cfg, 1, &n) || n < 1) { fprintf(stderr, "no EGL config\n"); return 2; }
    }
    EGLint ctxa[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    EGLContext ctx = p_eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctxa);
    EGLSurface surf = EGL_NO_SURFACE;
    if (!surfless) { EGLint pa[] = { EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE }; surf = p_eglCreatePbufferSurface(dpy, cfg, pa); }
    if (!p_eglMakeCurrent(dpy, surf, surf, ctx)) { fprintf(stderr, "eglMakeCurrent failed 0x%x\n", p_eglGetError()); return 2; }
    printf("GL display=%s surfaceless=%d vendor=%s renderer=%s version=%s\n", how, surfless,
           p_glGetString(GL_VENDOR), p_glGetString(GL_RENDERER), p_glGetString(GL_VERSION));

    /* target */
    GLuint rt, fbo; p_glGenTextures(1, &rt); p_glBindTexture(GL_TEXTURE_2D, rt);
    p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    p_glGenFramebuffers(1, &fbo); p_glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, rt, 0);
    if (p_glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { fprintf(stderr, "fbo incomplete\n"); return 2; }
    p_glViewport(0, 0, W, H);

    GLuint tex[NTEX]; uint32_t *px = malloc(TEXSZ * TEXSZ * 4);
    p_glGenTextures(NTEX, tex);
    for (int t = 0; t < NTEX; t++) {
        make_tex(t, px); p_glBindTexture(GL_TEXTURE_2D, tex[t]);
        p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, TEXSZ, TEXSZ, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
        p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    }

    GLuint prog = p_glCreateProgram();
    p_glAttachShader(prog, sh(GL_VERTEX_SHADER, VS)); p_glAttachShader(prog, sh(GL_FRAGMENT_SHADER, FS));
    p_glBindAttribLocation(prog, 0, "a_pos"); p_glBindAttribLocation(prog, 1, "a_uv"); p_glBindAttribLocation(prog, 2, "a_col");
    p_glLinkProgram(prog); p_glUseProgram(prog);
    GLint lu = p_glGetUniformLocation(prog, "u"); p_glUniform1i(p_glGetUniformLocation(prog, "t"), 0);

    int qpd = (QUADS_PER_FRAME + c.draws - 1) / c.draws;
    int maxq = qpd * c.draws;
    uint16_t *idx = malloc(qpd * 6 * 2);
    for (int q = 0; q < qpd; q++) { uint16_t b = q * 4; uint16_t *o = idx + q * 6;
        o[0] = b; o[1] = b + 1; o[2] = b + 2; o[3] = b; o[4] = b + 2; o[5] = b + 3; }
    GLuint ib, vb; p_glGenBuffers(1, &ib); p_glGenBuffers(1, &vb);
    p_glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ib); p_glBufferData(GL_ELEMENT_ARRAY_BUFFER, qpd * 12, idx, GL_STATIC_DRAW);
    p_glBindBuffer(GL_ARRAY_BUFFER, vb);
    size_t vbsize = (size_t)maxq * 4 * sizeof(Vtx);
    Vtx *verts = malloc(qpd * 4 * sizeof(Vtx));
    for (int a = 0; a < 3; a++) p_glEnableVertexAttribArray(a);
    float uni[NUNI * 4];
    /* Default: like dcrt, every draw gets its own buffer object from a pool
     * (reused after 4 frames), filled with one glBufferData. BENCH_ORPHAN=1:
     * one shared buffer updated with glBufferSubData per draw (slow on Mali). */
    int orphan = getenv("BENCH_ORPHAN") != NULL;
    GLuint *pool = malloc(sizeof(GLuint) * 4 * c.draws);
    p_glGenBuffers(4 * c.draws, pool);

    int total = c.warmup + c.frames;
    double *cpu = malloc(sizeof(double) * total), *tot = malloc(sizeof(double) * total);
    for (int f = 0; f < total; f++) {
        double t0 = now_ms();
        p_glClearColor(0.1f, 0.1f, 0.2f, 1.f); p_glClear(GL_COLOR_BUFFER_BIT);
        if (orphan) { p_glBindBuffer(GL_ARRAY_BUFFER, vb); p_glBufferData(GL_ARRAY_BUFFER, vbsize, NULL, GL_STREAM_DRAW); }
        int qleft = QUADS_PER_FRAME;
        for (int d = 0; d < c.draws && qleft > 0; d++) {
            int nq = qleft < qpd ? qleft : qpd; qleft -= nq;
            fill_quads(verts, nq, d, f);
            size_t off = 0;
            if (orphan) {
                off = (size_t)d * qpd * 4 * sizeof(Vtx);
                p_glBufferSubData(GL_ARRAY_BUFFER, off, nq * 4 * sizeof(Vtx), verts);
            } else {
                p_glBindBuffer(GL_ARRAY_BUFFER, pool[(f % 4) * c.draws + d]);
                p_glBufferData(GL_ARRAY_BUFFER, nq * 4 * sizeof(Vtx), verts, GL_STREAM_DRAW);
            }
            p_glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void *)(off));
            p_glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void *)(off + 8));
            p_glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Vtx), (void *)(off + 16));
            if (d % c.blend_every == 0) {
                if ((d / c.blend_every) & 1) { p_glEnable(GL_BLEND); p_glBlendFunc(GL_SRC_ALPHA, GL_ONE); }
                else { p_glEnable(GL_BLEND); p_glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); }
            }
            p_glBindTexture(GL_TEXTURE_2D, tex[(d * 7 + f) % NTEX]);
            fill_uniforms(uni, d, f); p_glUniform4fv(lu, NUNI, uni);
            p_glDrawElements(GL_TRIANGLES, nq * 6, GL_UNSIGNED_SHORT, 0);
        }
        double t1 = now_ms();
        p_glFinish();
        double t2 = now_ms();
        if (f >= c.warmup) { cpu[f - c.warmup] = t1 - t0; tot[f - c.warmup] = t2 - t0; }
    }
    GLenum e = p_glGetError(); if (e) fprintf(stderr, "GL error 0x%x\n", e);
    report(orphan ? "gles2-orphan" : "gles2", &c, cpu, tot, c.frames);
    return 0;
}
