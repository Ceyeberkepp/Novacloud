import unittest

def classify(last_seen_ms, now_ms, stale_ms=15000, offline_ms=60000):
    values=(last_seen_ms,now_ms,stale_ms,offline_ms)
    if any(type(x) is not int or x<0 for x in values) or not 0<stale_ms<offline_ms or last_seen_ms>now_ms:
        raise ValueError("invalid heartbeat timing")
    age=now_ms-last_seen_ms
    if age>=offline_ms: return "offline"
    if age>=stale_ms: return "stale"
    return "healthy"

class Tests(unittest.TestCase):
    def test_boundaries(self):
        self.assertEqual(classify(0,14999),"healthy")
        self.assertEqual(classify(0,15000),"stale")
        self.assertEqual(classify(0,60000),"offline")
    def test_invalid(self):
        with self.assertRaises(ValueError): classify(10,9)
        with self.assertRaises(ValueError): classify(0,1,10,10)
if __name__ == "__main__": unittest.main()
