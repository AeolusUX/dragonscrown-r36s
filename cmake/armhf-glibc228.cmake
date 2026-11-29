# Cross build for armhf against glibc 2.28, for firmware with an older
# userland (ArkOS ships 2.30). GCC versions that target glibc 2.28 natively
# (Debian 10's GCC 8) cannot build the C++23 shader code, so this uses zig's
# clang, which carries its own glibc 2.28 link stubs and a static libc++.
# DCRT_SYSROOT_INCLUDE holds only third-party headers (SDL2, GLES, KHR, EGL,
# freetype2, zlib); DCRT_SYSROOT_LIB holds libz.so. tools/build_glibc228.sh
# fills both.
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)
set(CMAKE_C_COMPILER ${CMAKE_CURRENT_LIST_DIR}/zig/cc)
set(CMAKE_CXX_COMPILER ${CMAKE_CURRENT_LIST_DIR}/zig/c++)
set(CMAKE_ASM_COMPILER ${CMAKE_CURRENT_LIST_DIR}/zig/cc)
set(CMAKE_C_FLAGS_INIT "-mcpu=cortex_a7")
set(CMAKE_CXX_FLAGS_INIT "-mcpu=cortex_a7")
set(CMAKE_ASM_FLAGS_INIT "-mcpu=cortex_a7")
set(CMAKE_AR ${CMAKE_CURRENT_LIST_DIR}/zig/ar CACHE FILEPATH "")
set(CMAKE_RANLIB ${CMAKE_CURRENT_LIST_DIR}/zig/ranlib CACHE FILEPATH "")
set(CMAKE_FIND_ROOT_PATH ${DCRT_SYSROOT})
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
