"""NovaCloud prototype peer-to-peer replica transfer over mutual TLS.

One connection, one authenticated immutable-generation upload. No listener
is enabled implicitly; the operator supplies certificates, peer scopes,
a private listening socket, catalog database and destination directory.
"""
from contextlib import closing
from pathlib import Path
import secrets
import hashlib
import hmac
import json
import re
import socket
import sqlite3
import ssl
import struct
import time

from replica_catalog import initialize_catalog,publish,current,verify_current

_ID=re.compile(r"[a-z0-9][a-z0-9-]{0,62}")
_HASH=re.compile(r"[0-9a-f]{64}")
_MAX_HEADER=4096
_DEFAULT_MAX=16*1024*1024


class TransferError(RuntimeError):
    pass


def server_context(ca,cert,key):
    ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.minimum_version=ssl.TLSVersion.TLSv1_2
    ctx.verify_flags |= ssl.VERIFY_X509_STRICT
    ctx.verify_mode=ssl.CERT_REQUIRED
    ctx.load_verify_locations(cafile=ca)
    ctx.load_cert_chain(cert,key)
    return ctx


def client_context(ca,cert,key):
    ctx=ssl.create_default_context(ssl.Purpose.SERVER_AUTH,cafile=ca)
    ctx.minimum_version=ssl.TLSVersion.TLSv1_2
    ctx.verify_flags |= ssl.VERIFY_X509_STRICT
    ctx.load_cert_chain(cert,key)
    return ctx


def _limits(max_bytes,timeout):
    if type(max_bytes) is not int or not 1<=max_bytes<=2**30:
        raise ValueError("invalid transfer size limit")
    if type(timeout) not in (int,float) or not 0<timeout<=120:
        raise ValueError("invalid transfer timeout")


def _manifest(value,max_bytes):
    if not isinstance(value,dict) or set(value)!={"version","tenant","volume","generation","size","sha256"}:
        raise ValueError("invalid transfer manifest")
    if type(value["version"]) is not int or value["version"]!=1:
        raise ValueError("unsupported protocol")
    if any(not isinstance(value[k],str) or not _ID.fullmatch(value[k]) for k in ("tenant","volume")):
        raise ValueError("invalid volume identity")
    if type(value["generation"]) is not int or not 0<=value["generation"]<2**63:
        raise ValueError("invalid generation")
    if type(value["size"]) is not int or not 0<=value["size"]<=max_bytes:
        raise ValueError("invalid replica size")
    if not isinstance(value["sha256"],str) or not _HASH.fullmatch(value["sha256"]):
        raise ValueError("invalid checksum")
    return value


def _timeout(sock,deadline):
    remaining=deadline-time.monotonic()
    if remaining<=0:
        raise TimeoutError("replica transfer deadline")
    sock.settimeout(remaining)


def _recv(sock,n,deadline):
    _timeout(sock,deadline)
    return sock.recv(n)


def _exact(sock,n,deadline):
    data=bytearray()
    while len(data)<n:
        chunk=_recv(sock,n-len(data),deadline)
        if not chunk:
            raise TransferError("truncated replica protocol")
        data.extend(chunk)
    return bytes(data)


def _send(sock,data,deadline):
    _timeout(sock,deadline)
    sock.sendall(data)


def _send_frame(sock,obj,deadline):
    data=json.dumps(obj,separators=(",",":"),ensure_ascii=True).encode("ascii")
    if not 0<len(data)<=_MAX_HEADER:
        raise TransferError("invalid frame size")
    _send(sock,struct.pack("!I",len(data))+data,deadline)


def _object(pairs):
    value={}
    for k,v in pairs:
        if k in value:
            raise ValueError("duplicate manifest field")
        value[k]=v
    return value


def _read_frame(sock,deadline):
    size=struct.unpack("!I",_exact(sock,4,deadline))[0]
    if not 0<size<=_MAX_HEADER:
        raise TransferError("invalid frame size")
    return json.loads(_exact(sock,size,deadline),object_pairs_hook=_object)


