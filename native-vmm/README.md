# NovaCloud original virtualization core

This is the original NovaCloud engine, separate from the old QEMU/KVM lab agent. No external hypervisor, kernel virtualization API or emulation library is used by this code. The initial C17 implementation is portable and can be tested as an unprivileged Linux process; Rust can be introduced for later memory-safe components and host orchestration.

## Build and test

```sh
make -C native-vmm
make -C native-vmm test
./native-vmm/nova-vmm disk-image.bin 100000
```

The input is a raw disk image (read-only by default), 512 bytes through 16 MiB, sector aligned, with signature 55 AA in the first sector. The loader places the first sector at 0000:7C00 and initializes DL to 80h. A minimal synthetic BIOS exposes disk reads and teletype output, not a full PC firmware. Tests exercise register operations, arithmetic flags, conditional branches, call/return, 20-bit segmented memory, memory isolation, bounded execution, invalid opcodes and restricted I/O. Guest debug output uses synthetic port E9; BIOS video and keyboard use private virtual device state; no guest instruction performs host I/O. This is a CPU interpreter prototype, not a general-purpose VM manager or a security-certified sandbox. No Linux or Windows boot is claimed.

## Architecture and next milestones

1. Original x86 instruction decoder, real/protected/long modes, paging/MMU, interrupt controller and exception delivery.
2. Original guest address-space isolation, virtual timers, PCI, virtual disk and network devices; VirtIO-compatible interfaces implemented by NovaCloud (standard guest drivers may be used).
3. Firmware/boot, block storage, device discovery, display framebuffer and authenticated console; validate a minimal Linux guest before attempting Windows.
4. VM lifecycle, resource limits, snapshots and backups, multi-tenant isolation and production readiness.
5. Optional hardware-assisted native engine using direct Intel VMX / AMD SVM on dedicated physical hosts with a NovaCloud-owned kernel/hypervisor. This is a separate privileged development effort; ordinary containerized Linux userspace cannot directly execute those privileged instructions. Do not add QEMU/KVM as dependencies.

The legacy local-lab QEMU agent is not the original engine and is not installed by default. Never erase pre-existing VM disks or modify the host network during migration.

### Real-mode instruction expansion

The original decoder now implements 16-bit ModR/M effective addresses (including BP/SS selection and signed displacement), segment register moves and a single segment override, direct memory loads/stores, LEA, register/memory arithmetic and XOR, INC/DEC preserving carry, LODS/STOS, direction flags and LOOP. Tests cover actual guest instructions and address isolation. This is still a limited real-mode prototype; no full BIOS interrupt subsystem, protected mode, long mode, paging or operating-system boot yet.


### Original virtual disk and boot services

The interpreter can load a second-stage bootloader via synthetic BIOS INT 13h CHS reads and extended LBA reads (EDD detection and 16-byte address packets). The default image is caller-owned and immutable; the CLI loads a bounded raw image into memory. Guest reads are validated for drive, count, image bounds, segment and DMA boundaries before copying. Unsupported disk operations return carry set; writes require explicit writable mode. INT 10h teletype captures bounded output without accessing host devices. The CPU now supports all short conditional branches, far immediate jumps, carry/interrupt flag operations and PUSHF/POPF. Interrupt flags are stored but asynchronous interrupts are not delivered yet.

The essential smoke test executes real guest bytes in two sectors, verifying stage 1 loads stage 2 and stage 2 emits text. It also checks EDD addressing and rejected invalid disk accesses. This is not yet general BIOS/UEFI, ISO boot, durable on-disk persistence, Linux or Windows support.

### Native console device

The guest has an original 80×25 text display mapped to B800:0000 (two bytes per cell, glyph and color attribute). BIOS INT 10h implements mode 3 reset, cursor set/query, mode query and teletype, including wrapping and scrolling. A host adapter can copy the current cells and cursor through `nova_console_snapshot` and enqueue BIOS scan/ASCII words via `nova_console_key`. INT 16h reads or peeks at the bounded input queue; an empty blocking read returns `NOVA_WAIT_INPUT` with the guest IP restored so execution can safely resume. All operations use per-VM state; the host must serialize input/snapshot calls with execution. There are no host keyboard or display device accesses. This is the native text-console foundation, not yet a graphics adapter, remote console server, VNC protocol implementation or dynamic-resolution desktop.

### Local console worker protocol

Run `./native-vmm/nova-vmm --console disk-image.bin` to start a private local VM process controlled over stdin/stdout. The first line is `NOVA-CONSOLE 1`. Send one newline-terminated command at a time and consume one response before sending another:

| Command | Response |
|---|---|
| `run 1000` | `STATE result instructions CS:IP fault` (result 0 halted, 1 budget, 2 unsupported, 3 I/O fault, 4 output full, 5 waiting for input) |
| `key 0x1e41` | `OK key` or queue-full error (BIOS scan/ASCII word) |
| `screen` | `SCREEN row col hex` (4000 bytes encoded as 8000 hex characters) |
| `drain` | `OUTPUT count hex` (consume bounded guest output) |
| `quit` | `OK quit` and process exit |

Invalid and overlong commands are rejected. The controller must impose process, memory and time limits and own authenticated access; the worker does not listen on a network socket. It is a local transport for a future NovaCloud-branded graphics/remote console, not a remote desktop or VNC server.

### Private writable virtual disks

