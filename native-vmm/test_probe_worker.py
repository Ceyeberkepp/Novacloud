"""Exercise the durable controller queue with the compiled native VMM."""
import pathlib
import sqlite3
import sys
import tempfile
import unittest

ROOT=pathlib.Path(__file__).resolve().parent
sys.path.insert(0,str(ROOT.parent/"native-container"))
from controller_store import initialize,create_workload
from quota import Resources
from probe_jobs import initialize_jobs,enqueue,execute_one,read_job


class WorkerTests(unittest.TestCase):
    def test_real_execution_and_persistence(self):
        with tempfile.TemporaryDirectory() as d:
            root=pathlib.Path(d)
            path=root/"controller.db"
            image=root/"boot.raw"
            boot=bytearray(512)
            boot[:5]=b"\xb0N\xe6\xe9\xf4"
            boot[510:]=b"\x55\xaa"
            image.write_bytes(boot)
            with sqlite3.connect(path) as db:
                initialize(db)
                initialize_jobs(db)
                db.execute("INSERT INTO controller_nodes VALUES('n',1000,1024,100,1)")
                db.execute("INSERT INTO controller_tenants VALUES('a',1000,1024,100,2)")
                db.commit()
                create_workload(db,"a",["admin"],"w",Resources(100,128,10,1))
                job=enqueue(db,"a",["operator"],"w",0,10)
            with sqlite3.connect(path) as worker:
                self.assertEqual(execute_one(worker,"n",ROOT/"nova-vmm",
                                 lambda tenant,workload: image if (tenant,workload)==("a","w") else None),
                                 (job,"complete"))
                self.assertIsNone(execute_one(worker,"n",ROOT/"nova-vmm",lambda *_:image))
            with sqlite3.connect(path) as db:
                self.assertEqual(read_job(db,"a",["viewer"],job)["result"],"halted")
                self.assertEqual(db.execute("SELECT state,generation FROM controller_workloads").fetchone(),("stopped",0))
                self.assertEqual(db.execute("SELECT output FROM boot_probe_jobs").fetchone()[0],b"N")
            self.assertEqual(image.read_bytes(),boot)


if __name__=="__main__":
    unittest.main()
