// SPDX-License-Identifier: GPL-2.0-or-later
// Desktop check of the GXM renderer: draws with the vita2d shaders (MIT,
// tests/data/vita2d) through the same entry points the game calls, reads
// the pixels back and checks them. Runs on x86-64 Linux with a software
// OpenGL ES 3.1 (Mesa llvmpipe, e.g. under xvfb-run). Guest memory comes
// from the low 4 GB, as GXM structures hold 32-bit addresses.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <sys/mman.h>

#include <gxm/types.h>

extern "C" {
#include "gxm/gxm.h"
#include "hle.h"
#include "video.h"
}

static void *guest_alloc(size_t size) {
    void *p = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    if (p == MAP_FAILED) {
        std::perror("mmap");
        std::exit(2);
    }
    return p;
}

static void (*fn(const char *name))(void) {
    for (unsigned i = 0; i < hle_gxm_count; i++)
        if (!std::strcmp(hle_gxm_table[i].name, name))
            return hle_gxm_table[i].fn;
    std::fprintf(stderr, "missing %s\n", name);
    std::exit(2);
}

#define CALL(name, sig, ...) reinterpret_cast<sig>(fn(name))(__VA_ARGS__)

static const SceGxmProgram *load_gxp(const std::string &dir, const char *name) {
    std::ifstream f(dir + "/" + name, std::ios::binary);
    std::vector<char> data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (data.empty()) {
        std::fprintf(stderr, "cannot read %s\n", name);
        std::exit(2);
    }
    void *p = guest_alloc(data.size());
    std::memcpy(p, data.data(), data.size());
    return static_cast<const SceGxmProgram *>(p);
}

static const SceGxmProgramParameter *param(const SceGxmProgram *p, const char *name) {
    const uint32_t count = CALL("sceGxmProgramGetParameterCount", uint32_t(*)(const void *), p);
    for (uint32_t i = 0; i < count; i++) {
        auto *pp = CALL("sceGxmProgramGetParameter", const SceGxmProgramParameter *(*)(const void *, uint32_t), p, i);
        if (!std::strcmp(pp->name(), name))
            return pp;
    }
    std::fprintf(stderr, "no parameter %s\n", name);
    std::exit(2);
}

static int failures;

static void expect_pixel(const uint8_t *fb, int stride, int x, int y, uint32_t want, const char *what) {
    const uint8_t *p = fb + (size_t(y) * stride + x) * 4;
    const uint32_t got = p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24);
    // Allow a little rounding from half-float packing.
    bool ok = true;
    for (int c = 0; c < 4; c++) {
        const int a = (got >> (8 * c)) & 0xFF, b = (want >> (8 * c)) & 0xFF;
        if (std::abs(a - b) > 2)
            ok = false;
    }
    std::printf("%s %s at (%d,%d): got %08x want %08x\n", ok ? "ok  " : "FAIL", what, x, y, got, want);
    if (!ok)
        failures++;
}