def _fingerprint(sock):
    cert=sock.getpeercert(binary_form=True)
    if not cert:
        raise TransferError("peer certificate required")
    return hashlib.sha256(cert).hexdigest()


class _Body:
    def __init__(self,sock,size,deadline):
        self.sock=sock
        self.remaining=size
        self.deadline=deadline
        self.digest=hashlib.sha256()

    def read(self,n):
        if n<=0 or not self.remaining:
            return b""
        chunk=_recv(self.sock,min(n,self.remaining,1048576),self.deadline)
        if not chunk:
            raise TransferError("truncated replica body")
        self.remaining-=len(chunk)
        self.digest.update(chunk)
        return chunk


def _probe_result(db_path,directory,m):
    """Read-only, point-in-time observation of an exact immutable replica."""
    with closing(sqlite3.connect(Path(db_path).resolve().as_uri()+"?mode=ro",uri=True)) as db:
        db.execute("BEGIN")
        receipt=current(db,m["tenant"],m["volume"])
        if receipt is None:
            return "not_present"
        if (receipt.generation,receipt.size,receipt.sha256)!=(m["generation"],m["size"],m["sha256"]):
            return "mismatch"
        return "verified" if verify_current(db,directory,m["tenant"],m["volume"]) else "corrupt"


def probe_replica(host,port,context,server_fingerprint,manifest,*,max_bytes=_DEFAULT_MAX,timeout=15):
    """Request fresh, scoped verification; never grants ownership/fencing."""
    _limits(max_bytes,timeout)
    m=_manifest(manifest,max_bytes)
    if not context.check_hostname or context.verify_mode!=ssl.CERT_REQUIRED:
        raise ValueError("verified TLS server name required")
    if not isinstance(server_fingerprint,str) or not _HASH.fullmatch(server_fingerprint):
        raise ValueError("invalid server fingerprint")
    nonce=secrets.token_hex(32)
    deadline=time.monotonic()+timeout
    try:
        with socket.create_connection((host,port),timeout=timeout) as raw:
            _timeout(raw,deadline)
            with context.wrap_socket(raw,server_hostname=host) as peer:
                if not hmac.compare_digest(_fingerprint(peer),server_fingerprint):
                    raise TransferError("unexpected replica server certificate")
                _send_frame(peer,{"operation":"probe","manifest":m,"nonce":nonce},deadline)
                response=_read_frame(peer,deadline)
    except (OSError,ValueError,RecursionError) as exc:
        raise TransferError("replica probe failed") from exc
    if (not isinstance(response,dict) or set(response)!={"nonce","status"} or response["nonce"]!=nonce
        or response["status"] not in ("verified","not_present","mismatch","corrupt")):
        raise TransferError("invalid probe response")
    return {"status":response["status"],"generation":m["generation"],"size":m["size"],"sha256":m["sha256"]}


