"""Bounded one-shot replication of an immutable snapshot to distinct peers."""
import argparse
from contextlib import closing
import json
import os
import re
import sqlite3
import sys

from replica_cli import load_config, private_database, _source
from replica_outbox import initialize_outbox, register, desired, acknowledged, acknowledge
from replica_transport import client_context, send_replica, TransferError, _limits

_ID=re.compile(r"[a-z0-9][a-z0-9-]{0,62}")
_HASH=re.compile(r"[0-9a-f]{64}")


def validate_peers(peers):
    if not isinstance(peers,list) or not 1<=len(peers)<=8:
        raise ValueError("configure one to eight peers")
    ids,pins,endpoints=set(),set(),set()
    for p in peers:
        if not isinstance(p,dict) or set(p)!={"peer","host","port","fingerprint"}:
            raise ValueError("invalid peer specification")
        name,host,port,pin=(p[k] for k in ("peer","host","port","fingerprint"))
        if (not isinstance(name,str) or not _ID.fullmatch(name) or
            not isinstance(host,str) or not 1<=len(host)<=253 or any(c.isspace() for c in host) or
            type(port) is not int or not 1<=port<=65535 or
            not isinstance(pin,str) or not _HASH.fullmatch(pin)):
            raise ValueError("invalid peer identity or endpoint")
        if name in ids or pin in pins or (host.lower(),port) in endpoints:
            raise ValueError("duplicate peer identity or endpoint")
        ids.add(name)
        pins.add(pin)
        endpoints.add((host.lower(),port))
    return peers


def fanout(db,source,context,peers,tenant,volume,*,max_bytes=16*1024*1024,timeout=15,force=False):
    validate_peers(peers)
    _limits(max_bytes,timeout)
    initialize_outbox(db)
    stream,size,digest=_source(source,max_bytes)
    results=[]
    with stream:
        manifest=register(db,tenant,volume,size,digest)
        for p in peers:
            name,pin=p["peer"],p["fingerprint"]
            if desired(db,tenant,volume)!=manifest:
                state="superseded"
            elif not force and acknowledged(db,manifest,name,pin):
                state="previously_acknowledged"
            else:
                try:
                    stream.seek(0)
                    receipt=send_replica(p["host"],p["port"],context,pin,manifest,stream,
                                         max_bytes=max_bytes,timeout=timeout)
                    state="acknowledged" if acknowledge(db,manifest,name,pin,receipt) else "superseded"
                except (OSError,ValueError,TransferError):
                    state="transfer_failed"
            results.append({"peer":name,"status":state})
    still_current=desired(db,tenant,volume)==manifest
    complete=still_current and all(r["status"] in ("acknowledged","previously_acknowledged") for r in results)
    return {"complete":complete,"generation":manifest["generation"],"size":size,"sha256":digest,
            "source_still_current":still_current,"remote_health":"unknown","peers":results}


def main(argv=None):
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ("config","state","source","tenant","volume"):
        parser.add_argument("--"+name,required=True)
    parser.add_argument("--max-bytes",type=int,default=16*1024*1024)
    parser.add_argument("--timeout",type=float,default=15)
    parser.add_argument("--force",action="store_true")
    args=parser.parse_args(argv)
    try:
        if os.getuid()==0:
            raise ValueError("run as a dedicated non-root operator")
        config=load_config(args.config)
        validate_peers(config["peers"])
        _limits(args.max_bytes,args.timeout)
        context=client_context(config["ca"],config["cert"],config["key"])
        with closing(sqlite3.connect(private_database(args.state),timeout=5)) as db:
            result=fanout(db,args.source,context,config["peers"],args.tenant,args.volume,
                          max_bytes=args.max_bytes,timeout=args.timeout,force=args.force)
        print(json.dumps(result))
        return 0 if result["complete"] else 1
    except (OSError,ValueError,TypeError,KeyError,OverflowError,sqlite3.Error):
        print("Fanout rejected; check operator configuration.",file=sys.stderr)
        return 2


if __name__=="__main__":
    sys.exit(main())
