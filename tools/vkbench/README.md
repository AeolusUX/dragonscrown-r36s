# GL ES vs Vulkan draw-submission benchmark

Scratch tool to judge whether a Vulkan renderer would help dcrt. Draws 1,800
small textured quads per frame offscreen, split into N draws (-d), with a
texture change, a 128-byte uniform update and streamed vertices per draw and a
blend change every 4 draws. Prints CPU submit time and full frame time.

    ./bench_gl_armhf -d 60 ; ./bench_gl_armhf -d 450
    ./bench_vk_arm64 -d 60 ; ./bench_vk_arm64 -d 450

Build: `<triple>-gcc -O2 -o bench_vk bench_vk.c -ldl -lm` (needs Vulkan/EGL/GLES
headers only; libraries are dlopened). Shaders: `glslangValidator -V vs.vert --vn spv_vs -o vs.h`.
