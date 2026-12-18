# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.18)
project(dcrt_etc2_build LANGUAGES C CXX)

# The encoder is only needed on the machine that prepares cache files.
include(FetchContent)
FetchContent_Declare(etc2comp
  GIT_REPOSITORY https://github.com/google/etc2comp.git
  GIT_TAG 39422c1aa2f4889d636db5790af1d0be6ff3a226
  SOURCE_SUBDIR EtcLib)
FetchContent_MakeAvailable(etc2comp)
find_package(Threads REQUIRED)

# etcpak (BSD-3-Clause, third_party/etcpak) encodes the pre-launch build from
# the game archives (--from-game); Etc2Comp the textures captured in play.
set(ETCPAK_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/etcpak)
add_library(etcpak_lite STATIC ${ETCPAK_DIR}/ProcessRGB.cpp ${ETCPAK_DIR}/Decode.cpp
  ${ETCPAK_DIR}/Tables.cpp ${ETCPAK_DIR}/Dither.cpp ${ETCPAK_DIR}/bcdec.c)
target_compile_features(etcpak_lite PRIVATE cxx_std_17)
target_compile_options(etcpak_lite PRIVATE -O3)
target_include_directories(etcpak_lite PUBLIC ${ETCPAK_DIR})

add_executable(dcrt-etc2-build build.cpp prebuild.cpp ../../src/gxm/etc2_cache.cpp)
target_compile_features(dcrt-etc2-build PRIVATE cxx_std_20)
target_include_directories(dcrt-etc2-build PRIVATE ../../src/gxm
  ${etc2comp_SOURCE_DIR}/EtcLib/Etc ${etc2comp_SOURCE_DIR}/EtcLib/EtcCodec)
target_link_libraries(dcrt-etc2-build PRIVATE EtcLib etcpak_lite Threads::Threads)
# Ship without debug info.
target_link_options(dcrt-etc2-build PRIVATE -s)
