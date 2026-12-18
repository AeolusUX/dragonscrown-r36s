#!/bin/sh
# Builds the synthetic executable and checks the reader (and the loader when
# dcrt was built). Uses qemu-arm automatically when not on an ARM host.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
build=${BUILD_DIR:-build}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
python3 "$here/make_synthetic.py" "$tmp/syn"
for f in "$tmp/syn.elf" "$tmp/syn.self" "$tmp/syn.rel.self"; do
  out=$("$build/vita-inspect" "$f")
  echo "$out" | grep -q "module=DcSynthetic" || { echo "FAIL module name ($f)"; exit 1; }
  echo "$out" | grep -q "library SceDcTest nid=DC7E5700 functions=2" || { echo "FAIL imports ($f)"; exit 1; }
done
echo "$out" | grep -q "applied relocations=2" || { echo "FAIL executable relocations"; exit 1; }
if [ -x "$build/dcrt" ]; then
  runner=""
  case "$(uname -m)" in arm*|aarch64) ;; *) runner="qemu-arm -L /usr/arm-linux-gnueabihf" ;; esac
  out=$(DCRT_SELFTEST=1 $runner "$build/dcrt" --run "$tmp/syn.self" 2>&1)
  echo "$out"
  echo "$out" | grep -q "imports bound=1 stubbed=1, variables bound=1 missing=0" || { echo "FAIL binding"; exit 1; }
  echo "$out" | grep -q "unimplemented SceDcTest::? (22222222) r0=0x5" || { echo "FAIL stub log"; exit 1; }
  echo "$out" | grep -q "module_start returned 221" || { echo "FAIL return value"; exit 1; }
  out=$(DCRT_SELFTEST=1 DCRT_TRACE_HLE=1 $runner "$build/dcrt" --run "$tmp/syn.self" 2>&1)
  echo "$out" | grep -q "call SceDcTest::? r0=0x7" || { echo "FAIL trace log"; exit 1; }
  echo "$out" | grep -q "module_start returned 221" || { echo "FAIL traced return value"; exit 1; }
  out=$(DCRT_SELFTEST=1 $runner "$build/dcrt" --run "$tmp/syn.rel.self" 2>&1)
  echo "$out" | grep -q "module_start returned 221" || { echo "FAIL relocated return value"; exit 1; }
fi
echo "PASS"
