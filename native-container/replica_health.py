"""Readiness classification only, not replication or consensus."""
import unittest

def assess(expected, generation, reports):
    if type(generation) is not int or generation<0: raise ValueError("invalid generation")
    expected=list(expected)
    if not expected or any(not isinstance(n,str) or not n for n in expected) or len(set(expected))!=len(expected):
        raise ValueError("invalid replica membership")
    if not set(reports)<=set(expected): raise ValueError("unknown replica")
    for v in reports.values():
        if type(v) is not int or v<0: raise ValueError("invalid report")
    if any(v>generation for v in reports.values()):
        return "conflict"
    current=sum(reports.get(n)==generation for n in expected)
    if current==len(expected): return "healthy"
    if current>=len(expected)//2+1: return "degraded"
    return "unavailable"

class Tests(unittest.TestCase):
    def test_health(self):
        self.assertEqual(assess(["a","b","c"],1,{"a":1,"b":1}),"degraded")
        self.assertEqual(assess(["a","b"],1,{"a":1}),"unavailable")
        self.assertEqual(assess(["a"],1,{"a":2}),"conflict")
        self.assertEqual(assess(["a"],1,{"a":1}),"healthy")
if __name__=="__main__": unittest.main()
