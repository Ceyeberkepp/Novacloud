"""Pure placement policy; reservations must be committed by a controller."""
from dataclasses import dataclass
import unittest

@dataclass(frozen=True)
class Capacity:
    node: str
    cpu_millis: int
    memory_mib: int
    storage_mib: int
    enabled: bool = True

def choose_node(nodes, cpu_millis, memory_mib, storage_mib):
    request = (cpu_millis, memory_mib, storage_mib)
    if any(type(v) is not int or v <= 0 for v in request):
        raise ValueError("resource requests must be positive integers")
    candidates = []
    seen = set()
    for node in nodes:
        if not node.node or node.node in seen:
            raise ValueError("invalid or duplicate node")
        seen.add(node.node)
        free = (node.cpu_millis, node.memory_mib, node.storage_mib)
        if any(type(v) is not int or v < 0 for v in free):
            raise ValueError("invalid capacity")
        if node.enabled and all(a >= b for a,b in zip(free,request)):
            candidates.append(node)
    # Prefer best memory fit, then CPU and storage, with a stable tie-break.
    return min(candidates, key=lambda n: (n.memory_mib-memory_mib,
        n.cpu_millis-cpu_millis,n.storage_mib-storage_mib,n.node), default=None)

class PlacementTests(unittest.TestCase):
    def test_fit(self):
        a=Capacity("a",2000,4096,1000)
        b=Capacity("b",1000,1024,1000)
        self.assertEqual(choose_node([a,b],500,512,100),b)
        self.assertIsNone(choose_node([a,b],3000,512,100))
    def test_disabled(self):
        self.assertIsNone(choose_node([Capacity("a",1000,1024,1000,False)],1,1,1))
    def test_invalid(self):
        with self.assertRaises(ValueError):
            choose_node([],0,1,1)
        with self.assertRaises(ValueError):
            choose_node([Capacity("a",1,1,1),Capacity("a",1,1,1)],1,1,1)

if __name__ == "__main__":
    unittest.main()
