import unittest

def prune_candidates(snapshots, keep):
    """Return IDs eligible for review, never delete data."""
    if type(keep) is not int or keep<1:
        raise ValueError("keep must be positive")
    seen=set()
    entries=[]
    for key,created,protected in snapshots:
        if not isinstance(key,str) or not key or key in seen or type(created) is not int or created<0 or type(protected) is not bool:
            raise ValueError("invalid snapshot metadata")
        seen.add(key)
        entries.append((key,created,protected))
    entries.sort(key=lambda x:(x[1],x[0]),reverse=True)
    return [key for key,_,protected in entries[keep:] if not protected]

class Tests(unittest.TestCase):
    def test_keep(self):
        self.assertEqual(prune_candidates([("a",1,False),("b",2,True),("c",3,False)],1),["a"])
    def test_invalid(self):
        with self.assertRaises(ValueError): prune_candidates([],0)
        with self.assertRaises(ValueError): prune_candidates([("a",1,False),("a",2,False)],1)
if __name__ == "__main__": unittest.main()
