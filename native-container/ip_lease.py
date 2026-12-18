from ipaddress import IPv4Network, IPv4Address
import unittest

def next_address(cidr, allocated, gateway):
    net=IPv4Network(cidr,strict=True)
    if net.prefixlen>30:
        raise ValueError("subnet too small")
    gw=IPv4Address(gateway)
    lo,hi=int(net.network_address)+1,int(net.broadcast_address)-1
    occupied={int(IPv4Address(a)) for a in allocated}|{int(gw)}
    if any(not lo<=a<=hi for a in occupied):
        raise ValueError("reserved address outside usable range")
    candidate=lo
    for address in sorted(occupied):
        if address>candidate: break
        if address==candidate: candidate+=1
    return str(IPv4Address(candidate)) if candidate<=hi else None

class Tests(unittest.TestCase):
    def test_allocate(self):
        self.assertEqual(next_address("10.0.0.0/29",["10.0.0.2"],"10.0.0.1"),"10.0.0.3")
    def test_full(self):
        self.assertIsNone(next_address("10.0.0.0/30",["10.0.0.2"],"10.0.0.1"))
    def test_invalid(self):
        with self.assertRaises(ValueError): next_address("10.0.0.0/24",["10.1.0.2"],"10.0.0.1")
if __name__ == "__main__": unittest.main()
