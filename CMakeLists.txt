# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.13)
project(dcrt C CXX ASM)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  # Without a build type there is no optimisation: dcrt's own code ran
  # about 2.5x slower on an RK3326 handheld.
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -Wno-unused-parameter)

find_package(ZLIB REQUIRED)

# Portable reader + NID names: builds on any host.
add_library(vitaelf STATIC src/vita_elf.c src/nid_lookup.c src/nid_db.c
                    src/reloc.c)
target_include_directories(vitaelf PUBLIC src)
target_link_libraries(vitaelf PUBLIC ZLIB::ZLIB)

add_executable(vita-inspect tools/vita_inspect.c)

add_subdirectory(third_party)
target_link_libraries(vita-inspect PRIVATE vitaelf)

# The runtime itself runs Vita ARMv7 code natively, so it only builds for
# 32-bit ARM hard-float (armhf). Use cmake/armhf-toolchain.cmake to cross build.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm|armv7.*|armhf)$")
  add_executable(dcrt src/main.c src/loader.c src/hle.c src/hle_kernel.c
                      src/hle_libc.c src/hle_io.c src/savemgr.c src/zipread.c src/menutext.c src/hle_misc.c
                     src/guest_patch.c
                     src/hle_ngs.c src/hle_ult.c src/hle_audio.c src/hle_pvf.c src/hle_net.c src/hle_adhoc.c src/hle_rudp.c src/osk.c src/ime.c src/video.c
                     src/thunk.S)
  target_compile_options(dcrt PRIVATE -marm)
  # The build's git commit, printed at startup for bug reports.
  execute_process(COMMAND git describe --always --dirty --abbrev=7
                  WORKING_DIRECTORY ${CMAKE_SOURCE_DIR} OUTPUT_VARIABLE DCRT_GIT
                  OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if(NOT DCRT_GIT)
    set(DCRT_GIT unknown)
  endif()
  set_source_files_properties(src/main.c PROPERTIES COMPILE_DEFINITIONS "DCRT_VERSION=\"${DCRT_GIT}\"")
  # LibAtrac9 (MIT, Alex Barney) decodes the game's ATRAC9 sound.
  file(GLOB LIBATRAC9_SOURCES third_party/libatrac9/*.c)
  add_library(atrac9 STATIC ${LIBATRAC9_SOURCES})
  target_compile_options(atrac9 PRIVATE -O2 -w)
  target_link_libraries(dcrt PRIVATE atrac9)
  find_package(Threads REQUIRED)
  # SDL2 and GLES are opened with dlopen at run time; only their headers are
  # needed to build.
  find_path(SDL2_INCLUDE_DIR SDL.h PATH_SUFFIXES SDL2 REQUIRED)
  find_path(GLES2_INCLUDE_DIR GLES2/gl2.h REQUIRED)
  # FreeType is opened with dlopen too; its headers are the same on every
  # architecture.
  find_path(FREETYPE_INCLUDE_DIR ft2build.h PATH_SUFFIXES freetype2 REQUIRED)
  target_include_directories(dcrt PRIVATE ${SDL2_INCLUDE_DIR} ${GLES2_INCLUDE_DIR} ${FREETYPE_INCLUDE_DIR})
  target_link_libraries(dcrt PRIVATE vitaelf gxm_gl Threads::Threads m ${CMAKE_DL_LIBS})
  set_target_properties(dcrt PROPERTIES LINKER_LANGUAGE CXX)
else()
  message(STATUS "Not an armhf target: building vita-inspect only")
  # Desktop test of the GXM renderer against a software OpenGL ES 3.1.
  option(DCRT_GXM_TEST "Build the desktop GXM renderer test (needs SDL2 headers)" OFF)
  if(DCRT_GXM_TEST AND TARGET gxm_gl)
    find_package(Threads REQUIRED)
    find_path(SDL2_INCLUDE_DIR SDL.h PATH_SUFFIXES SDL2 REQUIRED)
    add_executable(gxm_test tests/gxm_test.cpp src/video.c)
    set_target_properties(gxm_test PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
    target_include_directories(gxm_test PRIVATE src ${SDL2_INCLUDE_DIR})
    target_link_libraries(gxm_test PRIVATE gxm_gl Threads::Threads ${CMAKE_DL_LIBS})
  endif()
endif()

enable_testing()
add_test(NAME gxpconv
         COMMAND gxpconv
                 ${CMAKE_SOURCE_DIR}/tests/data/vita2d/clear_f.gxp
                 ${CMAKE_SOURCE_DIR}/tests/data/vita2d/clear_v.gxp
                 ${CMAKE_SOURCE_DIR}/tests/data/vita2d/color_f.gxp
                 ${CMAKE_SOURCE_DIR}/tests/data/vita2d/color_v.gxp
                 ${CMAKE_SOURCE_DIR}/tests/data/vita2d/texture_f.gxp
                 ${CMAKE_SOURCE_DIR}/tests/data/vita2d/texture_tint_f.gxp
                 ${CMAKE_SOURCE_DIR}/tests/data/vita2d/texture_v.gxp)
if(TARGET gxm_test)
  add_test(NAME gxm COMMAND gxm_test ${CMAKE_SOURCE_DIR}/tests/data/vita2d)
  set_tests_properties(gxm PROPERTIES SKIP_RETURN_CODE 77)
endif()
if(NOT CMAKE_CROSSCOMPILING)
  find_package(Threads REQUIRED)
  add_executable(savemgr_menutext_test tests/savemgr_menutext_test.c src/savemgr.c src/zipread.c
                 src/menutext.c)
  target_include_directories(savemgr_menutext_test PRIVATE src)
  target_link_libraries(savemgr_menutext_test PRIVATE Threads::Threads ZLIB::ZLIB)
  add_test(NAME savemgr_menutext COMMAND savemgr_menutext_test)
  add_executable(ime_test tests/ime_test.c src/ime.c)
  add_test(NAME ime COMMAND ime_test)
endif()
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
  add_test(NAME synthetic
           COMMAND ${CMAKE_COMMAND} -E env
                   BUILD_DIR=${CMAKE_BINARY_DIR}
                   sh ${CMAKE_SOURCE_DIR}/tests/run_synthetic.sh)
endif()
