import unittest

def next_generation(current, expected):
    """Optimistic concurrency check; database CAS required by caller."""
    if any(type(x) is not int or not 0<=x<2**63 for x in (current,expected)):
        raise ValueError("invalid generation")
    if current!=expected:
        raise ValueError("stale workload generation")
    if current==2**63-1:
        raise OverflowError("generation exhausted")
    return current+1

class Tests(unittest.TestCase):
    def test_increment(self):
        self.assertEqual(next_generation(4,4),5)
    def test_stale(self):
        with self.assertRaises(ValueError): next_generation(5,4)
    def test_overflow(self):
        with self.assertRaises(OverflowError): next_generation(2**63-1,2**63-1)
if __name__ == "__main__": unittest.main()
