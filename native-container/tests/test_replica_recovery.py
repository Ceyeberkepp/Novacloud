import hashlib
import io
import pathlib
import sqlite3
import sys
import os
import json
import subprocess
import tempfile
import unittest

sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]))
from replica_catalog import initialize_catalog,publish,current
from replica_recovery import recover


class RecoveryTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root=pathlib.Path(self.tmp.name)
        self.replicas=self.root/"replicas"
        self.out=self.root/"recovered"
        self.replicas.mkdir(mode=0o700)
        self.out.mkdir(mode=0o700)
        self.db=sqlite3.connect(self.root/"catalog.db")
        self.addCleanup(self.db.close)
        (self.root/"catalog.db").chmod(0o600)
        initialize_catalog(self.db)
        self.data=b"offline snapshot"
        self.sha=hashlib.sha256(self.data).hexdigest()
        self.receipt=publish(self.db,self.replicas,"a","disk",4,io.BytesIO(self.data),len(self.data),self.sha)

    def recover(self,gen=4,sha=None,name="disk"):
        return recover(self.db,self.replicas,"a","disk",gen,len(self.data),
                       sha or self.sha,self.out,name)

    def test_exact_restore_never_overwrites(self):
        result=self.recover()
        self.assertEqual(result["status"],"recovered")
        target=self.out/"disk.raw"
        self.assertEqual(target.read_bytes(),self.data)
        with self.assertRaises(FileExistsError):
            self.recover()
        self.assertEqual(target.read_bytes(),self.data)
        self.assertEqual(current(self.db,"a","disk"),self.receipt)

    @unittest.skipIf(os.getuid()==0,"CLI deliberately rejects root")
    def test_cli_recovers_without_catalog_changes(self):
        command=[sys.executable,str(pathlib.Path(__file__).resolve().parents[1]/"replica_cli.py"),
                 "recover","--database",str(self.root/"catalog.db"),"--directory",str(self.replicas),
                 "--tenant","a","--volume","disk","--generation","4","--size",str(len(self.data)),
                 "--sha256",self.sha,"--output-directory",str(self.out),"--name","restored"]
        before=(self.root/"catalog.db").read_bytes()
        result=subprocess.run(command,capture_output=True,text=True,timeout=10)
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertEqual(json.loads(result.stdout)["status"],"recovered")
        self.assertEqual((self.out/"restored.raw").read_bytes(),self.data)
        self.assertNotEqual(subprocess.run(command,capture_output=True,timeout=10).returncode,0)
        self.assertEqual((self.root/"catalog.db").read_bytes(),before)

    def test_recovery_rejects_nonprivate_replica(self):
        path=self.replicas/self.receipt.filename
        path.chmod(0o644)
        with self.assertRaises(ValueError):
            self.recover()
        self.assertEqual(list(self.out.iterdir()),[])
        path.chmod(0o600)
        self.assertEqual(self.recover()["status"],"recovered")

    def test_mismatch_and_corruption_fail(self):
        for gen,sha in ((3,self.sha),(4,"0"*64)):
            with self.assertRaises(ValueError):
                self.recover(gen,sha)
        path=self.replicas/self.receipt.filename
        path.write_bytes(b"x"*len(self.data))
        with self.assertRaises(ValueError):
            self.recover()
        self.assertEqual(list(self.out.iterdir()),[])
        path.unlink()
        other=self.root/"not-a-replica"
        other.write_bytes(self.data)
        path.symlink_to(other)
        with self.assertRaises(OSError):
            self.recover()
        self.assertEqual(list(self.out.iterdir()),[])

if __name__=="__main__":
    unittest.main()

