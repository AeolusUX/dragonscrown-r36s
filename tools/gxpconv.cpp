// SPDX-License-Identifier: GPL-2.0-or-later
// gxpconv: translate GXP shader files to GLSL ES with Vita3K's recompiler,
// then compile the result with glslang to check it is valid GLSL ES.
//   gxpconv [-o dir] file.gxp...
// Exit status is the number of shaders that failed.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>

#include "shader/gxp_glsl.h"

static bool check_glsl(const std::string &src, bool fragment, std::string &log)
{
    glslang::TShader sh(fragment ? EShLangFragment : EShLangVertex);
    const char *s = src.c_str();
    sh.setStrings(&s, 1);
    bool ok = sh.parse(GetDefaultResources(), 100, ENoProfile, false, false, EShMsgDefault);
    log = sh.getInfoLog();
    return ok;
}

int main(int argc, char **argv)
{
    std::string outdir;
    std::vector<std::string> files;
    for (int i = 1; i < argc; i++) {
        if (!std::strcmp(argv[i], "-o") && i + 1 < argc)
            outdir = argv[++i];
        else
            files.push_back(argv[i]);
    }
    if (files.empty()) {
        std::fprintf(stderr, "usage: %s [-o dir] file.gxp...\n", argv[0]);
        return 255;
    }
    glslang::InitializeProcess();
    int failed = 0;
    for (const auto &f : files) {
        std::ifstream in(f, std::ios::binary);
        std::vector<char> data((std::istreambuf_iterator<char>(in)), {});
        if (data.size() < 16 || std::memcmp(data.data(), "GXP", 4)) {
            std::printf("FAIL %s: not a GXP file\n", f.c_str());
            failed++;
            continue;
        }
        const bool frag = dc_gxp_is_fragment(data.data());
        char *glsl = dc_gxp_to_glsl(data.data(), f.c_str(), nullptr);
        if (!glsl) {
            std::printf("FAIL %s: translation failed\n", f.c_str());
            failed++;
            continue;
        }
        std::string log;
        bool ok = check_glsl(glsl, frag, log);
        std::printf("%s %s (%s, %zu bytes of GLSL)\n", ok ? "OK  " : "FAIL", f.c_str(),
                    frag ? "fragment" : "vertex", std::strlen(glsl));
        if (!ok) {
            std::printf("%s\n%s\n", log.c_str(), glsl);
            failed++;
        }
        if (!outdir.empty()) {
            std::string base = f.substr(f.find_last_of('/') + 1);
            std::ofstream(outdir + "/" + base + (frag ? ".frag" : ".vert")) << glsl;
        }
        std::free(glsl);
    }
    glslang::FinalizeProcess();
    return failed;
}
