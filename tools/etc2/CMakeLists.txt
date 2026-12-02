# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.18)
project(dcrt_etc2_build LANGUAGES CXX)

# The encoder is only needed on the machine that prepares cache files.
include(FetchContent)
FetchContent_Declare(etc2comp
  GIT_REPOSITORY https://github.com/google/etc2comp.git
  GIT_TAG 39422c1aa2f4889d636db5790af1d0be6ff3a226
  SOURCE_SUBDIR EtcLib)
FetchContent_MakeAvailable(etc2comp)
find_package(Threads REQUIRED)

add_executable(dcrt-etc2-build build.cpp ../../src/gxm/etc2_cache.cpp)
target_compile_features(dcrt-etc2-build PRIVATE cxx_std_17)
target_include_directories(dcrt-etc2-build PRIVATE ../../src/gxm
  ${etc2comp_SOURCE_DIR}/EtcLib/Etc ${etc2comp_SOURCE_DIR}/EtcLib/EtcCodec)
target_link_libraries(dcrt-etc2-build PRIVATE EtcLib Threads::Threads)
