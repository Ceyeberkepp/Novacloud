import unittest

def can_attach(attachments, workload, mode):
    """Evaluate one volume's attachments. Caller must lock and persist."""
    if not isinstance(workload,str) or not workload or mode not in ("ro","rw"):
        raise ValueError("invalid attachment")
    seen=set()
    writers=0
    for owner,current in attachments:
        if not isinstance(owner,str) or not owner or owner in seen or current not in ("ro","rw"):
            raise ValueError("invalid existing attachment")
        seen.add(owner)
        writers+=current=="rw"
    if writers and len(seen)>1:
        raise ValueError("inconsistent existing attachments")
    if workload in seen: return False
    return not seen if mode=="rw" else writers==0

class Tests(unittest.TestCase):
    def test_modes(self):
        self.assertTrue(can_attach([],"vm1","rw"))
        self.assertFalse(can_attach([("vm1","rw")],"vm2","ro"))
        self.assertTrue(can_attach([("vm1","ro")],"vm2","ro"))
        self.assertFalse(can_attach([("vm1","ro")],"vm2","rw"))
    def test_duplicate(self):
        self.assertFalse(can_attach([("vm1","ro")],"vm1","ro"))
if __name__ == "__main__": unittest.main()
