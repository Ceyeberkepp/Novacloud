import pathlib
import sqlite3
import sys
import tempfile
import unittest

sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]))
from controller_store import initialize,create_workload,request_transition
from quota import Resources
from probe_jobs import initialize_jobs,enqueue,claim_next,finish,read_job
from boot_probe import BootResult


class ProbeJobTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.path=pathlib.Path(self.tmp.name)/"controller.db"
        self.db=sqlite3.connect(self.path)
        self.addCleanup(self.db.close)
        initialize(self.db)
        initialize_jobs(self.db)
        self.db.execute("INSERT INTO controller_nodes VALUES('n',1000,1024,100,1)")
        self.db.executemany("INSERT INTO controller_tenants VALUES(?,1000,1024,100,2)",[("a",),("b",)])
        self.db.commit()
        create_workload(self.db,"a",["admin"],"w",Resources(100,128,10,1))

    def test_claim_once_and_tenant_scope(self):
        with self.assertRaises(PermissionError):
            enqueue(self.db,"a",["viewer"],"w",0)
        job=enqueue(self.db,"a",["operator"],"w",0,100)
        self.assertEqual(enqueue(self.db,"a",["operator"],"w",0,100),job)
        with self.assertRaises(LookupError):
            read_job(self.db,"b",["admin"],job)
        with sqlite3.connect(self.path) as recovered:
            claim=claim_next(recovered,"n")
            self.assertEqual(claim.job_id,job)
            self.assertIsNone(claim_next(self.db,"n"))
            self.assertEqual(finish(recovered,claim,BootResult("halted",3,0,0,0,b"N")),"complete")
        result=read_job(self.db,"a",["viewer"],job)
        self.assertEqual((result["status"],result["result"],result["instructions"]),("complete","halted",3))
        self.assertNotIn("token",result)
        self.assertNotIn("output",result)
        with self.assertRaises(ValueError):
            finish(self.db,claim)

    def test_stale_generation_cannot_publish(self):
        job=enqueue(self.db,"a",["admin"],"w",0)
        claim=claim_next(self.db,"n")
        request_transition(self.db,"a",["operator"],"w",0,"start")
        self.assertEqual(finish(self.db,claim,BootResult("halted",1,0,0,0,b"")),"stale")
        self.assertIsNone(read_job(self.db,"a",["viewer"],job)["result"])

    def test_pending_becomes_stale(self):
        job=enqueue(self.db,"a",["operator"],"w",0)
        request_transition(self.db,"a",["operator"],"w",0,"start")
        self.assertIsNone(claim_next(self.db,"n"))
        self.assertEqual(read_job(self.db,"a",["viewer"],job)["status"],"stale")

if __name__=="__main__":
    unittest.main()
