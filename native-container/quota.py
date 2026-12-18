"""Pure quota admission policy. Caller must atomically reserve usage."""
from dataclasses import dataclass
import unittest

@dataclass(frozen=True)
class Resources:
    cpu_millis: int
    memory_mib: int
    storage_mib: int
    workloads: int
    def values(self):
        return (self.cpu_millis,self.memory_mib,self.storage_mib,self.workloads)

def admit(limit: Resources, used: Resources, requested: Resources):
    for group in (limit,used,requested):
        if any(type(n) is not int or n < 0 for n in group.values()):
            raise ValueError("invalid resource quantity")
    if requested.workloads < 1:
        raise ValueError("workload count required")
    names = ("cpu_millis","memory_mib","storage_mib","workloads")
    return tuple(name for name,l,u,r in zip(names,limit.values(),used.values(),requested.values()) if u+r>l)

class Tests(unittest.TestCase):
    def test_fit(self):
        self.assertEqual(admit(Resources(2000,4096,100,2),Resources(1000,2048,50,1),Resources(1000,2048,50,1)),())
    def test_reject(self):
        self.assertEqual(admit(Resources(1000,1024,100,1),Resources(1000,512,0,1),Resources(1,512,10,1)),("cpu_millis","workloads"))
    def test_invalid(self):
        with self.assertRaises(ValueError):
            admit(Resources(1,1,1,1),Resources(-1,0,0,0),Resources(1,1,1,1))

if __name__ == "__main__":
    unittest.main()
