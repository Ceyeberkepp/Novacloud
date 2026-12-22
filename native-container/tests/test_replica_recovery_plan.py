import pathlib
import sqlite3
import sys
import tempfile
import unittest

sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]))
from controller_store import initialize
from replica_recovery_plan import recommend


class RecoveryPlanTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.path=pathlib.Path(self.tmp.name)/"controller.db"
        self.db=sqlite3.connect(self.path)
        self.addCleanup(self.db.close)
        initialize(self.db)
        self.db.executemany("INSERT INTO controller_nodes VALUES(?,?,?,?,?)",
                            [("source",500,100,100,1),("b",500,200,100,1),
                             ("c",500,300,100,1),("d",500,100,100,0)])
        self.db.execute("INSERT INTO controller_tenants VALUES('a',5000,5000,5000,5)")
        self.db.execute("INSERT INTO controller_workloads VALUES('a','w','source',100,100,10,'running',2)")
        self.db.execute("INSERT INTO controller_workloads VALUES('a','busy','b',100,150,10,'stopped',0)")
        self.db.commit()
        self.obs={"source_still_current":True,"manifest":{"tenant":"a"},"peers":[
            {"peer":x,"status":"verified"} for x in ("source","b","c","d")]}

    def test_fit_and_no_authority(self):
        before=self.path.read_bytes()
        result=recommend(self.db,"a","w",self.obs)
        self.assertEqual(result["candidate"],"c")
        self.assertEqual(result["workload_generation"],2)
        self.assertFalse(result["promotion_authorized"])
        self.assertFalse(result["capacity_reserved"])
        self.assertEqual(self.path.read_bytes(),before)
        self.obs["peers"][2]["status"]="corrupt"
        self.assertIsNone(recommend(self.db,"a","w",self.obs)["candidate"])

    def test_superseded_and_wrong_tenant(self):
        self.obs["source_still_current"]=False
        self.assertIsNone(recommend(self.db,"a","w",self.obs)["candidate"])
        self.obs["source_still_current"]=True
        self.obs["manifest"]["tenant"]="b"
        self.assertIsNone(recommend(self.db,"a","w",self.obs)["candidate"])
        with self.assertRaises(ValueError):
            recommend(self.db,"b","w",self.obs)


if __name__=="__main__":
    unittest.main()
