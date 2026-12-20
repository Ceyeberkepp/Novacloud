import hashlib
import io
import os
import pathlib
import sqlite3
import sys
import tempfile
import threading
from concurrent.futures import ThreadPoolExecutor
import unittest

sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]))
from replica_catalog import initialize_catalog,publish,current,verify_current


class CatalogTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root=pathlib.Path(self.tmp.name)
        self.data=self.root/"replicas"
        self.data.mkdir()
        self.path=self.root/"catalog.db"
        self.db=sqlite3.connect(self.path)
        self.addCleanup(self.db.close)
        initialize_catalog(self.db)

    def put(self,generation,data,sha=None,tenant="a"):
        return publish(self.db,self.data,tenant,"vol",generation,io.BytesIO(data),len(data),sha or hashlib.sha256(data).hexdigest())

    def test_persistent_cas_and_integrity(self):
        first=self.put(4,b"one")
        self.assertEqual(self.put(4,b"one"),first)
        self.assertTrue(verify_current(self.db,self.data,"a","vol"))
        with self.assertRaises(ValueError):
            self.put(4,b"other")
        with self.assertRaises(ValueError):
            self.put(3,b"old")
        with self.assertRaises(ValueError):
            self.put(5,b"wrong","0"*64)
        self.assertEqual(current(self.db,"a","vol"),first)
        second=self.put(5,b"new")
        with sqlite3.connect(self.path) as reopened:
            self.assertEqual(current(reopened,"a","vol"),second)
            self.assertTrue(verify_current(reopened,self.data,"a","vol"))
            self.assertIsNone(current(reopened,"b","vol"))
        self.assertTrue((self.data/first.filename).exists())

    def test_slow_transfer_cannot_overwrite_new_generation(self):
        entered=threading.Event()
        resume=threading.Event()
        class Slow(io.BytesIO):
            def read(self,n=-1):
                entered.set()
                if not resume.wait(5):
                    raise RuntimeError("test timed out")
                return super().read(n)
        def slow():
            with sqlite3.connect(self.path) as db:
                return publish(db,self.data,"a","vol",1,Slow(b"old"),3,hashlib.sha256(b"old").hexdigest())
        with ThreadPoolExecutor(1) as pool:
            future=pool.submit(slow)
            try:
                self.assertTrue(entered.wait(5))
                new=self.put(2,b"new")
            finally:
                resume.set()
            with self.assertRaisesRegex(ValueError,"stale replica"):
                future.result(timeout=5)
        self.assertEqual(current(self.db,"a","vol"),new)
        self.assertTrue(verify_current(self.db,self.data,"a","vol"))

    def test_unsafe_aliases_and_permissions_rejected(self):
        receipt=self.put(1,b"nova")
        path=self.data/receipt.filename
        alias=self.root/"alias"
        os.link(path,alias)
        self.assertFalse(verify_current(self.db,self.data,"a","vol"))
        with self.assertRaises(ValueError):
            self.put(1,b"nova")
        alias.unlink()
        self.assertTrue(verify_current(self.db,self.data,"a","vol"))
        path.chmod(0o644)
        self.assertFalse(verify_current(self.db,self.data,"a","vol"))
        path.chmod(0o600)
        alias.symlink_to(self.data,target_is_directory=True)
        self.assertFalse(verify_current(self.db,alias,"a","vol"))
        self.assertTrue(verify_current(self.db,self.data,"a","vol"))

    def test_corruption_and_symlink_rejected(self):
        receipt=self.put(1,b"nova")
        path=self.data/receipt.filename
        path.write_bytes(b"evil")
        self.assertFalse(verify_current(self.db,self.data,"a","vol"))
        with self.assertRaises(ValueError):
            self.put(1,b"nova")
        path.unlink()
        other=self.root/"other"
        other.write_bytes(b"nova")
        path.symlink_to(other)
        self.assertFalse(verify_current(self.db,self.data,"a","vol"))

if __name__=="__main__":
    unittest.main()

