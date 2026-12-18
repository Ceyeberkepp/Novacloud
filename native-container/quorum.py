import unittest

def has_quorum(members, reachable):
    members=list(members)
    reachable=list(reachable)
    if not members or any(not isinstance(x,str) or not x for x in members+reachable):
        raise ValueError("invalid membership")
    if len(set(members))!=len(members) or len(set(reachable))!=len(reachable):
        raise ValueError("duplicate member")
    if not set(reachable)<=set(members):
        raise ValueError("unknown member")
    return len(reachable)>=len(members)//2+1

class Tests(unittest.TestCase):
    def test_majority(self):
        self.assertTrue(has_quorum(["a","b","c"],["a","b"]))
        self.assertFalse(has_quorum(["a","b"],["a"]))
        self.assertTrue(has_quorum(["a"],["a"]))
    def test_invalid(self):
        with self.assertRaises(ValueError): has_quorum(["a","b"],["a","a"])
        with self.assertRaises(ValueError): has_quorum(["a"],["b"])
if __name__=="__main__": unittest.main()
