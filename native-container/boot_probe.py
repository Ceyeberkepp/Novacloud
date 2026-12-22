"""Bounded, read-only execution of a trusted native VMM boot image.

This is a diagnostic, not a persistent VM, guest isolation boundary or
scheduler lifecycle acknowledgment. Binary/image paths must be supplied by
the trusted local administrator; never expose them as tenant API parameters.
"""
from dataclasses import dataclass
from pathlib import Path
import re
import subprocess

_STATE = re.compile(rb"STATE ([0-5]) (0|[1-9][0-9]{0,7}) ([0-9a-f]{4}):([0-9a-f]{4}) ([0-9a-f]{2})")
_OUTPUT = re.compile(rb"OUTPUT (0|[1-9][0-9]{0,3}) ([0-9a-f]*)")
_RESULTS = ("halted", "budget", "unsupported", "io_fault", "output_full", "wait_input")


class ProbeError(RuntimeError):
    pass


@dataclass(frozen=True)
class BootResult:
    state: str
    instructions: int
    cs: int
    ip: int
    fault_opcode: int
    output: bytes


def parse_report(raw: bytes, budget: int) -> BootResult:
    if len(raw)>8500 or not raw.endswith(b"\n"):
        raise ProbeError("invalid native console report size")
    lines=raw.split(b"\n")
    if len(lines)!=5 or lines[0]!=b"NOVA-CONSOLE 1" or lines[3]!=b"OK quit":
        raise ProbeError("invalid native console protocol")
    state=_STATE.fullmatch(lines[1])
    output=_OUTPUT.fullmatch(lines[2])
    if state is None or output is None:
        raise ProbeError("malformed native report")
    result,steps,cs,ip,fault=state.groups()
    count=int(output[1])
    if int(steps)>budget or count>4096 or len(output[2])!=2*count:
        raise ProbeError("native report exceeds bounds")
    return BootResult(_RESULTS[int(result)],int(steps),int(cs,16),int(ip,16),
                      int(fault,16),bytes.fromhex(output[2].decode("ascii")))


def probe(binary, image, budget=100000, timeout=5):
    if type(budget) is not int or not 1<=budget<=10000000:
        raise ValueError("invalid instruction budget")
    if type(timeout) not in (int,float) or not 0<timeout<=30:
        raise ValueError("invalid probe timeout")
    executable=Path(binary)
    disk=Path(image)
    if not executable.is_absolute() or not disk.is_absolute():
        raise ValueError("trusted absolute paths required")
    commands=f"run {budget}\ndrain\nquit\n".encode("ascii")
    try:
        process=subprocess.run([str(executable),"--console",str(disk)],
                               input=commands,capture_output=True,timeout=timeout,
                               cwd=executable.parent,env={"PATH":"/usr/bin:/bin","LANG":"C"})
    except (OSError,subprocess.TimeoutExpired) as exc:
        raise ProbeError("native probe could not complete") from exc
    if process.returncode!=0:
        raise ProbeError("native process rejected the boot image or failed")
    return parse_report(process.stdout,budget)
