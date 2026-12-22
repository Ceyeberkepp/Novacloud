"""Fresh multi-peer snapshot observations, not consensus or failover authority."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from contextlib import closing
import json
import os
import sqlite3
import sys
import time

from replica_cli import load_config, private_path
from replica_fanout import validate_peers
from replica_outbox import desired
from replica_transport import client_context, probe_replica, TransferError, _limits, _manifest


def observe(db,context,peers,tenant,volume,*,max_bytes=16*1024*1024,timeout=15):
    validate_peers(peers)
    _limits(max_bytes,timeout)
    manifest=desired(db,tenant,volume)
    if manifest is None:
        return {"status":"not_registered","promotion_authorized":False,"peers":[]}
    _manifest(manifest,max_bytes)
    started=time.monotonic()
    def one(p):
        try:
            answer=probe_replica(p["host"],p["port"],context,p["fingerprint"],manifest,
                                 max_bytes=max_bytes,timeout=timeout)
            state=answer["status"]
        except (TransferError,OSError,ValueError):
            state="unknown"
        return {"peer":p["peer"],"status":state}
    with ThreadPoolExecutor(max_workers=min(4,len(peers))) as pool:
        results=list(pool.map(one,peers))
    current=desired(db,tenant,volume)==manifest
    count=sum(r["status"]=="verified" for r in results)
    needed=len(peers)//2+1
    state=("superseded" if not current else "all_verified" if count==len(peers)
           else "majority_observed" if count>=needed else "insufficient_verified")
    return {"status":state,"manifest":manifest,"peers":results,"verified":count,
            "configured":len(peers),"majority_threshold":needed,
            "source_still_current":current,"duration_ms":round((time.monotonic()-started)*1000),
            "promotion_authorized":False}


def main(argv=None):
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ("config","state","tenant","volume"):
        parser.add_argument("--"+key,required=True)
    parser.add_argument("--max-bytes",type=int,default=16*1024*1024)
    parser.add_argument("--timeout",type=float,default=15)
    args=parser.parse_args(argv)
    try:
        if os.getuid()==0:
            raise ValueError("dedicated non-root operator required")
        config=load_config(args.config)
        db=private_path(args.state)
        private_path(db.parent,directory=True)
        context=client_context(config["ca"],config["cert"],config["key"])
        with closing(sqlite3.connect(db.as_uri()+"?mode=ro",uri=True)) as conn:
            result=observe(conn,context,config["peers"],args.tenant,args.volume,
                           max_bytes=args.max_bytes,timeout=args.timeout)
        print(json.dumps(result))
        return 0 if result["status"]=="all_verified" else 1
    except (OSError,ValueError,KeyError,TypeError,sqlite3.Error):
        print("Observation rejected.",file=sys.stderr)
        return 2


if __name__=="__main__":
    sys.exit(main())
