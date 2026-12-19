import pathlib
import sqlite3
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]))
from replica_outbox import initialize_outbox,register,desired,acknowledged,acknowledge

A="a"*64
B="b"*64
PIN="c"*64


def receipt(m):
    return dict(ok=True,generation=m["generation"],size=m["size"],sha256=m["sha256"])


class OutboxTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.path=pathlib.Path(self.tmp.name)/"source.db"
        self.db=sqlite3.connect(self.path)
        self.addCleanup(self.db.close)
        initialize_outbox(self.db)

    def test_restart_retry_and_multiple_peers(self):
        m=register(self.db,"a","disk",10,A)
        self.assertEqual(m["generation"],1)
        with sqlite3.connect(self.path) as recovered:
            self.assertEqual(register(recovered,"a","disk",10,A),m)
            self.assertFalse(acknowledged(recovered,m,"node-b",PIN))
            self.assertTrue(acknowledge(recovered,m,"node-b",PIN,receipt(m)))
        self.assertTrue(acknowledged(self.db,m,"node-b",PIN))
        self.assertFalse(acknowledged(self.db,m,"node-c",PIN))
        self.assertFalse(acknowledged(self.db,m,"node-b",B))
        new=register(self.db,"a","disk",10,B)
        self.assertEqual(new["generation"],2)
        self.assertFalse(acknowledged(self.db,new,"node-b",PIN))
        self.assertFalse(acknowledge(self.db,m,"node-b",PIN,receipt(m)))
        self.assertTrue(acknowledge(self.db,new,"node-b",PIN,receipt(new)))
        self.assertEqual(desired(self.db,"a","disk"),new)

    def test_wrong_receipt_fails_closed(self):
        m=register(self.db,"a","disk",1,A)
        for bad in (dict(receipt(m),generation=2),dict(receipt(m),size=True),dict(receipt(m),ok=1)):
            with self.assertRaises(ValueError):
                acknowledge(self.db,m,"node-b",PIN,bad)
        self.assertFalse(acknowledged(self.db,m,"node-b",PIN))

    def test_parallel_registration_of_same_snapshot(self):
        def register_one(_):
            with sqlite3.connect(self.path,timeout=5) as db:
                return register(db,"a","disk",123,A)
        with ThreadPoolExecutor(4) as pool:
            manifests=list(pool.map(register_one,range(4)))
        self.assertTrue(all(m==manifests[0] for m in manifests))
        self.assertEqual(manifests[0]["generation"],1)

if __name__=="__main__":
    unittest.main()