The engine now implements BIOS CHS and extended LBA writes to an explicitly opted-in, caller-owned private image (including EDD verify requests, which are inherently verified by the synchronous memory copy). All range and DMA checks occur before a transfer, with write protection enabled by default. Each modified sector is marked in a bounded per-VM bitmap. The host can inspect data and dirty sectors through the native API or run `nova-vmm --console-rw disk-image.bin` and use `disk-info`, `disk-dirty`, and `disk-sector <decimal LBA>`. Dirty bitmap bits are LSB-first within each byte, indexed by sector number. The worker reads the original file into private RAM and never writes it back implicitly. A supervising storage layer must persist changed sectors explicitly; data is lost at process exit otherwise. Existing read-only mode remains the default. No guest can supply a host path or access a host disk device through this interface.

### NovaCloud firmware branding

The original firmware exposes a NovaCloud-branded 80×25 startup frame through the local worker's `screen` command before the first guest instruction. The boot presentation is independent of guest RAM and does not replace or alter the guest operating system's own boot screen after execution begins. The browser asset is `public/novacloud-console-logo.svg`.

### Native browser console (real-mode prototype)

Build the worker with `make -C native-vmm`. Run NovaCloud as a non-root service account with `NOVA_NATIVE_IMAGE_DIR` set to an administrator-owned directory containing trusted raw boot images (.img, .raw, .bin), 512 bytes through 16 MiB, with a boot signature. Optionally set `NOVA_NATIVE_VMM` to the absolute compiled binary path. The existing Compute tab can create, start, stop, restart and delete native instance definitions (in-memory only). The server runs the guest independently of browser connections, with bounded worker requests, and exposes administrator-only text frames and keyboard events. The console is rendered directly with a browser canvas, not noVNC or a third-party VM engine. The NovaCloud logo remains in the toolbar and is shown prominently at each native firmware startup. After firmware hands off to the guest, the real guest display replaces the splash; no guest OS branding is modified. Fullscreen scales the native 80×25 display; full graphical modes, pointer input, graphics drivers, persistent VM inventory, and Linux/Windows support are separate unfinished work. Legacy lab console connections are not used by this UI.

### Original indexed graphics device

BIOS INT 10h supports text mode 03h and VGA-compatible linear mode 13h (320×200 indexed pixels). The guest writes video memory at A000:0000 or uses bounded BIOS pixel reads/writes. DAC ports 03C8h/03C9h select and update RGB palette entries, using 6-bit components, without host I/O. The default palette is an original deterministic 256-color palette; it is not a claim of complete VGA emulation. The worker `screen` response is either `SCREEN row col cells` or `GRAPHICS 320 200 palette pixels` (768 and 64000 bytes encoded as hex). The native browser renders both mode types and scales to fit without changing the guest mode. Unsupported modes and out-of-range pixel coordinates fail explicitly. Full VGA hardware, graphics-mode BIOS text, mouse and high-resolution guest devices remain unfinished.

### Native mouse input

The virtual machine now accepts normalized absolute pointer positions and a three-button bitmask via the worker's `pointer x y buttons` command. BIOS INT 33h exposes initialization, position/button queries, guest position changes and configurable horizontal/vertical bounds. Browser pointer events are converted to the active framebuffer’s coordinates, including letterboxing; input is authenticated and bounded. The guest must poll the mouse service or render its own cursor. BIOS cursor drawing, relative motion and hardware PS/2 interrupts are not implemented yet.

### Durable native disk mode

An operator can launch `nova-vmm --console-persistent /private/instance/disk.raw` to enable exclusive, host-backed writes to that one private regular file. The worker locks the file, validates the boot image, writes only dirty sectors using its pre-opened descriptor, and calls fsync before reporting each completed run slice. `disk-flush` explicitly flushes outstanding writes. Read-only and memory-only modes are unchanged. A failed writeback stops the worker; this is not a crash-atomic journaling filesystem or a snapshot system. Never point persistent mode at a shared template or host device.

### Persistent VM inventory and private disks

Set `NOVA_NATIVE_STATE_DIR` to an existing service-owned directory with mode 0700, separate from the administrator-managed image library. Native VM creation copies the selected template to an exclusive per-instance directory and stores durable metadata. A service restart restores stopped instances and their private disk files without needing the original template. Guest writes use the persistent worker mode; lifecycle stop/restart waits for the worker's quit acknowledgement. Delete requires the matching name and removes only that instance directory. No automatic start, multi-controller coordination, live RAM snapshots, crash-atomic multi-sector transactions or storage provisioning beyond the bounded image size yet. Without this setting, the previous ephemeral read-only prototype remains available.

### Offline disk snapshots

Persistent native VMs support up to eight named disk snapshots. Stop the VM before creation, restoration or deletion. Each snapshot stores the private raw disk and a SHA-256 digest alongside metadata; restoration verifies the digest and replaces the disk atomically. Snapshots survive service restart and are removed with their VM. This is disk-only, not a live RAM/device checkpoint, and assumes a single controller owns the state directory. The existing Snapshots tab and header button now invoke the authenticated native API rather than simulate operations.

### Native boot hardware discovery

The firmware now initializes the BIOS data area with conventional memory and display equipment information, and reports the virtual boot drive count. INT 11h and 12h return equipment and conventional memory; INT 15h AH=88h reports zero extended memory since the interpreter is still limited to a 20-bit address bus. INT 13h AH=48h supplies a bounded 26-byte extended drive parameter packet with virtual sector count, synthetic geometry and 512-byte sector size. No host memory or host disk information is exposed. E820, protected mode, and modern OS boot remain separate work.

### A20 capability boundary

The real-mode interpreter has a fixed 20-bit address model. BIOS INT 15h AX=2402 reports A20 disabled; AX=2403 reports no switching mechanisms; AX=2400 succeeds as an idempotent disable. AX=2401 fails explicitly. This is not protected-mode or extended-memory support.
