"""Explicit operator-only test CLI for the native replica peer protocol."""
import argparse
import hashlib
import json
import os
import re
from pathlib import Path
import socket
import sqlite3
from contextlib import closing
import stat
import sys

from replica_catalog import current,verify_current
from replica_recovery import recover as recover_replica
from replica_outbox import initialize_outbox,register,acknowledged,acknowledge
from replica_transport import client_context,server_context,send_replica,serve_once,TransferError,probe_replica


def private_path(path,directory=False):
    path=Path(path)
    if not path.is_absolute():
        raise ValueError("absolute paths required")
    info=path.lstat()
    if (not (stat.S_ISDIR(info.st_mode) if directory else stat.S_ISREG(info.st_mode))
        or info.st_uid!=os.getuid() or info.st_mode&0o077 or (not directory and info.st_nlink!=1)):
        raise ValueError("private operator-owned path required")
    return path


def load_config(path):
    path=private_path(path)
    with path.open("rb") as stream:
        data=stream.read(65537)
    if len(data)>65536:
        raise ValueError("configuration too large")
    value=json.loads(data)
    if not isinstance(value,dict):
        raise ValueError("invalid configuration")
    private_path(value["key"])
    for k in ("ca","cert"):
        if not Path(value[k]).is_absolute():
            raise ValueError("absolute certificate path required")
    return value


def _source(path,max_bytes):
    fd=os.open(path,os.O_RDONLY|os.O_NOFOLLOW|os.O_NONBLOCK)
    stream=os.fdopen(fd,"rb")
    try:
        info=os.fstat(fd)
        if not stat.S_ISREG(info.st_mode) or not 0<=info.st_size<=max_bytes:
            raise ValueError("invalid replica source")
        digest=hashlib.sha256()
        size=0
        while True:
            block=stream.read(1048576)
            if not block:
                break
            size+=len(block)
            if size>info.st_size:
                raise ValueError("source changed")
            digest.update(block)
        after=os.fstat(fd)
        if size!=info.st_size or (info.st_size,info.st_mtime_ns,info.st_ctime_ns)!=(after.st_size,after.st_mtime_ns,after.st_ctime_ns):
            raise ValueError("source changed")
        stream.seek(0)
        return stream,size,digest.hexdigest()
    except BaseException:
        stream.close()
        raise


def private_database(value):
    db=Path(value)
    private_path(db.parent,directory=True)
    if not db.is_absolute():
        raise ValueError("absolute database path required")
    try:
        fd=os.open(db,os.O_WRONLY|os.O_CREAT|os.O_EXCL|os.O_NOFOLLOW,0o600)
        os.close(fd)
    except FileExistsError:
        pass
    return private_path(db)


def receive(args,config):
    directory=private_path(config["directory"],directory=True)
    db=private_database(config["database"])
    scopes={}
    for fingerprint,entries in config["peer_scopes"].items():
        if not re.fullmatch(r"[0-9a-f]{64}",fingerprint) or not isinstance(entries,list) or not entries:
            raise ValueError("invalid peer scope")
        if any(not isinstance(entry,list) or len(entry)!=2 or
               any(not isinstance(value,str) or not re.fullmatch(r"[a-z0-9][a-z0-9-]{0,62}",value) for value in entry)
               for entry in entries):
            raise ValueError("invalid permitted volume")
        scopes[fingerprint]={tuple(entry) for entry in entries}
    context=server_context(config["ca"],config["cert"],config["key"])
    if args.bind not in ("127.0.0.1","::1") and not args.allow_network:
        raise ValueError("explicit --allow-network required for non-loopback bind")
    family=socket.AF_INET6 if ":" in args.bind else socket.AF_INET
    with socket.socket(family,socket.SOCK_STREAM) as listener:
        listener.bind((args.bind,args.port))
        listener.listen(1)
        print(json.dumps({"ready":True,"port":listener.getsockname()[1]}),flush=True)
        successes=0
        for _ in range(args.attempts):
            successes+=int(serve_once(listener,context,scopes,db,directory,max_bytes=args.max_bytes,timeout=args.timeout))
        if args.attempts!=1:
            print(json.dumps({"attempts":args.attempts,"succeeded":successes}),flush=True)
    return 0 if successes==args.attempts else 1


def send(args,config):
    context=client_context(config["ca"],config["cert"],config["key"])
    stream,size,digest=_source(args.source,args.max_bytes)
    with stream:
        manifest=dict(version=1,tenant=args.tenant,volume=args.volume,generation=args.generation,
                      size=size,sha256=digest)
        receipt=send_replica(args.host,args.port,context,config["server_fingerprint"],manifest,stream,
                             max_bytes=args.max_bytes,timeout=args.timeout)
    print(json.dumps(receipt),flush=True)
    return 0


