import pathlib
import sqlite3
import sys
import tempfile
import unittest

sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]))
from controller_store import initialize,create_workload,node_capacity,request_transition
from quota import Resources
from recovery_capacity import hold,release


class RecoveryCapacityTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.path=pathlib.Path(self.tmp.name)/"controller.db"
        self.db=sqlite3.connect(self.path)
        self.addCleanup(self.db.close)
        initialize(self.db)
        self.db.executemany("INSERT INTO controller_nodes VALUES(?,?,?,?,?)",
                            [("a",100,100,100,1),("b",100,100,100,1)])
        self.db.executemany("INSERT INTO controller_tenants VALUES(?,300,300,300,3)",[("one",),("two",)])
        self.db.execute("INSERT INTO controller_workloads VALUES('one','w','a',100,100,100,'stopped',0)")
        self.db.commit()

    def test_hold_survives_restart_and_blocks_admission(self):
        token=hold(self.db,"one","w","b",0)
        self.assertEqual(hold(self.db,"one","w","b",0),token)
        with sqlite3.connect(self.path) as reopened:
            initialize(reopened)
            with self.assertRaises(ValueError):
                create_workload(reopened,"two",["admin"],"other",Resources(1,1,1,1))
            self.assertFalse(release(reopened,"two","w",token))
            self.assertFalse(release(reopened,"one","w","wrong"))
            self.assertTrue(release(reopened,"one","w",token))
            next_token=hold(reopened,"one","w","b",0)
            self.assertNotEqual(token,next_token)
            self.assertFalse(release(reopened,"one","w",token))
            self.assertTrue(release(reopened,"one","w",next_token))
            self.assertEqual(create_workload(reopened,"two",["admin"],"other",Resources(1,1,1,1)),("b",0))

    def test_generation_and_capacity(self):
        with self.assertRaises(ValueError):
            hold(self.db,"one","w","a",0)
        with self.assertRaises(ValueError):
            hold(self.db,"one","w","b",1)
        token=hold(self.db,"one","w","b",0)
        request_transition(self.db,"one",["operator"],"w",0,"start")
        with self.assertRaises(ValueError):
            hold(self.db,"one","w","b",1)
        # Lifecycle change doesn't silently discard the reserved capacity.
        self.assertEqual(next(n for n in node_capacity(self.db) if n.node=="b").memory_mib,0)
        self.assertTrue(release(self.db,"one","w",token))


if __name__=="__main__":
    unittest.main()
