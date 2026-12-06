#!/bin/sh
set -eu
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT HUP INT TERM
cp ./test-guest "$root/guest"
: > "$root/.nova-rootfs"
chmod 0600 "$root/.nova-rootfs"
if ./nova-container / /bin/true; then echo "FAIL: host root accepted"; exit 1; fi
if ./nova-container "$root" relative; then echo "FAIL: relative guest path accepted"; exit 1; fi
./nova-container "$root" /guest 9<"$root/.nova-rootfs"
test ! -e "$root/host-write"
