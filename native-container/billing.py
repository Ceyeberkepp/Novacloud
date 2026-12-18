"""Integer microcurrency calculation; no payment processing."""
import unittest

def charge(units, rate_micros, unit_scale):
    if any(type(x) is not int or x<0 for x in (units,rate_micros,unit_scale)) or unit_scale==0:
        raise ValueError("invalid billing input")
    # Return exact whole microcurrency and carry remainder for aggregation.
    return divmod(units*rate_micros,unit_scale)

class Tests(unittest.TestCase):
    def test_exact(self):
        self.assertEqual(charge(1500,25,1000),(37,500))
        self.assertEqual(charge(0,25,1000),(0,0))
        with self.assertRaises(ValueError): charge(1,1,0)
if __name__=="__main__": unittest.main()
