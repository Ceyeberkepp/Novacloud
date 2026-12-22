"""Single-controller capacity hold for offline staging only, not fencing."""
import argparse
from contextlib import closing
import json
import os
import secrets
import sqlite3
import sys

from controller_store import initialize,transaction,node_capacity,_id
from replica_cli import private_path


def hold(db,tenant,workload,target,expected_generation):
    for value in (tenant,workload,target):
        _id(value)
    if type(expected_generation) is not int or not 0<=expected_generation<2**63:
        raise ValueError("invalid workload generation")
    with transaction(db):
        row=db.execute("""SELECT node,cpu,memory,storage,state,generation FROM controller_workloads
                          WHERE tenant=? AND id=?""",(tenant,workload)).fetchone()
        if (row is None or row[4] in ("deleting","deleted") or row[5]!=expected_generation
            or target==row[0]):
            raise ValueError("invalid or superseded recovery request")
        old=db.execute("""SELECT token,generation,source,target FROM controller_recovery_holds
                          WHERE tenant=? AND workload=?""",(tenant,workload)).fetchone()
        if old:
            if old[1:]!=(expected_generation,row[0],target):
                raise ValueError("existing hold requires explicit release")
            return old[0]
        available=next((n for n in node_capacity(db) if n.node==target),None)
        if (available is None or not available.enabled or any(f<r for f,r in zip(
            (available.cpu_millis,available.memory_mib,available.storage_mib),row[1:4]))):
            raise ValueError("insufficient recovery capacity")
        token=secrets.token_hex(32)
        db.execute("INSERT INTO controller_recovery_holds VALUES(?,?,?,?,?,?,?,?,?)",
                   (tenant,workload,token,expected_generation,row[0],target,*row[1:4]))
        return token


def release(db,tenant,workload,token):
    # Token prevents an old release request from deleting a newer hold.
    for value in (tenant,workload,token):
        _id(value)
    with transaction(db):
        result=db.execute("""DELETE FROM controller_recovery_holds
                             WHERE tenant=? AND workload=? AND token=?""",(tenant,workload,token))
        return result.rowcount==1


def main(argv=None):
    parser=argparse.ArgumentParser(description=__doc__)
    sub=parser.add_subparsers(dest="command",required=True)
    for name in ("hold","release"):
        p=sub.add_parser(name)
        for key in ("controller","tenant","workload"):
            p.add_argument("--"+key,required=True)
        if name=="hold":
            p.add_argument("--target",required=True)
            p.add_argument("--generation",required=True,type=int)
        else:
            p.add_argument("--token",required=True)
            p.add_argument("--staging-cleaned",action="store_true",required=True)
    args=parser.parse_args(argv)
    try:
        if os.getuid()==0:
            raise ValueError("dedicated operator required")
        path=private_path(args.controller)
        private_path(path.parent,directory=True)
        with closing(sqlite3.connect(path,timeout=5)) as db:
            initialize(db)
            if args.command=="hold":
                token=hold(db,args.tenant,args.workload,args.target,args.generation)
                result={"status":"capacity_held","token":token,"promotion_authorized":False}
            else:
                if not release(db,args.tenant,args.workload,args.token):
                    raise ValueError("hold not found")
                result={"status":"released","promotion_authorized":False}
        print(json.dumps(result))
        return 0
    except (OSError,ValueError,sqlite3.Error):
        print("Recovery capacity operation rejected.",file=sys.stderr)
        return 1


if __name__=="__main__":
    sys.exit(main())
