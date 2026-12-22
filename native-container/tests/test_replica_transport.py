"""Real loopback TLS, certificate scope, integrity and durable publication."""
import hashlib
import io
import json
import select
import pathlib
import socket
import sqlite3
import ssl
import subprocess
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]))
from replica_catalog import current,verify_current
from replica_transport import server_context,client_context,serve_once,send_replica,TransferError


class TransportTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.certs=tempfile.TemporaryDirectory()
        cls.root=pathlib.Path(cls.certs.name)
        def openssl(*args):
            subprocess.run(["openssl",*args],cwd=cls.root,check=True,
                           stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,timeout=15)
        openssl("req","-x509","-newkey","rsa:2048","-nodes","-days","1",
                "-subj","/CN=Nova Test CA","-keyout","ca.key","-out","ca.pem",
                "-addext","basicConstraints=critical,CA:TRUE",
                "-addext","keyUsage=critical,keyCertSign,cRLSign",
                "-addext","subjectKeyIdentifier=hash")
        for name in ("server","server2","peer","other"):
            openssl("req","-new","-newkey","rsa:2048","-nodes","-subj",f"/CN={name}",
                    "-keyout",f"{name}.key","-out",f"{name}.csr")
            ext=cls.root/f"{name}.ext"
            ext.write_text("basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature,keyEncipherment\nsubjectKeyIdentifier=hash\nauthorityKeyIdentifier=keyid:always\nextendedKeyUsage="+
                           ("serverAuth\nsubjectAltName=IP:127.0.0.1\n" if name.startswith("server") else "clientAuth\n"))
            openssl("x509","-req","-in",f"{name}.csr","-CA","ca.pem","-CAkey","ca.key",
                    "-CAcreateserial","-days","1","-extfile",ext.name,"-out",f"{name}.pem")

    @classmethod
    def tearDownClass(cls):
        cls.certs.cleanup()

    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        root=pathlib.Path(self.tmp.name)
        self.db=root/"catalog.db"
        self.directory=root/"replicas"
        self.directory.mkdir()
        self.server=server_context(str(self.root/"ca.pem"),str(self.root/"server.pem"),str(self.root/"server.key"))
        self.pin=self.fingerprint("server")
        self.scopes={self.fingerprint("peer"):{("tenant-a","disk")}}

    def fingerprint(self,name):
        der=ssl.PEM_cert_to_DER_cert((self.root/f"{name}.pem").read_text())
        return hashlib.sha256(der).hexdigest()

    def manifest(self,data,generation=1,tenant="tenant-a",sha=None):
        return dict(version=1,tenant=tenant,volume="disk",generation=generation,size=len(data),
                    sha256=sha or hashlib.sha256(data).hexdigest())

    def transfer(self,data,manifest,peer="peer",pin=None,success=True):
        context=client_context(str(self.root/"ca.pem"),str(self.root/f"{peer}.pem"),str(self.root/f"{peer}.key"))
        with socket.socket() as listener, ThreadPoolExecutor(1) as pool:
            listener.bind(("127.0.0.1",0))
            listener.listen(1)
            job=pool.submit(serve_once,listener,self.server,self.scopes,self.db,self.directory,timeout=5)
            args=("127.0.0.1",listener.getsockname()[1],context,pin or self.pin,manifest,io.BytesIO(data))
            if success:
                response=send_replica(*args,timeout=5)
                self.assertTrue(response["ok"])
            else:
                with self.assertRaises(TransferError):
                    send_replica(*args,timeout=5)
            self.assertEqual(job.result(timeout=10),success)

    def test_fanout_partial_retry_real_tls(self):
        from replica_fanout import fanout,validate_peers
        root=pathlib.Path(self.tmp.name)
        source=root/"snapshot"
        source.write_bytes(b"fanout bytes")
        other_dir=root/"other-replicas"
        other_dir.mkdir()
        other_db=root/"other.db"
        other_server=server_context(str(self.root/"ca.pem"),str(self.root/"server2.pem"),
                                    str(self.root/"server2.key"))
        context=client_context(str(self.root/"ca.pem"),str(self.root/"peer.pem"),str(self.root/"peer.key"))
        with sqlite3.connect(root/"outbox.db") as state, socket.socket() as first, socket.socket() as second, ThreadPoolExecutor(2) as pool:
            first.bind(("127.0.0.1",0))
            first.listen(1)
            second.bind(("127.0.0.1",0))
            peers=[dict(peer="a",host="127.0.0.1",port=first.getsockname()[1],fingerprint=self.pin),
                   dict(peer="b",host="127.0.0.1",port=second.getsockname()[1],fingerprint=self.fingerprint("server2"))]
            with self.assertRaises(ValueError):
                validate_peers([peers[0],dict(peers[1],fingerprint=self.pin)])
            job=pool.submit(serve_once,first,self.server,self.scopes,self.db,self.directory,timeout=5)
            one=fanout(state,source,context,peers,"tenant-a","disk",timeout=2)
            self.assertTrue(job.result(timeout=5))
            self.assertFalse(one["complete"])
            self.assertEqual([p["status"] for p in one["peers"]],["acknowledged","transfer_failed"])
            second.listen(1)
            job=pool.submit(serve_once,second,other_server,self.scopes,other_db,other_dir,timeout=5)
            two=fanout(state,source,context,peers,"tenant-a","disk",timeout=2)
            self.assertTrue(job.result(timeout=5))
            self.assertTrue(two["complete"])
            self.assertEqual(one["generation"],two["generation"])
            self.assertEqual([p["status"] for p in two["peers"]],["previously_acknowledged","acknowledged"])
            self.assertEqual(two["remote_health"],"unknown")
            for database,directory in ((self.db,self.directory),(other_db,other_dir)):
                with sqlite3.connect(database) as receiver:
                    self.assertTrue(verify_current(receiver,directory,"tenant-a","disk"))

    def test_scheduled_cli_real_tls_and_restart_skip(self):
        root=pathlib.Path(self.tmp.name)
        source=root/"snapshot"
        source.write_bytes(b"scheduled snapshot")
        config=root/"sender.json"
        with socket.socket() as listener, ThreadPoolExecutor(1) as pool:
            listener.bind(("127.0.0.1",0))
            listener.listen(1)
            config.write_text(json.dumps(dict(ca=str(self.root/"ca.pem"),cert=str(self.root/"peer.pem"),
                key=str(self.root/"peer.key"),peers=[dict(peer="a",host="127.0.0.1",
                port=listener.getsockname()[1],fingerprint=self.pin)])))
            config.chmod(0o600)
            cmd=[sys.executable,str(pathlib.Path(__file__).resolve().parents[1]/"replica_schedule.py"),
                "--config",str(config),"--state",str(root/"outbox.db"),"--source",str(source),
                "--tenant","tenant-a","--volume","disk","--timeout","2"]
            job=pool.submit(serve_once,listener,self.server,self.scopes,self.db,self.directory,timeout=5)
            result=subprocess.run(cmd,capture_output=True,text=True,timeout=8)
            self.assertEqual(result.returncode,0,result.stderr)
            self.assertTrue(job.result(timeout=5))
            self.assertEqual(json.loads(result.stdout)["peers"][0]["status"],"acknowledged")
        result=subprocess.run(cmd,capture_output=True,text=True,timeout=8)
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertEqual(json.loads(result.stdout)["peers"][0]["status"],"previously_acknowledged")
        with sqlite3.connect(self.db) as db:
            self.assertTrue(verify_current(db,self.directory,"tenant-a","disk"))

    def test_fresh_probe_scope_and_corruption(self):
        from replica_transport import probe_replica
        data=b"probe snapshot"
        manifest=self.manifest(data)
        self.transfer(data,manifest)
        before=self.db.read_bytes()
        context=client_context(str(self.root/"ca.pem"),str(self.root/"peer.pem"),str(self.root/"peer.key"))
        def probe(m,expected,pin=None):
            with socket.socket() as listener, ThreadPoolExecutor(1) as pool:
                listener.bind(("127.0.0.1",0))
                listener.listen(1)
                job=pool.submit(serve_once,listener,self.server,self.scopes,self.db,self.directory,timeout=5)
                args=("127.0.0.1",listener.getsockname()[1],context,pin or self.pin,m)
                if expected is None:
                    with self.assertRaises(TransferError):
                        probe_replica(*args,timeout=5)
                    self.assertFalse(job.result(timeout=6))
                else:
                    result=probe_replica(*args,timeout=5)
                    self.assertEqual(result["status"],expected)
                    self.assertTrue(job.result(timeout=6))
        probe(manifest,"verified")
        probe(dict(manifest,generation=2),"mismatch")
        probe(dict(manifest,tenant="other"),None)
        probe(manifest,None,pin="0"*64)
        with sqlite3.connect(self.db) as db:
            receipt=current(db,"tenant-a","disk")
        (self.directory/receipt.filename).write_bytes(b"x"*len(data))
        probe(manifest,"corrupt")
        self.assertEqual(self.db.read_bytes(),before)

    def test_cluster_health_fresh_two_receivers(self):
        from replica_cluster_health import observe
        from replica_outbox import initialize_outbox,register
        from replica_catalog import initialize_catalog,publish
        root=pathlib.Path(self.tmp.name)
        other_dir=root/"other"
        other_dir.mkdir()
        other_db=root/"other.db"
        data=b"cluster snapshot"
        m=self.manifest(data)
        self.transfer(data,m)
        with sqlite3.connect(other_db) as db:
            initialize_catalog(db)
            receipt=publish(db,other_dir,"tenant-a","disk",1,io.BytesIO(data),len(data),m["sha256"])
        other_context=server_context(str(self.root/"ca.pem"),str(self.root/"server2.pem"),str(self.root/"server2.key"))
        context=client_context(str(self.root/"ca.pem"),str(self.root/"peer.pem"),str(self.root/"peer.key"))
        with sqlite3.connect(root/"outbox.db") as state:
            initialize_outbox(state)
            register(state,"tenant-a","disk",len(data),m["sha256"])
            def check():
                with socket.socket() as a,socket.socket() as b,ThreadPoolExecutor(2) as pool:
                    for listener in (a,b):
                        listener.bind(("127.0.0.1",0))
                        listener.listen(1)
                    peers=[dict(peer="a",host="127.0.0.1",port=a.getsockname()[1],fingerprint=self.pin),
                           dict(peer="b",host="127.0.0.1",port=b.getsockname()[1],fingerprint=self.fingerprint("server2"))]
                    jobs=[pool.submit(serve_once,a,self.server,self.scopes,self.db,self.directory,timeout=5),
                          pool.submit(serve_once,b,other_context,self.scopes,other_db,other_dir,timeout=5)]
                    result=observe(state,context,peers,"tenant-a","disk",timeout=2)
                    self.assertTrue(all(j.result(timeout=6) for j in jobs))
                    return result
            healthy=check()
            self.assertEqual(healthy["status"],"all_verified")
            self.assertFalse(healthy["promotion_authorized"])
            (other_dir/receipt.filename).write_bytes(b"x"*len(data))
            degraded=check()
            self.assertEqual(degraded["status"],"insufficient_verified")
            self.assertEqual([p["status"] for p in degraded["peers"]],["verified","corrupt"])
            self.assertEqual(degraded["verified"],1)
            self.assertFalse(degraded["promotion_authorized"])

    def test_real_upload_retry_and_stale_rejection(self):
        data=b"nova"*500
        self.transfer(data,self.manifest(data))
        self.transfer(data,self.manifest(data))
        new=b"next"
        self.transfer(new,self.manifest(new,2))
        self.transfer(data,self.manifest(data),success=False)
        with sqlite3.connect(self.db) as db:
            self.assertEqual(current(db,"tenant-a","disk").generation,2)
            self.assertTrue(verify_current(db,self.directory,"tenant-a","disk"))

    def test_operator_cli_real_transfer(self):
        self.directory.chmod(0o700)
        root=pathlib.Path(self.tmp.name)
        def config(name,extra):
            file=root/(name+".json")
            value=dict(ca=str(self.root/"ca.pem"),cert=str(self.root/f"{name}.pem"),key=str(self.root/f"{name}.key"),**extra)
            file.write_text(json.dumps(value))
            file.chmod(0o600)
            return file
        receiver=config("server",dict(directory=str(self.directory),database=str(self.db),
                                     peer_scopes={self.fingerprint("peer"):[["tenant-a","disk"]]}))
        sender=config("peer",dict(server_fingerprint=self.pin))
        cli=str(pathlib.Path(__file__).resolve().parents[1]/"replica_cli.py")
        source=root/"source.raw"
        source.write_bytes(b"real replica bytes")
        with subprocess.Popen([sys.executable,cli,"receive","--config",str(receiver),"--port","0","--timeout","5"],
                              stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True) as process:
            try:
                self.assertTrue(select.select([process.stdout],[],[],5)[0],"receiver failed to start")
                readiness=json.loads(process.stdout.readline())
                result=subprocess.run([sys.executable,cli,"send","--config",str(sender),"--host","127.0.0.1",
                                       "--port",str(readiness["port"]),"--tenant","tenant-a","--volume","disk",
                                       "--generation","1","--source",str(source),"--timeout","5"],
                                      capture_output=True,text=True,timeout=10)
                self.assertEqual(result.returncode,0,result.stderr)
                self.assertTrue(json.loads(result.stdout)["ok"])
                _,err=process.communicate(timeout=10)
                self.assertEqual(process.returncode,0,err)
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait()
        with sqlite3.connect(self.db) as db:
            self.assertTrue(verify_current(db,self.directory,"tenant-a","disk"))
        inspect_args=[sys.executable,cli,"inspect","--database",str(self.db),"--directory",str(self.directory),
                      "--tenant","tenant-a","--volume","disk"]
        before=self.db.read_bytes()
        verified=subprocess.run(inspect_args,capture_output=True,text=True,timeout=5)
        self.assertEqual(verified.returncode,0,verified.stderr)
        self.assertEqual(json.loads(verified.stdout)["status"],"verified")
        self.assertEqual(self.db.read_bytes(),before)
        missing=subprocess.run(inspect_args[:-1]+["missing"],capture_output=True,text=True,timeout=5)
        self.assertNotEqual(missing.returncode,0)
        self.assertEqual(json.loads(missing.stdout)["status"],"not_present")
        with sqlite3.connect(self.db) as db:
            receipt=current(db,"tenant-a","disk")
        (self.directory/receipt.filename).write_bytes(b"bad")
        corrupt=subprocess.run(inspect_args,capture_output=True,text=True,timeout=5)
        self.assertNotEqual(corrupt.returncode,0)
        self.assertEqual(json.loads(corrupt.stdout)["status"],"corrupt")
        refused=subprocess.run([sys.executable,cli,"receive","--config",str(receiver),"--port","0",
                               "--bind","0.0.0.0"],capture_output=True,text=True,timeout=5)
        self.assertNotEqual(refused.returncode,0)
        self.assertEqual(refused.stdout,"")

    def test_sync_retry_and_repeat_receiver(self):
        self.directory.chmod(0o700)
        root=pathlib.Path(self.tmp.name)
        def config(name,extra):
            file=root/(name+".json")
            value=dict(ca=str(self.root/"ca.pem"),cert=str(self.root/f"{name}.pem"),key=str(self.root/f"{name}.key"),**extra)
            file.write_text(json.dumps(value))
            file.chmod(0o600)
            return file
        receiver=config("server",dict(directory=str(self.directory),database=str(self.db),
                                     peer_scopes={self.fingerprint("peer"):[["tenant-a","disk"]]}))
        sender=config("peer",dict(server_fingerprint=self.pin))
        cli=str(pathlib.Path(__file__).resolve().parents[1]/"replica_cli.py")
        source=root/"source.raw"
        source.write_bytes(b"first")
        state=root/"outbox.db"
        def sync(port,*extra):
            return subprocess.run([sys.executable,cli,"sync","--config",str(sender),"--host","127.0.0.1",
                                   "--port",str(port),"--tenant","tenant-a","--volume","disk",
                                   "--peer","node-b","--state",str(state),"--source",str(source),
                                   "--timeout","2",*extra],capture_output=True,text=True,timeout=5)
        with socket.socket() as closed:
            closed.bind(("127.0.0.1",0))
            failed=sync(closed.getsockname()[1])
            self.assertNotEqual(failed.returncode,0)
        with sqlite3.connect(state) as db:
            self.assertEqual(db.execute("SELECT generation FROM replica_source").fetchone(),(1,))
            self.assertEqual(db.execute("SELECT COUNT(*) FROM replica_ack").fetchone(),(0,))
        with subprocess.Popen([sys.executable,cli,"receive","--config",str(receiver),"--port","0",
                               "--timeout","8","--attempts","3"],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True) as process:
            try:
                self.assertTrue(select.select([process.stdout],[],[],5)[0])
                port=json.loads(process.stdout.readline())["port"]
                result=sync(port)
                self.assertEqual(result.returncode,0,result.stderr)
                self.assertEqual(json.loads(result.stdout)["generation"],1)
                skipped=sync(port)
                self.assertEqual(skipped.returncode,0,skipped.stderr)
                self.assertEqual(json.loads(skipped.stdout)["status"],"previously_acknowledged")
                source.write_bytes(b"second")
                result=sync(port)
                self.assertEqual(result.returncode,0,result.stderr)
                self.assertEqual(json.loads(result.stdout)["generation"],2)
                forced=sync(port,"--force")
                self.assertEqual(forced.returncode,0,forced.stderr)
                self.assertEqual(json.loads(forced.stdout)["generation"],2)
                out,err=process.communicate(timeout=10)
                self.assertEqual(process.returncode,0,err)
                self.assertEqual(json.loads(out),{"attempts":3,"succeeded":3})
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait()
        with sqlite3.connect(self.db) as db:
            self.assertEqual(current(db,"tenant-a","disk").generation,2)
            self.assertTrue(verify_current(db,self.directory,"tenant-a","disk"))

    def test_scope_pin_and_integrity_fail_closed(self):
        data=b"nova"
        self.transfer(data,self.manifest(data),peer="other",success=False)
        self.transfer(data,self.manifest(data,tenant="tenant-b"),success=False)
        self.transfer(data,self.manifest(data),pin="0"*64,success=False)
        self.transfer(data,self.manifest(data,sha="0"*64),success=False)
        self.transfer(data,self.manifest(data))
        self.transfer(b"evil",self.manifest(data),success=False)
        with sqlite3.connect(self.db) as db:
            self.assertIsNone(current(db,"tenant-b","disk"))
            self.assertTrue(verify_current(db,self.directory,"tenant-a","disk"))

if __name__=="__main__":
    unittest.main()


