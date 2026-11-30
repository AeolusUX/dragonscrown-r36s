#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Builds dcrt-glibc2.28: the armhf runtime linked against glibc 2.28, for
# firmware with an older userland (ArkOS ships glibc 2.30). The launcher
# picks it when the normal dcrt cannot start (glibc older than 2.38).
#
# Debian 10's GCC 8 (the last GCC that targets glibc 2.28 natively) cannot
# build the C++23 shader code, so this uses zig's clang. zig carries link
# stubs for any glibc version and builds libc++ statically, so nothing in
# the binary asks for a newer glibc than 2.28.
#
# Needs: zig 0.14 ($ZIG, default "zig"), cmake, curl, and the armhf (or any
# arch) headers for SDL2, GLES/EGL/KHR and FreeType under $INCLUDE_ROOT
# (default /usr/include). zlib is built from source and linked statically.
# Usage: tools/build_glibc228.sh [build dir]   (default build-glibc228)
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
out=$(realpath -m "${1:-build-glibc228}")
inc=${INCLUDE_ROOT:-/usr/include}
export ZIG="${ZIG:-zig}"
zlib_ver=1.3.1
zlib_sha=9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23
sys=$out/sysroot
mkdir -p "$sys/usr/include" "$sys/usr/lib"

# Third-party headers only, so zig's own glibc 2.28 headers stay in charge.
# Multiarch copies (SDL's _real_SDL_config.h, zconf.h) are merged in.
for d in SDL2 GLES2 GLES3 KHR EGL freetype2; do
  rm -rf "$sys/usr/include/$d"
  cp -rL "$inc/$d" "$sys/usr/include/$d"
  if [ -d "$inc/arm-linux-gnueabihf/$d" ]; then
    cp -rL "$inc/arm-linux-gnueabihf/$d/." "$sys/usr/include/$d/"
  fi
done

# Static zlib, compiled by the same zig toolchain.
if [ ! -f "$sys/usr/lib/libz.a" ]; then
  src=$out/zlib-$zlib_ver
  if [ ! -d "$src" ]; then
    curl -fsSL -o "$out/zlib.tar.gz" \
      "https://github.com/madler/zlib/releases/download/v$zlib_ver/zlib-$zlib_ver.tar.gz"
    echo "$zlib_sha  $out/zlib.tar.gz" | sha256sum -c -
    tar xzf "$out/zlib.tar.gz" -C "$out"
  fi
  cmake -S "$src" -B "$out/zlib-build" -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE="$here/cmake/armhf-glibc228.cmake" \
        -DCMAKE_INSTALL_PREFIX="$out/zlib-install" >/dev/null
  cmake --build "$out/zlib-build" -j --target zlibstatic
  cp "$out/zlib-build/libz.a" "$sys/usr/lib/libz.a"
  cp "$src/zlib.h" "$out/zlib-build/zconf.h" "$sys/usr/include/"
fi

cmake -S "$here" -B "$out" -DCMAKE_TOOLCHAIN_FILE="$here/cmake/armhf-glibc228.cmake" \
      -DDCRT_SYSROOT="$sys"
cmake --build "$out" -j --target dcrt
# zig's libc++ carries DWARF; keep the symbol table for crash reports.
$ZIG objcopy --strip-debug "$out/dcrt" "$out/dcrt-glibc2.28"

# Refuse a binary that asks for more than glibc 2.28.
max=$(objdump -T "$out/dcrt-glibc2.28" | grep -o 'GLIBC_[0-9.]*' | sort -Vu | tail -1)
echo "dcrt-glibc2.28: highest symbol version $max"
case $max in
  GLIBC_2.[0-9]|GLIBC_2.1[0-9]|GLIBC_2.2[0-8]) ;;
  *) echo "needs $max, more than GLIBC_2.28" >&2; exit 1 ;;
esac
