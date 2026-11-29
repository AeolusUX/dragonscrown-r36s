#!/bin/sh
# Ad hoc matching between two network namespaces joined by a veth pair:
# one process hosts, the other finds it by broadcast, joins, and receives
# data. Needs root and iproute2; skipped otherwise. Host build only.
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
if [ "$(id -u)" != 0 ] || ! command -v ip >/dev/null; then echo "SKIP (needs root and ip)"; exit 0; fi
tmp=$(mktemp -d)
ns=dcadhoc$$
cleanup() { ip netns del ${ns}a 2>/dev/null || true; ip netns del ${ns}b 2>/dev/null || true; rm -rf "$tmp"; }
trap cleanup EXIT
${CC:-cc} -O1 -Wall -I"$here/src" -o "$tmp/pair" "$here/tests/adhoc_pair_test.c" "$here/src/hle_adhoc.c" -lpthread
ip netns add ${ns}a; ip netns add ${ns}b
ip link add ${ns}x type veth peer name ${ns}y
ip link set ${ns}x netns ${ns}a; ip link set ${ns}y netns ${ns}b
ip -n ${ns}a addr add 10.77.0.1/24 brd + dev ${ns}x; ip -n ${ns}b addr add 10.77.0.2/24 brd + dev ${ns}y
ip -n ${ns}a link set ${ns}x up; ip -n ${ns}b link set ${ns}y up
ip netns exec ${ns}a "$tmp/pair" host > "$tmp/host.log" 2>&1 & hp=$!
sleep 0.3
rc=0
ip netns exec ${ns}b "$tmp/pair" join > "$tmp/join.log" 2>&1 || rc=1
wait $hp || rc=1
if [ $rc != 0 ]; then cat "$tmp/host.log" "$tmp/join.log"; echo "FAIL"; exit 1; fi
grep "result" "$tmp/host.log" "$tmp/join.log"
echo "PASS"
