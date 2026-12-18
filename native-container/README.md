# NovaCloud original container runtime

An initial from-scratch Linux x86-64 container launcher, separate from the original VM engine in native-vmm. It calls the Linux kernel directly and does not use Docker, LXC, containerd, runc, Podman or another runtime. It is not yet a production container platform.

Run as a regular non-root user. The root filesystem must be a dedicated directory owned by that user, with an explicit .nova-rootfs marker; do not point it at your host filesystem or a directory concurrently modified by an untrusted process. The first implementation is intentionally constrained to a single static guest process with read-only rootfs, no guest network, inherited stdio only, no host device/proc mounts, bounded CPU/memory/file output/FDs and ten-second wall time. Requires Linux user/mount/PID/network/UTS/IPC namespaces, pivot_root, close_range, capability controls and seccomp; failure aborts rather than running on the host. No privileged service, host networking or disk formatting is required.

Build `make -C native-container`; exercise `make -C native-container test` on a Linux development host permitting unprivileged namespaces and private mounts. The smoke guest verifies PID 1, UID/GID mapping, absence of host proc mount, read-only rootfs and forbidden network/process/namespace operations. This is not a certified security boundary; arbitrary untrusted tenant workloads must not be enabled before deeper review and isolation tests.

Next: delegated cgroup v2 limits, persistent volume and image layer management, additional policy-reviewed syscall profiles, supervised multi-process workloads, rootfs validation against race conditions, network fabric, lifecycle service, API and integration with the existing dashboard. All NovaCloud core implementation stays independent of third-party container runtimes.

### Native resource controls

The launcher accepts explicit per-process limits before the rootfs path: `--memory-mib 16..4096`, `--cpu-seconds 1..3600`, `--wall-seconds 1..86400`, `--file-mib 1..1024`, and `--fds 3..1024`. Defaults remain 128 MiB address space, 3 CPU seconds, 10 wall seconds, 1 MiB maximum file size and 32 open descriptors. Existing host hard limits cannot be raised. Example: `./nova-container --memory-mib 256 --cpu-seconds 30 --wall-seconds 60 /private/rootfs /app`. These are process rlimits and a supervisor timeout, not delegated cgroup aggregate accounting; the isolation and single-process restrictions remain unchanged. Only a trusted deployment controller should select resource values.

### Bounded ephemeral scratch storage

Use `--tmp-mib 0..64` (default 0) to provide private writable temporary storage while retaining the read-only root filesystem. Requires a real /tmp directory inside the rootfs; symlinks are rejected. The runtime mounts a private non-executable, no-device, no-setuid tmpfs with a 4096-inode ceiling. Created files disappear at shutdown and do not modify the underlying rootfs.

```sh
./native-container --memory-mib 64 --cpu-seconds 2 --wall-seconds 15 --tmp-mib 8 /path/to/dedicated/rootfs /guest
```

A supervisor-lifetime pipe closes the race between fork and setting the parent-death signal; it is closed before exec. The smoke test covers temporary file operations and exhaustion, no underlying rootfs changes, wall timeout exit code 124, and refusal of symlink mountpoints. The operator must exclusively control the dedicated rootfs and inherited stdio. This remains a single-process prototype rather than a production tenant boundary.

### Scratch capacity and workload accounting

The private tmpfs exposes filesystem capacity through statfs/fstatfs. Its configured size is a ceiling, not a reservation. The supervisor emits `nova-usage` on stderr with user_us, system_us, peak_rss_kib, timed_out and elapsed_us. These are per-process measurements, not tenant billing or cgroup aggregate usage. Persistent volumes remain unimplemented. The `--hostname` option accepts a lowercase DNS label of 1–63 characters, without leading or trailing hyphens.

The optional `--tmp-inodes 16..4096` sets a private tmpfs inode ceiling (default 4096). Guest creation uses a deterministic private umask of 0077. Neither limits nor parser establish a production-grade tenant boundary.
