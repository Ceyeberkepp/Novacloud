"""End-to-end tests for the parent-owned native VMM console protocol."""
import pathlib
import select
import subprocess
import tempfile
import unittest

BINARY = pathlib.Path(__file__).resolve().with_name("nova-vmm")


class ConsoleTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.disk = pathlib.Path(self.tmp.name) / "boot.raw"
        boot = bytearray(512)
        boot[:5] = bytes([0xB0, ord("N"), 0xE6, 0xE9, 0xF4])
        boot[510:] = b"\x55\xaa"
        self.disk.write_bytes(boot)

    def run_console(self, commands, mode="--console", disk=None):
        return subprocess.run([str(BINARY), mode, str(disk or self.disk)],
                              input=commands, capture_output=True, timeout=5)

    def test_boot_and_bounded_protocol(self):
        proc = self.run_console(b"disk-info\nrun 1\nrun 10\ndrain\ndrain\nrun 0\nrun 10000001\n" +
                                b"x"*128 + b"\nquit\n")
        self.assertEqual(proc.returncode, 0, proc.stderr)
        lines = proc.stdout.splitlines()
        self.assertEqual(lines[0], b"NOVA-CONSOLE 1")
        self.assertEqual(lines[1], b"DISK 1 ro")
        self.assertRegex(lines[2], rb"^STATE \d+ 1 [0-9a-f]{4}:[0-9a-f]{4} [0-9a-f]{2}$")
        self.assertRegex(lines[3], rb"^STATE \d+ 3 [0-9a-f]{4}:[0-9a-f]{4} [0-9a-f]{2}$")
        self.assertEqual(lines[4:],
                         [b"OUTPUT 1 4e",b"OUTPUT 0 ",b"ERROR command",
                          b"ERROR command",b"ERROR command-length",b"OK quit"])

    def test_disk_rejects_symlinks_and_invalid_signature(self):
        link = self.disk.with_name("symlink.raw")
        link.symlink_to(self.disk)
        self.assertNotEqual(self.run_console(b"quit\n",disk=link).returncode,0)
        invalid = self.disk.with_name("invalid.raw")
        invalid.write_bytes(bytes(512))
        self.assertNotEqual(self.run_console(b"quit\n",disk=invalid).returncode,0)

    def test_exclusive_persistent_disk(self):
        with subprocess.Popen([str(BINARY),"--console-persistent",str(self.disk)],
                              stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE) as owner:
            try:
                ready, _, _ = select.select([owner.stdout],[],[],5)
                self.assertTrue(ready,"console handshake timed out")
                self.assertEqual(owner.stdout.readline(),b"NOVA-CONSOLE 1\n")
                other = self.run_console(b"quit\n",mode="--console-persistent")
                self.assertNotEqual(other.returncode,0)
                self.assertIn(b"exclusive private disk",other.stderr)
                shared = self.run_console(b"quit\n")
                self.assertNotEqual(shared.returncode,0)
                out, err = owner.communicate(b"disk-info\ndisk-flush\nquit\n",timeout=5)
                self.assertEqual(owner.returncode,0,err)
                self.assertEqual(out.splitlines(),[b"DISK 1 rw",b"OK disk-flush",b"OK quit"])
            finally:
                if owner.poll() is None:
                    owner.kill()
                    owner.wait(timeout=5)
        self.assertEqual(self.run_console(b"quit\n",mode="--console-persistent").returncode,0)


if __name__ == "__main__":
    unittest.main()
