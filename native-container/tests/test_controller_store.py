import pathlib
import sqlite3
import sys
import tempfile
import threading
import unittest
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]))
from controller_store import initialize, create_workload, request_transition, acknowledge_runtime
from quota import Resources


class ControllerStoreTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.path=pathlib.Path(self.tmp.name)/"controller.db"
        self.db=sqlite3.connect(self.path)
        self.addCleanup(self.db.close)
        initialize(self.db)
        self.db.execute("INSERT INTO controller_nodes VALUES('n',1000,1024,100,1)")
        self.db.executemany("INSERT INTO controller_tenants VALUES(?,1000,1024,100,2)",[("a",),("b",)])
        self.db.commit()

    def test_capacity_identity_and_lifecycle(self):
        r=Resources(1000,1024,100,1)
        self.assertEqual(create_workload(self.db,"a",["admin"],"w",r),("n",0))
        self.assertEqual(create_workload(self.db,"a",["admin"],"w",r),("n",0))
        with self.assertRaises(ValueError):
            create_workload(self.db,"b",["admin"],"w",r)
        with self.assertRaises(LookupError):
            request_transition(self.db,"b",["admin"],"w",0,"delete")
        with self.assertRaises(PermissionError):
            request_transition(self.db,"a",["admin"],"w",0,"deleted")
        self.assertEqual(request_transition(self.db,"a",["admin"],"w",0,"delete"),("deleting",1))
        with self.assertRaises(ValueError):
            acknowledge_runtime(self.db,"a","w",0,"deleted")
        with self.assertRaises(ValueError):
            create_workload(self.db,"b",["admin"],"w",r)
        self.assertEqual(acknowledge_runtime(self.db,"a","w",1,"deleted"),("deleted",2))
        self.assertEqual(create_workload(self.db,"b",["admin"],"w",r),("n",0))

    def test_atomic_tenant_quota(self):
        self.db.execute("UPDATE controller_tenants SET storage=50 WHERE id='a'")
        self.db.commit()
        barrier=threading.Barrier(2,timeout=5)
        def attempt(name):
            with sqlite3.connect(self.path,timeout=5) as db:
                barrier.wait()
                try:
                    create_workload(db,"a",["admin"],name,Resources(200,256,40,1))
                    return True
                except ValueError as exc:
                    self.assertEqual(str(exc),"tenant quota exceeded")
                    return False
        with ThreadPoolExecutor(2) as executor:
            self.assertEqual(sorted(executor.map(attempt,["x","y"])),[False,True])
        self.assertEqual(self.db.execute("SELECT COUNT(*) FROM controller_workloads").fetchone()[0],1)

    def test_permission_and_restart_persistence(self):
        r=Resources(100,128,10,1)
        with self.assertRaises(PermissionError):
            create_workload(self.db,"a",["viewer"],"w",r)
        create_workload(self.db,"a",["admin"],"w",r)
        request_transition(self.db,"a",["operator"],"w",0,"start")
        with sqlite3.connect(self.path) as recovered:
            self.assertEqual(acknowledge_runtime(recovered,"a","w",1,"ready"),("running",2))
            with self.assertRaises(ValueError):
                request_transition(recovered,"a",["operator"],"w",0,"stop")

if __name__=="__main__":
    unittest.main()
