#!/bin/sh
set -eu
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT HUP INT TERM
cp ./test-guest "$root/guest"
: > "$root/.nova-rootfs"
chmod 0600 "$root/.nova-rootfs"
# Validate marker and root ownership policy before namespace setup.
mv "$root/.nova-rootfs" "$root/marker.saved"
if ./nova-container "$root" /guest; then echo "FAIL: missing marker accepted"; exit 1; fi
ln -s marker.saved "$root/.nova-rootfs"
if ./nova-container "$root" /guest; then echo "FAIL: symlink marker accepted"; exit 1; fi
rm "$root/.nova-rootfs"
mv "$root/marker.saved" "$root/.nova-rootfs"
chmod 0666 "$root/.nova-rootfs"
if ./nova-container "$root" /guest; then echo "FAIL: writable marker accepted"; exit 1; fi
chmod 0600 "$root/.nova-rootfs"
chmod 0777 "$root"
if ./nova-container "$root" /guest; then echo "FAIL: writable root accepted"; exit 1; fi
chmod 0700 "$root"
if ./nova-container / /bin/true; then echo "FAIL: host root accepted"; exit 1; fi
if ./nova-container "$root" relative; then echo "FAIL: relative guest path accepted"; exit 1; fi
if ./nova-container --memory-mib 42949672960 "$root" /guest; then echo "FAIL: invalid memory accepted"; exit 1; fi
if ./nova-container --wall-seconds 0 "$root" /guest; then echo "FAIL: invalid time accepted"; exit 1; fi
./nova-container "$root" /guest 9<"$root/.nova-rootfs" 2>"$root/usage.log"
grep -Eq '^nova-usage user_us=[0-9]+ system_us=[0-9]+ peak_rss_kib=[0-9]+ timed_out=0 elapsed_us=[0-9]+$' "$root/usage.log"
./nova-container --memory-mib 64 --cpu-seconds 2 --wall-seconds 5 --file-mib 2 --fds 16 "$root" /guest custom
test ! -e "$root/host-write"
./nova-container --hostname nova-worker-01 "$root" /guest named
for invalid in "" "-bad" "bad-" "bad.name" "BAD"; do
    status=0
    ./nova-container --hostname "$invalid" "$root" /guest || status=$?
    test "$status" -eq 2
done

mkdir "$root/tmp"
./nova-container --tmp-mib 1 --tmp-inodes 32 "$root" /guest inodes
status=0
./nova-container --tmp-inodes 15 "$root" /guest || status=$?
test "$status" -eq 2
./nova-container --memory-mib 64 --cpu-seconds 2 --wall-seconds 5 --tmp-mib 1 "$root" /guest scratch
test -z "$(ls -A "$root/tmp")"
set +e
./nova-container --wall-seconds 1 "$root" /guest timeout 2>"$root/usage.log"
status=$?
set -e
test "$status" -eq 124
grep -Eq '^nova-usage user_us=[0-9]+ system_us=[0-9]+ peak_rss_kib=[0-9]+ timed_out=1 elapsed_us=[0-9]+$' "$root/usage.log"
if ./nova-container --memory-mib 4097 "$root" /guest; then echo "FAIL: invalid memory accepted"; exit 1; fi
if ./nova-container --tmp-mib 65 "$root" /guest; then echo "FAIL: invalid tmp limit accepted"; exit 1; fi
rmdir "$root/tmp"
ln -s / "$root/tmp"
if ./nova-container --tmp-mib 1 "$root" /guest; then echo "FAIL: symlink tmp accepted"; exit 1; fi
if command -v python3 >/dev/null 2>&1; then
    python3 - "$root" <<'PY'
import signal, subprocess, sys
signal.pthread_sigmask(signal.SIG_BLOCK, {signal.SIGALRM})
def inherited_dispositions():
    signal.signal(signal.SIGCHLD, signal.SIG_IGN)
p = subprocess.run(["./nova-container", "--wall-seconds", "1", sys.argv[1], "/guest", "timeout"], timeout=8, preexec_fn=inherited_dispositions)
assert p.returncode == 124, p.returncode
PY
fi
# Timeout accounting must reflect at least half a second of elapsed time.
awk '/^nova-usage / {for(i=1;i<=NF;i++) if($i ~ /^elapsed_us=/){split($i,a,"="); if(a[2]>=500000) ok=1}} END {exit !ok}' "$root/usage.log"
echo "PASS: resource limits, bounded private temporary storage, timeout and mountpoint validation."
