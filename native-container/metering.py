from dataclasses import dataclass
import unittest

@dataclass(frozen=True)
class Sample:
    workload: str
    generation: int
    timestamp_ms: int
    cpu_us: int
    read_bytes: int
    write_bytes: int

def delta(previous, current):
    for sample in (previous,current):
        if not isinstance(sample.workload,str) or not sample.workload or any(type(x) is not int or x<0 for x in (sample.generation,sample.timestamp_ms,sample.cpu_us,sample.read_bytes,sample.write_bytes)):
            raise ValueError("invalid sample")
    if (previous.workload,previous.generation)!=(current.workload,current.generation):
        raise ValueError("sample identity mismatch")
    values=tuple(getattr(current,k)-getattr(previous,k) for k in ("timestamp_ms","cpu_us","read_bytes","write_bytes"))
    if values[0]<=0 or any(x<0 for x in values):
        raise ValueError("stale or reset counter")
    return dict(zip(("elapsed_ms","cpu_us","read_bytes","write_bytes"),values))

class Tests(unittest.TestCase):
    def test_delta(self):
        self.assertEqual(delta(Sample("a",1,100,20,30,40),Sample("a",1,200,25,40,50))["cpu_us"],5)
    def test_reset(self):
        with self.assertRaises(ValueError): delta(Sample("a",1,100,20,30,40),Sample("a",1,200,0,40,50))
        with self.assertRaises(ValueError): delta(Sample("a",1,100,20,30,40),Sample("a",2,200,25,40,50))
if __name__=="__main__": unittest.main()
