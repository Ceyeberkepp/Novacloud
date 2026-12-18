"""Integration tests for controller policies, not a running hypervisor."""
import pathlib
import sqlite3
import sys
import tempfile
import threading
import unittest
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from authorization import authorized
from lifecycle import transition
from placement import Capacity, choose_node
from quota import Resources, admit
from reservation import initialize, reserve
from reservation_release import release


class ControllerIntegration(unittest.TestCase):
    def test_admission_reservation_and_release(self):
        with sqlite3.connect(":memory:") as db:
            initialize(db)
            db.execute("INSERT INTO capacity VALUES('node-a',1000,1024)")
            db.commit()
            requested = Resources(500,512,100,1)
            self.assertTrue(authorized("tenant-a","tenant-a",["admin"],"create"))
            self.assertFalse(authorized("tenant-b","tenant-a",["admin"],"create"))
            self.assertEqual(admit(Resources(1000,1024,200,2),Resources(0,0,0,0),requested),())
            node = choose_node([Capacity("node-a",1000,1024,200)],500,512,100)
            self.assertEqual(node.node,"node-a")
            self.assertTrue(reserve(db,"workload-a",node.node,500,512))
            state = transition(transition("stopped","start"),"ready")
            self.assertEqual(state,"running")
            self.assertEqual(transition(transition(state,"stop"),"exited"),"stopped")
            self.assertTrue(release(db,"workload-a",node.node))
            self.assertFalse(release(db,"workload-a",node.node))
            self.assertTrue(reserve(db,"workload-b",node.node,1000,1024))

    def test_concurrent_reservations_cannot_overcommit(self):
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory)/"ledger.db"
            with sqlite3.connect(path) as db:
                initialize(db)
                db.execute("INSERT INTO capacity VALUES('node-a',1000,1024)")
                db.commit()
            barrier = threading.Barrier(2, timeout=5)
            def attempt(key):
                with sqlite3.connect(path,timeout=5) as db:
                    barrier.wait()
                    return reserve(db,key,"node-a",1000,1024)
            with ThreadPoolExecutor(max_workers=2) as executor:
                results = list(executor.map(attempt,["one","two"]))
            self.assertEqual(sorted(results),[False,True])
            with sqlite3.connect(path) as db:
                self.assertEqual(db.execute("SELECT COUNT(*) FROM reservation").fetchone()[0],1)

if __name__ == "__main__":
    unittest.main()
