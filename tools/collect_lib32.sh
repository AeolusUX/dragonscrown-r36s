#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copies the 32-bit loader and the few libraries dcrt needs into one folder,
# for firmware that has no 32-bit system at all (Knulli on PowerVR devices
# such as the A133P). The launcher then starts dcrt through this loader, and
# dcgl passes graphics, input and sound to the firmware's 64-bit side.
# Takes them from a Debian or Ubuntu armhf multiarch install (the same one
# dcrt is built against), with each package's copyright file.
# Usage: tools/collect_lib32.sh <out dir>   (licences go to <out dir>/licenses)
set -eu
out=$(realpath -m "$1")
src=${LIB32_SRC:-/usr/lib/arm-linux-gnueabihf}
mkdir -p "$out/licenses"
# library  package (for its copyright file)
while read -r lib pkg; do
  [ -n "$lib" ] || continue
  if [ ! -e "$src/$lib" ]; then
    echo "missing $src/$lib" >&2
    exit 1
  fi
  cp -L "$src/$lib" "$out/$lib"
  doc=/usr/share/doc/$pkg/copyright
  [ -f "$doc" ] || doc=/usr/share/doc/$pkg:armhf/copyright
  if [ -f "$doc" ]; then
    cp "$doc" "$out/licenses/LICENSE.$(echo "$pkg" | tr . -).txt"
  else
    echo "no copyright file for $pkg" >&2
    exit 1
  fi
done <<'EOF'
ld-linux-armhf.so.3 libc6
libc.so.6 libc6
libm.so.6 libc6
libdl.so.2 libc6
libpthread.so.0 libc6
librt.so.1 libc6
libgcc_s.so.1 libgcc-s1
libz.so.1 zlib1g
libfreetype.so.6 libfreetype6
libpng16.so.16 libpng16-16t64
libbz2.so.1.0 libbz2-1.0
libbrotlidec.so.1 libbrotli1
libbrotlicommon.so.1 libbrotli1
EOF
chmod +x "$out/ld-linux-armhf.so.3"
ls -l "$out"
