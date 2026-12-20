import hashlib
import io
import json
import os
import pathlib
import sqlite3
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]))
from replica_catalog import initialize_catalog,publish
from replica_audit import audit


class AuditTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root=pathlib.Path(self.tmp.name)
        self.folder=self.root/"replicas"
        self.folder.mkdir(mode=0o700)
        self.path=self.root/"catalog.db"
        self.db=sqlite3.connect(self.path)
        self.addCleanup(self.db.close)
        self.path.chmod(0o600)
        initialize_catalog(self.db)

    def put(self,volume,gen,data):
        return publish(self.db,self.folder,"a",volume,gen,io.BytesIO(data),len(data),
                       hashlib.sha256(data).hexdigest())

    def test_inventory_never_deletes(self):
        old=self.put("a",1,b"old")
        good=self.put("a",2,b"new")
        bad=self.put("b",1,b"bad")
        missing=self.put("c",1,b"gone")
        (self.folder/bad.filename).write_bytes(b"xxx")
        (self.folder/missing.filename).unlink()
        (self.folder/".replica-leftover").write_bytes(b"temp")
        (self.folder/"symlink").symlink_to(self.folder/good.filename)
        before=set(self.folder.iterdir())
        result=audit(self.db,self.folder)
        self.assertEqual([r["status"] for r in result["catalog"]],["verified","corrupt","missing"])
        self.assertEqual({r["filename"]:r["status"] for r in result["unreferenced"]},
                         {old.filename:"unreferenced_replica",".replica-leftover":"staging_candidate",
                          "symlink":"unsafe_entry"})
        self.assertFalse(result["complete"])
        self.assertEqual(set(self.folder.iterdir()),before)
        self.assertEqual((self.folder/good.filename).read_bytes(),b"new")

    def test_budget_and_hardlink(self):
        receipt=self.put("a",1,b"12345")
        self.assertEqual(audit(self.db,self.folder,max_bytes=4)["catalog"][0]["status"],"not_verified_budget")
        os.link(self.folder/receipt.filename,self.folder/"extra")
        self.assertEqual(audit(self.db,self.folder)["catalog"][0]["status"],"unsafe_file")
        with self.assertRaises(ValueError):
            audit(self.db,self.folder,max_entries=1)

    @unittest.skipIf(os.getuid()==0,"CLI deliberately rejects root")
    def test_cli_read_only(self):
        self.put("a",1,b"test")
        command=[sys.executable,str(pathlib.Path(__file__).resolve().parents[1]/"replica_audit.py"),
                 "--database",str(self.path),"--directory",str(self.folder)]
        before=self.path.read_bytes()
        refused=subprocess.run(command,capture_output=True,timeout=5)
        self.assertNotEqual(refused.returncode,0)
        result=subprocess.run(command+["--receiver-stopped"],capture_output=True,text=True,timeout=5)
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertTrue(json.loads(result.stdout)["complete"])
        self.assertEqual(self.path.read_bytes(),before)


if __name__=="__main__":
    unittest.main()
