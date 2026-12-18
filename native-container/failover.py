"""Planning only: actual failover requires authoritative fencing and reservations."""
import unittest

def choose_target(failed_node, candidates, required_generation):
    if type(required_generation) is not int or required_generation<0:
        raise ValueError("invalid generation")
    seen=set()
    eligible=[]
    for node,healthy,generation,free_memory in candidates:
        if not isinstance(node,str) or not node or node in seen or type(healthy) is not bool or any(type(x) is not int or x<0 for x in (generation,free_memory)):
            raise ValueError("invalid candidate")
        seen.add(node)
        if node!=failed_node and healthy and generation==required_generation:
            eligible.append((free_memory,node))
    return min(eligible,key=lambda x:(-x[0],x[1]))[1] if eligible else None

class Tests(unittest.TestCase):
    def test_selection(self):
        self.assertEqual(choose_target("a",[("a",True,2,999),("b",True,2,10),("c",True,1,100)],2),"b")
        self.assertIsNone(choose_target("a",[("b",False,2,100)],2))
if __name__=="__main__": unittest.main()
