# SPDX-License-Identifier: GPL-3.0-or-later
# Shader translation: Vita3K's GXP recompiler (vendored subset in vita3k/,
# see vita3k/README.md) on top of glslang's SPIR-V builder and SPIRV-Cross.

set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "" FORCE)
set(ENABLE_HLSL OFF CACHE BOOL "" FORCE)
set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
set(GLSLANG_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
set(ENABLE_SPVREMAPPER OFF CACHE BOOL "" FORCE)
add_subdirectory(glslang EXCLUDE_FROM_ALL)

set(SPIRV_CROSS_CLI OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_HLSL OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_MSL OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_CPP OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_REFLECT OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_C_API OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_UTIL OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_SKIP_INSTALL ON CACHE BOOL "" FORCE)
add_subdirectory(SPIRV-Cross EXCLUDE_FROM_ALL)

add_subdirectory(fmt EXCLUDE_FROM_ALL)

# Portable first-run ETC2 texture cache encoder (Apache-2.0, Google Etc2Comp).
# Keep it as a library: the runtime encodes BCn textures on first use and
# stores ETC2 blocks for direct GLES upload on later runs.
file(GLOB ETC2COMP_SOURCES
     ${CMAKE_CURRENT_SOURCE_DIR}/etc2comp/EtcLib/Etc/*.cpp
     ${CMAKE_CURRENT_SOURCE_DIR}/etc2comp/EtcLib/EtcCodec/*.cpp)
add_library(etc2comp STATIC ${ETC2COMP_SOURCES})
set_target_properties(etc2comp PROPERTIES CXX_STANDARD 11 CXX_STANDARD_REQUIRED ON)
target_include_directories(etc2comp PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/etc2comp/EtcLib/Etc
  ${CMAKE_CURRENT_SOURCE_DIR}/etc2comp/EtcLib/EtcCodec)
target_compile_options(etc2comp PRIVATE -w)

file(GLOB VITA3K_SHADER_SOURCES
     ${CMAKE_CURRENT_SOURCE_DIR}/vita3k/shader/src/*.cpp
     ${CMAKE_CURRENT_SOURCE_DIR}/vita3k/shader/src/translator/*.cpp)
add_library(vita3k_shader STATIC ${VITA3K_SHADER_SOURCES}
            ${CMAKE_CURRENT_SOURCE_DIR}/vita3k/gxm/src/gxp.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/vita3k/gxm/src/color.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/vita3k/gxm/src/textures.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/vita3k/gxm/src/attributes.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/vita3k/gxm/src/stream.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/vita3k/renderer/src/texture/format.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/vita3k/renderer/src/texture/pvrt-dec.cpp)
set_target_properties(vita3k_shader PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
target_include_directories(vita3k_shader PUBLIC
  ${CMAKE_SOURCE_DIR}/src/vita3k_shim
  ${CMAKE_CURRENT_SOURCE_DIR}/vita3k/shader/include
  ${CMAKE_CURRENT_SOURCE_DIR}/vita3k/gxm/include
  ${CMAKE_CURRENT_SOURCE_DIR}/vita3k/features/include
  ${CMAKE_CURRENT_SOURCE_DIR}/vita3k/util/include
  ${CMAKE_CURRENT_SOURCE_DIR}/vita3k/renderer/include)
target_compile_options(vita3k_shader PRIVATE -w -include cassert)
# Take Vita3K's Android (OpenGL ES) code paths; the GLSL ES version is
# configurable because Panfrost on Mali-G31 tops out at ES 3.1.
set(DCRT_GLSL_ES_VERSION 310 CACHE STRING "GLSL ES version of translated shaders")
target_compile_definitions(vita3k_shader PRIVATE DCRT_GLES=1
                           DCRT_GLSL_ES_VERSION=${DCRT_GLSL_ES_VERSION})
target_link_libraries(vita3k_shader PUBLIC fmt::fmt)
target_link_libraries(vita3k_shader PRIVATE SPIRV spirv-cross-glsl)

add_library(gxp_glsl STATIC ${CMAKE_SOURCE_DIR}/src/shader/gxp_glsl.cpp)
set_target_properties(gxp_glsl PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
target_include_directories(gxp_glsl PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(gxp_glsl PRIVATE vita3k_shader)

add_executable(gxpconv ${CMAKE_SOURCE_DIR}/tools/gxpconv.cpp)
set_target_properties(gxpconv PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
target_link_libraries(gxpconv PRIVATE gxp_glsl glslang glslang-default-resource-limits)

# The GXM renderer (OpenGL ES 3.1). GL is loaded at run time, so only the
# GLES 3 headers are needed.
find_path(GLES3_INCLUDE_DIR GLES3/gl31.h)
if(GLES3_INCLUDE_DIR)
  add_library(gxm_gl STATIC ${CMAKE_SOURCE_DIR}/src/gxm/gxm.cpp
              ${CMAKE_SOURCE_DIR}/src/gxm/texture.cpp
              ${CMAKE_SOURCE_DIR}/src/gxm/texture_cache.cpp
              ${CMAKE_SOURCE_DIR}/src/gxm/gl.cpp)
  set_target_properties(gxm_gl PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
  target_include_directories(gxm_gl PUBLIC ${CMAKE_SOURCE_DIR}/src ${GLES3_INCLUDE_DIR})
  target_compile_options(gxm_gl PRIVATE -Wall -Wno-unused-parameter -Wno-missing-field-initializers)
  target_link_libraries(gxm_gl PUBLIC gxp_glsl vita3k_shader PRIVATE etc2comp)
endif()
