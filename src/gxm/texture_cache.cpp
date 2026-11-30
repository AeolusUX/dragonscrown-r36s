// SPDX-License-Identifier: GPL-3.0-or-later
#include "texture_cache.h"

#include <Etc.h>
#include <EtcErrorMetric.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>
#include <unistd.h>

namespace dcgxm {
namespace {
constexpr uint32_t kVersion = 1;

// The encoder holds a float copy of the whole image (16 bytes per texel) and a
// Block4x4 (about 300 bytes) for every 4x4 block, so its peak grows with the
// image: roughly 50 MB for 1024x1024 and 200 MB for 2048x2048. That transient
// is the one thing this cache adds to a 918 MB handheld, and it is large
// enough to make the game's own allocation fail. Textures above this budget
// therefore skip the cache and take the RGBA upload path (which is what the
// build before the cache used, and worked for any size).
//
// Encoding in tiles would keep the peak near 1 MB, but measures differently
// from a whole-image encode: on a 256x256 test, 37 of 4096 blocks were encoded
// differently, so the encoder is not block-independent in practice. That is
// not worth an unmeasured quality change, hence the size budget instead.
constexpr uint32_t kDefaultMaxPixels = 1024u * 1024u;

#pragma pack(push, 1)
struct Header {
    char magic[8];
    uint32_t version, source_width, source_height, width, height, mip_count, format, payload_size;
    uint64_t source_hash;
    uint32_t payload_hash;
};
#pragma pack(pop)
uint64_t hits, misses, transcodes, skipped;
double encode_ms;

bool trace_enabled() {
    const char *e = std::getenv("DCRT_TRACE_GXM");
    return e && *e && std::strcmp(e, "0") != 0;
}

// DCRT_TEX_CACHE=off (or 0) turns the cache off entirely, so the same build
// can be compared against the plain RGBA path without editing anything.
bool cache_enabled() {
    const char *e = std::getenv("DCRT_TEX_CACHE");
    return !(e && (*e == '0' || std::strcmp(e, "off") == 0));
}

// Largest texture the encoder is allowed to work on, in pixels.
uint32_t max_pixels() {
    static const uint32_t v = [] {
        const char *e = std::getenv("DCRT_TEX_CACHE_MAX");
        if (e && *e)
            return static_cast<uint32_t>(std::strtoul(e, nullptr, 10));
        return kDefaultMaxPixels;
    }();
    return v;
}

struct Rss {
    long rss, peak;
};

Rss read_rss() {
    Rss r{0, 0};
    FILE *f = std::fopen("/proc/self/status", "r");
    if (!f)
        return r;
    char line[160];
    while (std::fgets(line, sizeof line, f)) {
        if (!std::strncmp(line, "VmRSS:", 6))
            r.rss = std::atol(line + 6);
        else if (!std::strncmp(line, "VmHWM:", 6))
            r.peak = std::atol(line + 6);
    }
    std::fclose(f);
    return r;
}

uint32_t hash_bytes(const uint8_t *p, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 16777619u;
    return h;
}

bool read_entry(const std::string &path, Header &h, std::vector<uint8_t> &blocks,
                uint32_t sw, uint32_t sh, uint32_t w, uint32_t ht, uint32_t mips,
                uint64_t key, bool source_has_alpha, bool srgb) {
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    // The alpha format is chosen from the decoded pixels, not from the source
    // format, so a BC3 texture whose alpha happens to be all 255 is written as
    // RGB8. Requiring "RGB8 only when the source has no alpha" made such an
    // entry readable exactly once and rejected on every later launch, so the
    // texture was decoded and encoded again every time.
    const uint32_t want_alpha =
        srgb ? GL_COMPRESSED_SRGB8_ALPHA8_ETC2_EAC : GL_COMPRESSED_RGBA8_ETC2_EAC;
    const uint32_t want_rgb = srgb ? GL_COMPRESSED_SRGB8_ETC2 : GL_COMPRESSED_RGB8_ETC2;
    const bool ok = std::fread(&h, sizeof(h), 1, f) == 1 &&
        std::memcmp(h.magic, "DCRTETC2", 8) == 0 && h.version == kVersion &&
        h.source_width == sw && h.source_height == sh && h.width == w && h.height == ht &&
        h.mip_count == mips && h.source_hash == key &&
        (h.format == want_alpha || h.format == want_rgb) &&
        h.payload_size == ((w + 3) / 4) * ((ht + 3) / 4) * (h.format == want_alpha ? 16u : 8u);
    if (ok) {
        blocks.resize(h.payload_size);
        if (std::fread(blocks.data(), 1, blocks.size(), f) != blocks.size() ||
            hash_bytes(blocks.data(), blocks.size()) != h.payload_hash) {
            blocks.clear();
            std::fclose(f);
            return false;
        }
        const int trailing = std::fgetc(f);
        std::fclose(f);
        return trailing == EOF;
    }
    std::fclose(f);
    return false;
}

void write_entry(const std::string &path, const Header &h, const std::vector<uint8_t> &blocks) {
    const std::string tmp = path + ".tmp." + std::to_string(static_cast<long long>(getpid()));
    FILE *f = std::fopen(tmp.c_str(), "wb");
    if (!f) return;
    bool ok = std::fwrite(&h, sizeof(h), 1, f) == 1 && std::fwrite(blocks.data(), 1, blocks.size(), f) == blocks.size();
    if (ok) ok = std::fflush(f) == 0 && fsync(fileno(f)) == 0;
    if (std::fclose(f) != 0) ok = false;
    if (ok) {
        std::error_code ec;
        std::filesystem::rename(tmp, path, ec);
        if (ec) std::filesystem::remove(tmp, ec);
    } else {
        std::remove(tmp.c_str());
    }
}
} // namespace

bool upload_etc2_cache(uint32_t sw, uint32_t sh,
                       uint32_t w, uint32_t h, uint32_t mips,
                       uint64_t source_hash, bool srgb, bool source_has_alpha,
                       const std::function<void(std::vector<uint8_t> &)> &decode_rgba) {
    if (!cache_enabled())
        return false;
    if (!w || !h || !sw || !sh)
        return false;
    if (static_cast<uint64_t>(w) * h > max_pixels()) {
        ++skipped;
        return false; /* the RGBA path handles it, as it did before the cache */
    }
    static const char *directory = [] {
        const char *e = std::getenv("DCRT_TEX_CACHE");
        return e && *e ? e : "texturecache";
    }();
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    if (ec) return false;
    char key[96];
    std::snprintf(key, sizeof(key), "%016llx_%ux%u_%ux%u_%u_%08x.etc2",
        static_cast<unsigned long long>(source_hash), sw, sh, w, h, mips,
        (srgb ? 2u : 0u) | (source_has_alpha ? 1u : 0u));
    const std::string path = (std::filesystem::path(directory) / key).string();
    Header header{};
    std::vector<uint8_t> blocks;
    uint32_t internal = 0;
    if (read_entry(path, header, blocks, sw, sh, w, h, mips, source_hash, source_has_alpha, srgb)) {
        internal = header.format;
        ++hits;
    } else {
        ++misses;
        const auto start = std::chrono::steady_clock::now();
        const Rss before = read_rss();
        try {
            std::vector<uint8_t> rgba;
            decode_rgba(rgba);
            if (rgba.size() != static_cast<size_t>(w) * h * 4) return false;
            bool opaque = true;
            for (size_t i = 3; i < rgba.size(); i += 4)
                if (rgba[i] != 255) { opaque = false; break; }
            const bool alpha = source_has_alpha || !opaque;
            internal = alpha
                ? (srgb ? GL_COMPRESSED_SRGB8_ALPHA8_ETC2_EAC : GL_COMPRESSED_RGBA8_ETC2_EAC)
                : (srgb ? GL_COMPRESSED_SRGB8_ETC2 : GL_COMPRESSED_RGB8_ETC2);
            std::vector<float> pixels(static_cast<size_t>(w) * h * 4);
            for (size_t i = 0; i < pixels.size(); ++i) pixels[i] = rgba[i] / 255.0f;
            Etc::Image image(pixels.data(), w, h, Etc::RGBA);
            image.Encode(alpha ? (srgb ? Etc::Image::Format::SRGBA8 : Etc::Image::Format::RGBA8)
                               : (srgb ? Etc::Image::Format::SRGB8 : Etc::Image::Format::RGB8),
                         Etc::RGBA, 10.0f, 4, 4);
            const uint32_t bytes = image.GetEncodingBitsBytes();
            if (!bytes || !image.GetEncodingBits()) return false;
            std::unique_ptr<unsigned char[]> encoded(image.GetEncodingBits());
            blocks.assign(encoded.get(), encoded.get() + bytes);
            header = {{'D','C','R','T','E','T','C','2'}, kVersion, sw, sh, w, h, mips,
                      internal, bytes, source_hash, hash_bytes(blocks.data(), blocks.size())};
            if (bytes != ((w + 3) / 4) * ((h + 3) / 4) * (alpha ? 16u : 8u)) return false;
            write_entry(path, header, blocks);
        } catch (...) {
            // Running out of memory in the encoder must fall back to the RGBA
            // upload path, not take the game down through std::terminate.
            return false;
        }
        ++transcodes;
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        encode_ms += ms;
        if (trace_enabled()) {
            // VmHWM never falls, so the delta is the peak this encode added:
            // the number that says whether the transient is the problem.
            const Rss after = read_rss();
            std::fprintf(stderr,
                "[dcrt] ETC2 encode %ux%u -> %ux%u: %.1f ms, RSS %ld -> %ld kB, peak +%ld kB, %zu bytes\n",
                sw, sh, w, h, ms, before.rss, after.rss, after.peak - before.peak, blocks.size());
        }
    }
    dcgl::glCompressedTexImage2D(GL_TEXTURE_2D, 0, internal, static_cast<GLsizei>(w), static_cast<GLsizei>(h), 0,
                           static_cast<GLsizei>(blocks.size()), blocks.data());
    dcgl::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
    dcgl::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    if (trace_enabled())
        std::fprintf(stderr, "[dcrt] ETC2 cache %s: hit=%llu miss=%llu transcode=%llu skip=%llu encode=%.1fms upload=%zu bytes format=%#x\n",
            path.c_str(), static_cast<unsigned long long>(hits), static_cast<unsigned long long>(misses),
            static_cast<unsigned long long>(transcodes), static_cast<unsigned long long>(skipped),
            encode_ms, blocks.size(), internal);
    return true;
}
} // namespace dcgxm
