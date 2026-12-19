import hashlib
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
from replica_status import status

PIN="a"*64
DIGEST=hashlib.sha256(b"first").hexdigest()


class StatusTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.path=pathlib.Path(self.tmp.name)/"state.db"
        self.db=sqlite3.connect(self.path)
        self.addCleanup(self.db.close)
        self.path.chmod(0o600)
        initialize_outbox(self.db)

    def record(self):
        m=register(self.db,"tenant","disk",5,DIGEST)
        acknowledge(self.db,m,"peer",PIN,dict(ok=True,generation=m["generation"],
                    size=m["size"],sha256=m["sha256"]))

    def test_states_and_tenant_scope(self):
        get=lambda pin=PIN,tenant="tenant":status(self.db,tenant,"disk","peer",pin)
        self.assertEqual(get()["status"],"not_registered")
        register(self.db,"tenant","disk",5,DIGEST)
        self.assertEqual(get()["status"],"pending")
        self.record()
        self.assertEqual(get()["status"],"previously_acknowledged")
        self.assertEqual(get()["remote_health"],"unknown")
        self.assertEqual(get("b"*64)["status"],"peer_identity_changed")
        self.assertEqual(get(tenant="other")["status"],"not_registered")
        register(self.db,"tenant","disk",6,"c"*64)
        result=get()
        self.assertEqual(result["status"],"stale_receipt")
        self.assertEqual(result["desired"]["generation"],2)
        self.assertEqual(result["receipt"]["generation"],1)

    @unittest.skipIf(os.getuid()==0,"CLI deliberately rejects root")
    def test_cli_read_only(self):
        self.record()
        before=self.path.read_bytes()
        cmd=[sys.executable,str(pathlib.Path(__file__).resolve().parents[1]/"replica_status.py"),
             "--state",str(self.path),"--tenant","tenant","--volume","disk",
             "--peer","peer","--fingerprint",PIN]
        result=subprocess.run(cmd,capture_output=True,text=True,timeout=10)
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertEqual(json.loads(result.stdout)["remote_health"],"unknown")
        result=subprocess.run(cmd[:-1]+["b"*64],capture_output=True,text=True,timeout=10)
        self.assertEqual(result.returncode,1)
        self.assertEqual(json.loads(result.stdout)["status"],"peer_identity_changed")
        self.assertEqual(self.path.read_bytes(),before)


if __name__=="__main__":
    unittest.main()
