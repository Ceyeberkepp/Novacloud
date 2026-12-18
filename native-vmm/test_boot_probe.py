import hashlib
import pathlib
import sys
import tempfile
import unittest

ROOT=pathlib.Path(__file__).resolve().parent
sys.path.insert(0,str(ROOT.parent/"native-container"))
from boot_probe import probe, parse_report, ProbeError


class BootProbeTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.image=pathlib.Path(self.tmp.name)/"boot.raw"

    def image_with(self,code):
        image=bytearray(512)
        image[:len(code)]=code
        image[510:]=b"\x55\xaa"
        self.image.write_bytes(image)
        return hashlib.sha256(image).digest()

    def test_actual_halt_and_read_only_image(self):
        before=self.image_with(b"\xb0N\xe6\xe9\xf4")
        result=probe(ROOT/"nova-vmm",self.image,20)
        self.assertEqual((result.state,result.instructions,result.output),("halted",3,b"N"))
        self.assertEqual(hashlib.sha256(self.image.read_bytes()).digest(),before)

    def test_budget_and_unsupported(self):
        self.image_with(b"\xeb\xfe")
        result=probe(ROOT/"nova-vmm",self.image,100)
        self.assertEqual((result.state,result.instructions),("budget",100))
        self.image_with(b"\x0f\x01")
        self.assertEqual(probe(ROOT/"nova-vmm",self.image,20).state,"unsupported")

    def test_rejections(self):
        self.image.write_bytes(bytes(512))
        with self.assertRaises(ProbeError):
            probe(ROOT/"nova-vmm",self.image)
        with self.assertRaises(ValueError):
            probe(ROOT/"nova-vmm",self.image,0)
        for bad in (b"",b"NOVA-CONSOLE 1\nSTATE 0 99 0000:7c00 00\nOUTPUT 0 \nOK quit\n",
                    b"NOVA-CONSOLE 1\nSTATE 0 1 0000:7c00 00\nOUTPUT 2 aa\nOK quit\n"):
            with self.assertRaises(ProbeError):
                parse_report(bad,5)


if __name__=="__main__":
    unittest.main()