int main(int argc, char **argv) {
    // The checks read pixels at full size: no reduced render scale.
    setenv("DCRT_PERFORMANCE", "0", 1);
    setenv("DCRT_RES_SCALE", "1", 1);
    const std::string dir = argc > 1 ? argv[1] : "tests/data/vita2d";
    const int W = 64, H = 64, STRIDE = 64;

    uint32_t init_params[5] = { 0, 2, 0, 0, 0 };
    CALL("sceGxmInitialize", int (*)(const uint32_t *), init_params);
    if (!video_gles3()) {
        std::printf("SKIP: no OpenGL ES 3.1 here\n");
        return 77;
    }

    void *ctx = nullptr;
    CALL("sceGxmCreateContext", int (*)(const void *, void **), nullptr, &ctx);
    SceGxmRenderTargetParams rtp{};
    rtp.width = W;
    rtp.height = H;
    void *rt = nullptr;
    CALL("sceGxmCreateRenderTarget", int (*)(const void *, void **), &rtp, &rt);

    auto *fb = static_cast<uint8_t *>(guest_alloc(STRIDE * H * 4));
    uint8_t color_surface[0x30], depth_surface[20];
    CALL("sceGxmColorSurfaceInit", int (*)(void *, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, void *),
        color_surface, SCE_GXM_COLOR_FORMAT_U8U8U8U8_ABGR, SCE_GXM_COLOR_SURFACE_LINEAR, 0, 0, W, H, STRIDE, fb);
    void *depth = guest_alloc(STRIDE * H * 4);
    CALL("sceGxmDepthStencilSurfaceInit", int (*)(void *, uint32_t, uint32_t, uint32_t, void *, void *), depth_surface,
        SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24, SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, STRIDE, depth, nullptr);

    // Programs.
    const SceGxmProgram *clear_v = load_gxp(dir, "clear_v.gxp"), *clear_f = load_gxp(dir, "clear_f.gxp");
    const SceGxmProgram *tex_v = load_gxp(dir, "texture_v.gxp"), *tex_f = load_gxp(dir, "texture_f.gxp");
    const SceGxmProgram *col_v = load_gxp(dir, "color_v.gxp"), *col_f = load_gxp(dir, "color_f.gxp");

    using CreateVP = int (*)(void *, const void *, const SceGxmVertexAttribute *, uint32_t, const SceGxmVertexStream *, uint32_t, void **);
    using CreateFP = int (*)(void *, const void *, uint32_t, uint32_t, const SceGxmBlendInfo *, const void *, void **);

    SceGxmVertexAttribute clear_attr{ 0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2,
        static_cast<uint16_t>(param(clear_v, "aPosition")->resource_index) };
    SceGxmVertexStream clear_stream{ 8, SCE_GXM_INDEX_SOURCE_EACH_VERTEX_16BIT };
    void *clear_vp = nullptr, *clear_fp = nullptr;
    CALL("sceGxmShaderPatcherCreateVertexProgram", CreateVP, nullptr, clear_v, &clear_attr, 1, &clear_stream, 1, &clear_vp);
    CALL("sceGxmShaderPatcherCreateFragmentProgram", CreateFP, nullptr, clear_f, 0, 0, nullptr, clear_v, &clear_fp);

    SceGxmVertexAttribute tex_attr[2] = {
        { 0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, static_cast<uint16_t>(param(tex_v, "aPosition")->resource_index) },
        { 0, 12, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, static_cast<uint16_t>(param(tex_v, "aTexcoord")->resource_index) },
    };
    SceGxmVertexStream tex_stream{ 20, SCE_GXM_INDEX_SOURCE_EACH_VERTEX_16BIT };
    void *tex_vp = nullptr, *tex_fp = nullptr;
    CALL("sceGxmShaderPatcherCreateVertexProgram", CreateVP, nullptr, tex_v, tex_attr, 2, &tex_stream, 1, &tex_vp);
    CALL("sceGxmShaderPatcherCreateFragmentProgram", CreateFP, nullptr, tex_f, 0, 0, nullptr, tex_v, &tex_fp);

    // Alpha blending as vita2d sets it up.
    SceGxmVertexAttribute col_attr[2] = {
        { 0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, static_cast<uint16_t>(param(col_v, "aPosition")->resource_index) },
        { 0, 12, SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4, static_cast<uint16_t>(param(col_v, "aColor")->resource_index) },
    };
    SceGxmVertexStream col_stream{ 16, SCE_GXM_INDEX_SOURCE_EACH_VERTEX_16BIT };
    SceGxmBlendInfo blend{};
    blend.colorMask = SCE_GXM_COLOR_MASK_ALL;
    blend.colorFunc = SCE_GXM_BLEND_FUNC_ADD;
    blend.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
    blend.colorSrc = SCE_GXM_BLEND_FACTOR_SRC_ALPHA;
    blend.colorDst = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE;
    blend.alphaDst = SCE_GXM_BLEND_FACTOR_ZERO;
    void *col_vp = nullptr, *col_fp = nullptr;
    CALL("sceGxmShaderPatcherCreateVertexProgram", CreateVP, nullptr, col_v, col_attr, 2, &col_stream, 1, &col_vp);
    CALL("sceGxmShaderPatcherCreateFragmentProgram", CreateFP, nullptr, col_f, 0, 0, &blend, col_v, &col_fp);

    // Geometry.
    auto *indices = static_cast<uint16_t *>(guest_alloc(4096));
    for (int i = 0; i < 4; i++)
        indices[i] = static_cast<uint16_t>(i);
    auto *clear_verts = static_cast<float *>(guest_alloc(4096));
    const float quad[] = { -1, -1, 1, -1, -1, 1, 1, 1 };
    std::memcpy(clear_verts, quad, sizeof(quad));
    // x, y, z, u, v in pixels; wvp maps pixels to clip space.
    auto *tex_verts = static_cast<float *>(guest_alloc(4096));
    const float tquad[] = { 0, 0, 0.5f, 0, 0, W, 0, 0.5f, 1, 0, 0, H, 0.5f, 0, 1, W, H, 0.5f, 1, 1 };
    std::memcpy(tex_verts, tquad, sizeof(tquad));
    const float wvp[16] = { 2.0f / W, 0, 0, 0, 0, -2.0f / H, 0, 0, 0, 0, 1, 0, -1, 1, 0, 1 };

    // A 2x2 linear texture (rows are 8 pixels apart in memory).
    auto *texels = static_cast<uint32_t *>(guest_alloc(4096));
    texels[0] = 0xFF0000FF; // red   (A B G R from the top byte)
    texels[1] = 0xFF00FF00; // green
    texels[8] = 0xFFFF0000; // blue
    texels[9] = 0xFFFFFFFF; // white
    alignas(16) SceGxmTexture tex;
    CALL("sceGxmTextureInitLinear", int (*)(void *, const void *, uint32_t, uint32_t, uint32_t, uint32_t), &tex, texels,
        SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 2, 2, 1);

    using Begin = int (*)(void *, uint32_t, void *, const void *, void *, void *, const void *, const void *);
    using Draw = int (*)(void *, uint32_t, uint32_t, const void *, uint32_t);
    using SetUniform = int (*)(void *, const SceGxmProgramParameter *, uint32_t, uint32_t, const float *);
    using Reserve = int (*)(void *, void **);
    int r;

    // Scene 1: clear to blue with the clear shader.
    r = CALL("sceGxmBeginScene", Begin, ctx, 0, rt, nullptr, nullptr, nullptr, color_surface, depth_surface);
    CALL("sceGxmSetVertexProgram", void (*)(void *, void *), ctx, clear_vp);
    CALL("sceGxmSetFragmentProgram", void (*)(void *, void *), ctx, clear_fp);
    void *ub = nullptr;
    CALL("sceGxmReserveFragmentDefaultUniformBuffer", Reserve, ctx, &ub);
    const float blue[4] = { 0, 0, 1, 1 };
    CALL("sceGxmSetUniformDataF", SetUniform, ub, param(clear_f, "uClearColor"), 0, 4, blue);
    CALL("sceGxmSetVertexStream", int (*)(void *, uint32_t, const void *), ctx, 0, clear_verts);
    r |= CALL("sceGxmDraw", Draw, ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, indices, 4);
    r |= CALL("sceGxmEndScene", int (*)(void *, const void *, const void *), ctx, nullptr, nullptr);
    gxm_read_surface(fb);
    std::printf("scene 1 returned %#x\n", r);
    expect_pixel(fb, STRIDE, 5, 5, 0xFFFF0000, "clear");
    expect_pixel(fb, STRIDE, 60, 60, 0xFFFF0000, "clear");

    // Scene 2: the 2x2 texture over the whole surface, nearest filtering.
    r = CALL("sceGxmBeginScene", Begin, ctx, 0, rt, nullptr, nullptr, nullptr, color_surface, depth_surface);
    CALL("sceGxmSetVertexProgram", void (*)(void *, void *), ctx, tex_vp);
    CALL("sceGxmSetFragmentProgram", void (*)(void *, void *), ctx, tex_fp);
    CALL("sceGxmReserveVertexDefaultUniformBuffer", Reserve, ctx, &ub);
    CALL("sceGxmSetUniformDataF", SetUniform, ub, param(tex_v, "wvp"), 0, 16, wvp);
    CALL("sceGxmSetFragmentTexture", int (*)(void *, uint32_t, const void *), ctx, 0, &tex);
    CALL("sceGxmSetVertexStream", int (*)(void *, uint32_t, const void *), ctx, 0, tex_verts);
    r |= CALL("sceGxmDraw", Draw, ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, indices, 4);
    r |= CALL("sceGxmEndScene", int (*)(void *, const void *, const void *), ctx, nullptr, nullptr);
    gxm_read_surface(fb);
    std::printf("scene 2 returned %#x\n", r);
    expect_pixel(fb, STRIDE, 10, 10, 0xFF0000FF, "texture top-left red");
    expect_pixel(fb, STRIDE, 50, 10, 0xFF00FF00, "texture top-right green");
    expect_pixel(fb, STRIDE, 10, 50, 0xFFFF0000, "texture bottom-left blue");
    expect_pixel(fb, STRIDE, 50, 50, 0xFFFFFFFF, "texture bottom-right white");

    // Scene 3: a half-transparent black rectangle over the left half, with
    // the colour shader and alpha blending.
    auto *col_verts = static_cast<uint8_t *>(guest_alloc(4096));
    const float cpos[4][3] = { { 0, 0, 0.5f }, { W / 2, 0, 0.5f }, { 0, H, 0.5f }, { W / 2, H, 0.5f } };
    for (int i = 0; i < 4; i++) {
        std::memcpy(col_verts + i * 16, cpos[i], 12);
        const uint8_t rgba[4] = { 0, 0, 0, 128 };
        std::memcpy(col_verts + i * 16 + 12, rgba, 4);
    }
    r = CALL("sceGxmBeginScene", Begin, ctx, 0, rt, nullptr, nullptr, nullptr, color_surface, depth_surface);
    CALL("sceGxmSetVertexProgram", void (*)(void *, void *), ctx, col_vp);
    CALL("sceGxmSetFragmentProgram", void (*)(void *, void *), ctx, col_fp);
    CALL("sceGxmReserveVertexDefaultUniformBuffer", Reserve, ctx, &ub);
    CALL("sceGxmSetUniformDataF", SetUniform, ub, param(col_v, "wvp"), 0, 16, wvp);
    CALL("sceGxmSetVertexStream", int (*)(void *, uint32_t, const void *), ctx, 0, col_verts);
    r |= CALL("sceGxmDraw", Draw, ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, indices, 4);
    uint32_t notified = 0;
    const uint32_t notify[2] = { static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&notified)), 7 };
    const bool low = reinterpret_cast<uintptr_t>(&notified) < (1ull << 32);
    r |= CALL("sceGxmEndScene", int (*)(void *, const void *, const void *), ctx, nullptr, low ? notify : nullptr);
    gxm_read_surface(fb);
    std::printf("scene 3 returned %#x\n", r);
    expect_pixel(fb, STRIDE, 10, 10, 0x8000007F, "blended red");
    expect_pixel(fb, STRIDE, 50, 10, 0xFF00FF00, "untouched green");
    if (low && notified != 7) {
        std::printf("FAIL fragment notification not written\n");
        failures++;
    }

    // Scene 4: an 8x8 swizzled UBC3 (DXT5) texture of four solid blocks,
    // the format Dragon's Crown uses, drawn opaque over the whole surface.
    auto *bc = static_cast<uint8_t *>(guest_alloc(4096));
    const uint16_t block_rgb565[4] = { 0xF800, 0x07E0, 0x001F, 0xFFFF }; // red, green, blue, white
    for (int b = 0; b < 4; b++) {
        uint8_t *blk = bc + b * 16;
        blk[0] = 255; blk[1] = 255; // alpha endpoints; alpha indices 0
        std::memcpy(blk + 8, &block_rgb565[b], 2);
        std::memcpy(blk + 10, &block_rgb565[b], 2); // colour indices 0
    }
    alignas(16) SceGxmTexture bctex;
    CALL("sceGxmTextureInitSwizzled", int (*)(void *, const void *, uint32_t, uint32_t, uint32_t, uint32_t), &bctex, bc,
        SCE_GXM_TEXTURE_FORMAT_UBC3_ABGR, 8, 8, 1);
    r = CALL("sceGxmBeginScene", Begin, ctx, 0, rt, nullptr, nullptr, nullptr, color_surface, depth_surface);
    CALL("sceGxmSetVertexProgram", void (*)(void *, void *), ctx, tex_vp);
    CALL("sceGxmSetFragmentProgram", void (*)(void *, void *), ctx, tex_fp);
    CALL("sceGxmReserveVertexDefaultUniformBuffer", Reserve, ctx, &ub);
    CALL("sceGxmSetUniformDataF", SetUniform, ub, param(tex_v, "wvp"), 0, 16, wvp);
    CALL("sceGxmSetFragmentTexture", int (*)(void *, uint32_t, const void *), ctx, 0, &bctex);
    CALL("sceGxmSetVertexStream", int (*)(void *, uint32_t, const void *), ctx, 0, tex_verts);
    r |= CALL("sceGxmDraw", Draw, ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, indices, 4);
    r |= CALL("sceGxmEndScene", int (*)(void *, const void *, const void *), ctx, nullptr, nullptr);
    gxm_read_surface(fb);
    std::printf("scene 4 returned %#x\n", r);
    {
        const int pts[4][2] = { { 10, 10 }, { 50, 10 }, { 10, 50 }, { 50, 50 } };
        const uint32_t want[4] = { 0xFF0000FF, 0xFF00FF00, 0xFFFF0000, 0xFFFFFFFF };
        bool seen[4] = {};
        for (auto &pt : pts) {
            uint32_t px;
            std::memcpy(&px, fb + (pt[1] * STRIDE + pt[0]) * 4, 4);
            int match = -1;
            for (int k = 0; k < 4; k++)
                if (px == want[k]) match = k;
            std::printf("%s UBC3 at (%d,%d): got %08x\n", match >= 0 ? "ok  " : "FAIL", pt[0], pt[1], px);
            if (match < 0) failures++;
            else seen[match] = true;
        }
        if (!(seen[0] && seen[1] && seen[2] && seen[3])) {
            std::printf("FAIL UBC3 blocks not all distinct\n");
            failures++;
        }
    }

    // Flip: the surface is shown from GL.
    const int shown = gxm_present_surface(fb, W, H);
    std::printf("%s present from GL\n", shown ? "ok  " : "FAIL");
    failures += !shown;

    std::printf(failures ? "FAILED (%d)\n" : "PASS\n", failures);
    return failures ? 1 : 0;
}
