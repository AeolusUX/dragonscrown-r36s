#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Builds the release zip: the runtime, launcher, licences and setup
# notes only. It never takes game files; it stops if anything outside the
# allowlist ends up in the package.
# Usage: tools/make_release.sh <armhf dcrt> <out.zip> [dcrt-glibc2.28] [encoder encoder-license]
# The optional third file is the glibc 2.28 build the launcher falls back to
# when dcrt needs a newer glibc than the system has (tools/build_glibc228.sh).
# DCGL_DIR, when set, is a tools/dcgl/build.sh output to ship in dcgl/.
# LIB32_DIR, when set, is a tools/collect_lib32.sh output to ship in lib32/.
set -eu
dcrt=$1
out=$(realpath -m "$2")
old=${3:-}
encoder=${4:-}
encoder_license=${5:-}
here=$(cd "$(dirname "$0")/.." && pwd)
pkg=$here/packaging/dragonscrown
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
file "$dcrt" | grep -q 'ELF 32-bit LSB.*ARM' || { echo "not an armhf binary: $dcrt" >&2; exit 1; }
cp "$pkg/Dragons Crown.sh" "$tmp/"
cp -r "$pkg/dragonscrown" "$tmp/dragonscrown"
cp "$dcrt" "$tmp/dragonscrown/dcrt"
cp "$pkg/README.md" "$pkg/port.json" "$pkg/gameinfo.xml" "$tmp/dragonscrown/"
chmod +x "$tmp/Dragons Crown.sh" "$tmp/dragonscrown/dcrt"
if [ -n "$old" ]; then
  file "$old" | grep -q 'ELF 32-bit LSB.*ARM' || { echo "not an armhf binary: $old" >&2; exit 1; }
  cp "$old" "$tmp/dragonscrown/dcrt-glibc2.28"
  chmod +x "$tmp/dragonscrown/dcrt-glibc2.28"
fi
if [ -n "$encoder" ]; then
  file "$encoder" | grep -q 'ELF 32-bit LSB.*ARM' || { echo "not an armhf encoder: $encoder" >&2; exit 1; }
  cp "$encoder" "$tmp/dragonscrown/dcrt-etc2-build"
  cp "$encoder_license" "$tmp/dragonscrown/licenses/LICENSE.etc2comp.txt"
  cp "$here/third_party/etcpak/LICENSE.txt" "$tmp/dragonscrown/licenses/LICENSE.etcpak.txt"
  chmod +x "$tmp/dragonscrown/dcrt-etc2-build"
fi
if [ -n "${DCGL_DIR:-}" ]; then
  file "$DCGL_DIR/dcgl-server" | grep -q 'ELF 64-bit LSB.*aarch64' || { echo "not an aarch64 dcgl-server" >&2; exit 1; }
  file "$DCGL_DIR/libSDL2-2.0.so.0" | grep -q 'ELF 32-bit LSB.*ARM' || { echo "not an armhf dcgl client" >&2; exit 1; }
  mkdir -p "$tmp/dragonscrown/dcgl"
  cp "$DCGL_DIR/dcgl-server" "$DCGL_DIR/libSDL2-2.0.so.0" "$tmp/dragonscrown/dcgl/"
  chmod +x "$tmp/dragonscrown/dcgl/dcgl-server"
fi
if [ -n "${LIB32_DIR:-}" ]; then
  file "$LIB32_DIR/ld-linux-armhf.so.3" | grep -q 'ELF 32-bit LSB.*ARM' || { echo "not an armhf loader" >&2; exit 1; }
  mkdir -p "$tmp/dragonscrown/lib32"
  cp "$LIB32_DIR"/*.so* "$tmp/dragonscrown/lib32/"
  cp "$LIB32_DIR"/licenses/LICENSE.*.txt "$tmp/dragonscrown/licenses/"
  chmod +x "$tmp/dragonscrown/lib32/ld-linux-armhf.so.3"
fi
# Everything allowed in the package.
bad=$(cd "$tmp" && find . -type f | grep -v -E '^\./(Dragons Crown\.sh|dragonscrown/(dcrt|dcrt-glibc2\.28|dcrt-etc2-build|dcgl/dcgl-server|dcgl/libSDL2-2\.0\.so\.0|lib32/[a-z0-9_+-]+\.so[.0-9]*|lib32/ld-linux-armhf\.so\.3|README\.md|port\.json|gameinfo\.xml|cover\.png|screenshot\.png|gamedata/README\.txt|licenses/LICENSE\.[a-z0-9-]+\.txt))$' || true)
if [ -n "$bad" ]; then
  echo "refusing to package unexpected files:" >&2
  echo "$bad" >&2
  exit 1
fi
rm -f "$out"
(cd "$tmp" && zip -qr -X "$out" "Dragons Crown.sh" dragonscrown)
unzip -l "$out"
