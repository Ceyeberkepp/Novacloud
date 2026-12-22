from dataclasses import dataclass
import re
import unittest

@dataclass(frozen=True)
class Volume:
    tenant: str
    name: str
    size_mib: int
    def __post_init__(self):
        for value in (self.tenant,self.name):
            if not isinstance(value,str) or not re.fullmatch(r"[a-z0-9][a-z0-9-]{0,62}",value):
                raise ValueError("invalid volume identifier")
        if type(self.size_mib) is not int or not 1 <= self.size_mib <= 16777216:
            raise ValueError("invalid volume capacity")
    @property
    def storage_key(self):
        return self.tenant + "/" + self.name

class Tests(unittest.TestCase):
    def test_key(self):
        self.assertEqual(Volume("tenant-a","disk-1",1024).storage_key,"tenant-a/disk-1")
    def test_invalid(self):
        for name in ("../disk","/disk","", "UPPER"):
            with self.assertRaises(ValueError): Volume("tenant",name,10)
        with self.assertRaises(ValueError): Volume("tenant","disk",0)
if __name__ == "__main__": unittest.main()
