#!/bin/sh
set -eu
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT HUP INT TERM
cp ./test-guest "$root/guest"
: > "$root/.nova-rootfs"
chmod 0600 "$root/.nova-rootfs"
if ./nova-container / /bin/true; then echo "FAIL: host root accepted"; exit 1; fi
if ./nova-container "$root" relative; then echo "FAIL: relative guest path accepted"; exit 1; fi
if ./nova-container --memory-mib 42949672960 "$root" /guest; then echo "FAIL: invalid memory accepted"; exit 1; fi
if ./nova-container --wall-seconds 0 "$root" /guest; then echo "FAIL: invalid time accepted"; exit 1; fi
./nova-container "$root" /guest 9<"$root/.nova-rootfs"
./nova-container --memory-mib 64 --cpu-seconds 2 --wall-seconds 5 --file-mib 2 --fds 16 "$root" /guest custom
test ! -e "$root/host-write"