def sync(args,config):
    """Replicate the current immutable operator snapshot, retaining retry intent."""
    context=client_context(config["ca"],config["cert"],config["key"])
    pin=config["server_fingerprint"]
    if not re.fullmatch(r"[0-9a-f]{64}",pin) or not re.fullmatch(r"[a-z0-9][a-z0-9-]{0,62}",args.peer):
        raise ValueError("invalid peer identity")
    db=private_database(args.state)
    with closing(sqlite3.connect(db,timeout=5)) as connection:
        initialize_outbox(connection)
        stream,size,digest=_source(args.source,args.max_bytes)
        with stream:
            manifest=register(connection,args.tenant,args.volume,size,digest)
            if not args.force and acknowledged(connection,manifest,args.peer,pin):
                print(json.dumps({"status":"previously_acknowledged","generation":manifest["generation"],
                                  "size":size,"sha256":digest}),flush=True)
                return 0
            receipt=send_replica(args.host,args.port,context,pin,manifest,stream,
                                 max_bytes=args.max_bytes,timeout=args.timeout)
            if not acknowledge(connection,manifest,args.peer,pin,receipt):
                print(json.dumps({"status":"superseded","generation":manifest["generation"]}),flush=True)
                return 1
    print(json.dumps({"status":"acknowledged",**receipt}),flush=True)
    return 0


def probe(args,config):
    context=client_context(config["ca"],config["cert"],config["key"])
    manifest=dict(version=1,tenant=args.tenant,volume=args.volume,generation=args.generation,
                  size=args.size,sha256=args.sha256)
    result=probe_replica(args.host,args.port,context,config["server_fingerprint"],manifest,
                         max_bytes=args.max_bytes,timeout=args.timeout)
    print(json.dumps(result),flush=True)
    return 0 if result["status"]=="verified" else 1


def inspect(args):
    """Revalidate an existing receipt without changing the catalog."""
    directory=private_path(args.directory,directory=True)
    db=private_path(args.database)
    private_path(db.parent,directory=True)
    with closing(sqlite3.connect(db.as_uri()+"?mode=ro",uri=True)) as connection:
        # Keep a consistent SQLite snapshot across metadata and verification.
        connection.execute("BEGIN")
        receipt=current(connection,args.tenant,args.volume)
        verified=receipt is not None and verify_current(connection,directory,args.tenant,args.volume)
        if receipt is None:
            print(json.dumps({"status":"not_present"}))
            return 1
        print(json.dumps({"status":"verified" if verified else "corrupt",
                          "generation":receipt.generation,"size":receipt.size,"sha256":receipt.sha256}))
        return 0 if verified else 1


def recover(args):
    directory=private_path(args.directory,directory=True)
    output=private_path(args.output_directory,directory=True)
    db=private_path(args.database)
    private_path(db.parent,directory=True)
    with closing(sqlite3.connect(db.as_uri()+"?mode=ro",uri=True)) as connection:
        connection.execute("BEGIN")
        result=recover_replica(connection,directory,args.tenant,args.volume,args.generation,
                               args.size,args.sha256,output,args.name)
    print(json.dumps(result),flush=True)
    return 0


def main(argv=None):
    parser=argparse.ArgumentParser(description=__doc__)
    sub=parser.add_subparsers(dest="command",required=True)
    for name in ("receive","send","sync","probe"):
        p=sub.add_parser(name)
        p.add_argument("--config",required=True)
        p.add_argument("--max-bytes",type=int,default=16*1024*1024)
        p.add_argument("--timeout",type=float,default=15)
        p.add_argument("--port",type=int,required=True)
        if name=="receive":
            p.add_argument("--bind",default="127.0.0.1")
            p.add_argument("--allow-network",action="store_true")
            p.add_argument("--attempts",type=int,default=1)
        else:
            p.add_argument("--host",required=True)
            p.add_argument("--tenant",required=True)
            p.add_argument("--volume",required=True)
            if name in ("send","probe"):
                p.add_argument("--generation",type=int,required=True)
            else:
                p.add_argument("--state",required=True)
                p.add_argument("--peer",required=True)
                p.add_argument("--force",action="store_true")
            if name=="probe":
                p.add_argument("--size",type=int,required=True)
                p.add_argument("--sha256",required=True)
            else:
                p.add_argument("--source",required=True)
    p=sub.add_parser("inspect",help="verify a stored replica and its receipt")
    p.add_argument("--database",required=True)
    p.add_argument("--directory",required=True)
    p.add_argument("--tenant",required=True)
    p.add_argument("--volume",required=True)
    p=sub.add_parser("recover",help="recover an exact replica to a new offline image")
    for option in ("database","directory","tenant","volume","sha256","output-directory","name"):
        p.add_argument("--"+option,required=True)
    p.add_argument("--generation",type=int,required=True)
    p.add_argument("--size",type=int,required=True)
    args=parser.parse_args(argv)
    try:
        if os.getuid()==0:
            raise ValueError("run as a dedicated non-root operator")
        if args.command=="inspect":
            return inspect(args)
        if args.command=="recover":
            return recover(args)
        if not 0<=args.port<=65535 or (args.command!="receive" and not args.port):
            raise ValueError("invalid port")
        if not 1<=args.max_bytes<=2**30 or not 0<args.timeout<=120:
            raise ValueError("invalid transfer limits")
        if args.command=="receive" and not 1<=args.attempts<=100:
            raise ValueError("invalid receiver attempt limit")
        config=load_config(args.config)
        return {"receive":receive,"send":send,"sync":sync,"probe":probe}[args.command](args,config)
    except (OSError,ValueError,KeyError,TypeError,TransferError,sqlite3.Error):
        print("Replica operation rejected; check operator configuration and local logs.",file=sys.stderr)
        return 1


if __name__=="__main__":
    sys.exit(main())

