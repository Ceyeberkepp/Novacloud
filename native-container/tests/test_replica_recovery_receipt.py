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
from replica_outbox import initialize_outbox,register,acknowledge
from replica_catalog import initialize_catalog,publish
from replica_recovery_receipt import export_receipt,parse_receipt

PIN="a"*64


class RecoveryReceiptTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root=pathlib.Path(self.tmp.name)
        self.path=self.root/"source.db"
        self.db=sqlite3.connect(self.path)
        self.addCleanup(self.db.close)
        self.path.chmod(0o600)
        initialize_outbox(self.db)
        self.data=b"recovery receipt"
        self.digest=hashlib.sha256(self.data).hexdigest()
        self.m=register(self.db,"a","disk",len(self.data),self.digest)

    def ack(self):
        acknowledge(self.db,self.m,"node-b",PIN,dict(ok=True,generation=self.m["generation"],
                    size=len(self.data),sha256=self.digest))

    def test_requires_exact_historical_ack(self):
        with self.assertRaises(ValueError):
            export_receipt(self.db,"a","disk","node-b",PIN)
        self.ack()
        result=export_receipt(self.db,"a","disk","node-b",PIN)
        self.assertEqual(result["manifest"],self.m)
        with self.assertRaises(ValueError):
            export_receipt(self.db,"a","disk","node-b","b"*64)
        with self.assertRaises(ValueError):
            parse_receipt(dict(result,manifest=dict(self.m,generation=True)))
        register(self.db,"a","disk",0,"b"*64)
        with self.assertRaises(ValueError):
            export_receipt(self.db,"a","disk","node-b",PIN)

    @unittest.skipIf(os.getuid()==0,"CLI deliberately rejects root")
    def test_export_and_offline_restore_cli(self):
        self.ack()
        cli=[sys.executable,str(pathlib.Path(__file__).resolve().parents[1]/"replica_recovery_receipt.py")]
        before=self.path.read_bytes()
        export=subprocess.run(cli+["export","--state",str(self.path),"--tenant","a",
            "--volume","disk","--peer","node-b","--fingerprint",PIN],capture_output=True,text=True,timeout=5)
        self.assertEqual(export.returncode,0,export.stderr)
        self.assertEqual(self.path.read_bytes(),before)
        receipt=self.root/"receipt.json"
        receipt.write_text(export.stdout)
        receipt.chmod(0o600)
        directory=self.root/"replicas"
        output=self.root/"output"
        directory.mkdir(mode=0o700)
        output.mkdir(mode=0o700)
        catalog=self.root/"catalog.db"
        with sqlite3.connect(catalog) as db:
            initialize_catalog(db)
            publish(db,directory,"a","disk",1,io.BytesIO(self.data),len(self.data),self.digest)
        catalog.chmod(0o600)
        cmd=cli+["restore","--receipt",str(receipt),"--database",str(catalog),"--directory",str(directory),
                 "--output-directory",str(output),"--name","disk","--peer","node-b","--fingerprint"]
        self.assertNotEqual(subprocess.run(cmd+["b"*64],capture_output=True,timeout=5).returncode,0)
        self.assertEqual(list(output.iterdir()),[])
        result=subprocess.run(cmd+[PIN],capture_output=True,text=True,timeout=5)
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertEqual(json.loads(result.stdout)["status"],"recovered")
        self.assertEqual((output/"disk.raw").read_bytes(),self.data)
        self.assertNotEqual(subprocess.run(cmd+[PIN],capture_output=True,timeout=5).returncode,0)


if __name__=="__main__":
    unittest.main()