def serve_once(listener,context,peer_scopes,db_path,directory,*,max_bytes=_DEFAULT_MAX,timeout=15):
    """Handle exactly one peer, returning True only after a receipt was sent.

    peer_scopes maps SHA-256 DER leaf certificate fingerprints to exact
    (tenant, volume) pairs. The listening socket is owned by the caller.
    """
    _limits(max_bytes,timeout)
    if context.verify_mode!=ssl.CERT_REQUIRED:
        raise ValueError("mutual TLS required")
    listener.settimeout(timeout)
    try:
        raw,_=listener.accept()
    except TimeoutError:
        return False
    deadline=time.monotonic()+timeout
    with raw:
        try:
            _timeout(raw,deadline)
            with context.wrap_socket(raw,server_side=True) as peer:
                try:
                    scope=peer_scopes.get(_fingerprint(peer))
                    if scope is None:
                        raise TransferError("unauthorized peer")
                    frame=_read_frame(peer,deadline)
                    if isinstance(frame,dict) and frame.get("operation")=="probe":
                        if (set(frame)!={"operation","manifest","nonce"} or
                            not isinstance(frame["nonce"],str) or not _HASH.fullmatch(frame["nonce"])):
                            raise ValueError("invalid probe")
                        m=_manifest(frame["manifest"],max_bytes)
                        if (m["tenant"],m["volume"]) not in scope:
                            raise TransferError("unauthorized volume")
                        status=_probe_result(db_path,directory,m)
                        _send_frame(peer,{"nonce":frame["nonce"],"status":status},deadline)
                        return True
                    m=_manifest(frame,max_bytes)
                    if (m["tenant"],m["volume"]) not in scope:
                        raise TransferError("unauthorized volume")
                    body=_Body(peer,m["size"],deadline)
                    with closing(sqlite3.connect(db_path,timeout=min(timeout,5))) as db:
                        initialize_catalog(db)
                        receipt=publish(db,directory,m["tenant"],m["volume"],m["generation"],
                                        body,m["size"],m["sha256"])
                    # Idempotent publication may not consume the incoming body.
                    while body.remaining:
                        body.read(1048576)
                    if not hmac.compare_digest(body.digest.hexdigest(),m["sha256"]):
                        raise TransferError("replica body checksum mismatch")
                    _send_frame(peer,{"ok":True,"generation":receipt.generation,
                                     "size":receipt.size,"sha256":receipt.sha256},deadline)
                    return True
                except (OSError,ValueError,TransferError,sqlite3.Error,RecursionError):
                    try:
                        _send_frame(peer,{"ok":False,"error":"replica rejected"},deadline)
                    except (OSError,TransferError):
                        pass
                    return False
        except (OSError,TransferError):
            return False


def send_replica(host,port,context,server_fingerprint,manifest,source,*,max_bytes=_DEFAULT_MAX,timeout=15):
    """Send one manifest and binary stream; require server identity and receipt."""
    _limits(max_bytes,timeout)
    if not context.check_hostname or context.verify_mode!=ssl.CERT_REQUIRED:
        raise ValueError("verified TLS server name required")
    if not isinstance(server_fingerprint,str) or not _HASH.fullmatch(server_fingerprint):
        raise ValueError("invalid server fingerprint")
    m=_manifest(manifest,max_bytes)
    if m["size"]==0 and source.read(1)!=b"":
        raise ValueError("source exceeds declared size")
    deadline=time.monotonic()+timeout
    try:
        with socket.create_connection((host,port),timeout=timeout) as raw:
            _timeout(raw,deadline)
            with context.wrap_socket(raw,server_hostname=host) as peer:
                if not hmac.compare_digest(_fingerprint(peer),server_fingerprint):
                    raise TransferError("unexpected replica server certificate")
                _send_frame(peer,m,deadline)
                remaining=m["size"]
                while remaining:
                    block=source.read(min(remaining,1048576))
                    if not isinstance(block,bytes) or not block or len(block)>remaining:
                        raise TransferError("invalid source length")
                    remaining-=len(block)
                    if not remaining and source.read(1)!=b"":
                        raise TransferError("source exceeds declared size")
                    _send(peer,block,deadline)
                receipt=_read_frame(peer,deadline)
    except (OSError,ValueError,RecursionError) as exc:
        raise TransferError("replica transfer failed") from exc
    return _validate_receipt(receipt,m)


def _validate_receipt(receipt,manifest):
    expected={"ok":True,"generation":manifest["generation"],
              "size":manifest["size"],"sha256":manifest["sha256"]}
    if (not isinstance(receipt,dict) or receipt!=expected or receipt.get("ok") is not True
        or type(receipt.get("generation")) is not int or type(receipt.get("size")) is not int):
        raise TransferError("replica rejected or invalid receipt")
    return receipt

