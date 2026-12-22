"""Operator-only recovery staging candidate report; never authorizes failover."""
import argparse
from contextlib import closing
import json
import os
import sqlite3
import sys

from replica_cli import load_config,private_path
from replica_cluster_health import observe
from replica_outbox import _id
from replica_transport import client_context
from placement import Capacity,choose_node


def recommend(db,tenant,workload,observation):
    _id(tenant,workload)
    # One read transaction across admission state and allocation counts.
    db.execute("BEGIN")
    try:
        row=db.execute("""SELECT node,cpu,memory,storage,state,generation FROM controller_workloads
                          WHERE tenant=? AND id=?""",(tenant,workload)).fetchone()
        if row is None or row[4] in ("deleting","deleted"):
            raise ValueError("unknown or deleting workload")
        source,cpu,memory,storage,state,generation=row
        nodes=db.execute("""SELECT n.id,n.cpu-COALESCE(SUM(w.cpu),0),
                            n.memory-COALESCE(SUM(w.memory),0),n.storage-COALESCE(SUM(w.storage),0),n.enabled
                            FROM controller_nodes n LEFT JOIN controller_workloads w
                            ON w.node=n.id AND w.state!='deleted' GROUP BY n.id""").fetchall()
        verified={r["peer"] for r in observation["peers"] if r["status"]=="verified"}
        candidates=[Capacity(n[0],max(0,n[1]),max(0,n[2]),max(0,n[3]),bool(n[4]))
                    for n in nodes if n[0]!=source and n[0] in verified]
        valid=(observation.get("source_still_current") is True and
               observation.get("manifest",{}).get("tenant")==tenant)
        target=choose_node(candidates,cpu,memory,storage) if valid else None
        return {"tenant":tenant,"workload":workload,"workload_generation":generation,
                "controller_state":state,"source_node":source,
                "candidate":None if target is None else target.node,
                "status":"staging_candidate" if target else "no_candidate",
                "promotion_authorized":False,"capacity_reserved":False,
                "fencing_verified":False,"replica_observation":observation}
    finally:
        db.rollback()


def open_readonly(path):
    db=private_path(path)
    private_path(db.parent,directory=True)
    return sqlite3.connect(db.as_uri()+"?mode=ro",uri=True)


def main(argv=None):
    p=argparse.ArgumentParser(description=__doc__)
    for key in ("config","state","controller","tenant","workload","volume"):
        p.add_argument("--"+key,required=True)
    p.add_argument("--max-bytes",type=int,default=16*1024*1024)
    p.add_argument("--timeout",type=float,default=15)
    args=p.parse_args(argv)
    try:
        if os.getuid()==0:
            raise ValueError("dedicated non-root operator required")
        config=load_config(args.config)
        context=client_context(config["ca"],config["cert"],config["key"])
        _id(args.tenant,args.workload,args.volume)
        with closing(open_readonly(args.state)) as state,closing(open_readonly(args.controller)) as controller:
            observation=observe(state,context,config["peers"],args.tenant,args.volume,
                                max_bytes=args.max_bytes,timeout=args.timeout)
            report=recommend(controller,args.tenant,args.workload,observation)
        print(json.dumps(report))
        return 0 if report["candidate"] is not None else 1
    except (OSError,ValueError,TypeError,KeyError,sqlite3.Error):
        print("Recovery candidate report rejected.",file=sys.stderr)
        return 2


if __name__=="__main__":
    sys.exit(main())
