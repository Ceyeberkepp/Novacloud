# NovaCloud original virtualization core

This is the original NovaCloud engine, separate from the old QEMU/KVM lab agent. No external hypervisor, kernel virtualization API or emulation library is used by this code. The initial C17 implementation is portable and can be tested as an unprivileged Linux process; Rust can be introduced for later memory-safe components and host orchestration.

## Build and test

```sh
make -C native-vmm
make -C native-vmm test
./native-vmm/nova-vmm disk-image.bin 100000
```

The input is a sector-aligned raw image of 512 bytes to 16 MiB, with a boot signature 55 AA in the first sector. The loader places the first sector at 0000:7C00. A limited firmware INT 13h service allows read-only CHS sector reads from this in-memory image. No general BIOS or interrupt controller is simulated. Tests exercise register operations, arithmetic flags, conditional branches, call/return, 20-bit segmented memory, memory isolation, bounded execution, invalid opcodes and restricted I/O. Guest output is captured through synthetic port E9 only; no guest instruction performs host I/O. This is a CPU interpreter prototype, not a general-purpose VM manager or a security-certified sandbox. No Linux or Windows boot is claimed.

## Architecture and next milestones

1. Original x86 instruction decoder, real/protected/long modes, paging/MMU, interrupt controller and exception delivery.
2. Original guest address-space isolation, virtual timers, PCI, virtual disk and network devices; VirtIO-compatible interfaces implemented by NovaCloud (standard guest drivers may be used).
3. Firmware/boot, block storage, device discovery, display framebuffer and authenticated console; validate a minimal Linux guest before attempting Windows.
4. VM lifecycle, resource limits, snapshots and backups, multi-tenant isolation and production readiness.
5. Optional hardware-assisted native engine using direct Intel VMX / AMD SVM on dedicated physical hosts with a NovaCloud-owned kernel/hypervisor. This is a separate privileged development effort; ordinary Linux userspace in a LightNAS container cannot directly execute those privileged instructions. Do not add QEMU/KVM as dependencies.

The legacy local-lab QEMU agent is not the original engine and is not installed by default. Never erase pre-existing VM disks or modify the host network during migration.

### Real-mode instruction expansion

The original decoder now implements 16-bit ModR/M effective addresses (including BP/SS selection and signed displacement), segment register moves and a single segment override, direct memory loads/stores, LEA, register/memory arithmetic and XOR, INC/DEC preserving carry, LODS/STOS, direction flags and LOOP. Tests cover actual guest instructions and address isolation. This is still a limited real-mode prototype; no general BIOS interrupts, protected mode, long mode, paging or operating-system boot yet.

The initial read-only disk device exposes firmware INT 13h reset and CHS reads for drive 0x80, with 16 heads and 63 sectors per track. Transfers are checked against image length and 64 KiB boundaries; writes fail. The test includes a two-stage boot program which loads sector two into guest RAM and executes it. This is not full OS boot or a production storage engine.
