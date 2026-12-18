from ipaddress import IPv4Network, IPv4Address
import unittest

def lookup(routes, destination):
    address=IPv4Address(destination)
    entries={}
    for prefix, gateway in routes:
        net=IPv4Network(prefix,strict=True)
        hop=IPv4Address(gateway)
        if net in entries: raise ValueError("duplicate route")
        entries[net]=hop
    matches=[net for net in entries if address in net]
    if not matches: return None
    return str(entries[max(matches,key=lambda n:n.prefixlen)])

class Tests(unittest.TestCase):
    def test_longest(self):
        routes=[("0.0.0.0/0","192.0.2.1"),("10.0.0.0/8","192.0.2.2"),("10.1.0.0/16","192.0.2.3")]
        self.assertEqual(lookup(routes,"10.1.2.3"),"192.0.2.3")
        self.assertEqual(lookup(routes,"8.8.8.8"),"192.0.2.1")
        self.assertIsNone(lookup([],"10.1.2.3"))
    def test_duplicates(self):
        with self.assertRaises(ValueError): lookup([("10.0.0.0/8","192.0.2.1")]*2,"10.1.1.1")
if __name__=="__main__": unittest.main()
