"""Pure IPv4 network planning. Does not configure host interfaces."""
from ipaddress import IPv4Network, IPv4Address
import unittest

def allocate_subnet(pool, prefix, occupied):
    pool = IPv4Network(pool, strict=True)
    if type(prefix) is not int or not pool.prefixlen <= prefix <= 30:
        raise ValueError("invalid subnet prefix")
    used = [IPv4Network(x, strict=True) for x in occupied]
    if any(not x.subnet_of(pool) for x in used):
        raise ValueError("occupied subnet outside pool")
    # Skip entire occupied ranges rather than scanning individual addresses.
    size = 1 << (32-prefix)
    cursor = int(pool.network_address)
    end = int(pool.broadcast_address)
    for net in sorted(used, key=lambda n: int(n.network_address)):
        lo, hi = int(net.network_address), int(net.broadcast_address)
        if hi < cursor:
            continue
        if cursor + size - 1 < lo:
            break
        cursor = ((hi + 1 + size - 1) // size) * size
    if cursor + size - 1 > end:
        return None
    return IPv4Network((IPv4Address(cursor), prefix))

class Tests(unittest.TestCase):
    def test_allocate(self):
        self.assertEqual(str(allocate_subnet("10.0.0.0/24",26,["10.0.0.0/25"])),"10.0.0.128/26")
    def test_exhausted(self):
        self.assertIsNone(allocate_subnet("10.0.0.0/24",26,["10.0.0.0/24"]))
    def test_invalid(self):
        with self.assertRaises(ValueError):
            allocate_subnet("10.0.0.0/24",26,["192.168.0.0/24"])

if __name__ == "__main__":
    unittest.main()
