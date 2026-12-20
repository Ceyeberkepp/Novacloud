"""Read-only offline inventory and integrity audit of a receiver catalog."""
import argparse
from contextlib import closing
import json
import os
import re
import sqlite3
import stat
import sys

from replica_catalog import Receipt,_verify_receipt
from replica_cli import private_path

_FILE=re.compile(r"replica-[0-9a-f]{32}\.replica")
_TEMP=re.compile(r"\.replica-[a-zA-Z0-9_-]+")


def audit(db,directory,*,max_entries=1000,max_bytes=2**30):
    """Require a quiesced receiver. No mutation, repair, or deletion."""
    if type(max_entries) is not int or not 1<=max_entries<=10000:
        raise ValueError("invalid entry limit")
    if type(max_bytes) is not int or not 1<=max_bytes<=2**40:
        raise ValueError("invalid byte budget")
    rows=db.execute("""SELECT tenant,volume,generation,size,sha256,filename
                       FROM local_replica_catalog ORDER BY tenant,volume LIMIT ?""",
                    (max_entries+1,)).fetchall()
    if len(rows)>max_entries:
        raise ValueError("catalog entry limit exceeded")
    entries={}
    with os.scandir(directory) as scan:
        for entry in scan:
            if len(entries)>=max_entries:
                raise ValueError("directory entry limit exceeded")
            entries[entry.name]=entry.stat(follow_symlinks=False)
    known=set()
    results=[]
    budget=max_bytes
    for tenant,volume,generation,size,digest,filename in rows:
        known.add(filename)
        info=entries.get(filename)
        if not isinstance(filename,str) or not _FILE.fullmatch(filename):
            state="invalid_filename"
        elif info is None:
            state="missing"
        elif (not stat.S_ISREG(info.st_mode) or info.st_nlink!=1
              or info.st_uid!=os.getuid() or info.st_mode&0o077):
            state="unsafe_file"
        elif (type(size) is not int or size<0 or info.st_size!=size or
              not isinstance(digest,str) or not re.fullmatch(r"[0-9a-f]{64}",digest)):
            state="corrupt"
        elif size>budget:
            state="not_verified_budget"
        else:
            budget-=size
            state="verified" if _verify_receipt(directory,Receipt(generation,size,digest,filename)) else "corrupt"
        results.append({"tenant":tenant,"volume":volume,"generation":generation,
                        "size":size,"filename":filename,"status":state})
    unreferenced=[]
    for filename,info in sorted(entries.items()):
        if filename in known:
            continue
        if not stat.S_ISREG(info.st_mode) or info.st_nlink!=1:
            kind="unsafe_entry"
        elif _FILE.fullmatch(filename):
            kind="unreferenced_replica"
        elif _TEMP.fullmatch(filename):
            kind="staging_candidate"
        else:
            kind="unexpected_entry"
        unreferenced.append({"filename":filename,"size":info.st_size,"status":kind})
    return {"complete":all(r["status"]=="verified" for r in results),
            "catalog":results,"unreferenced":unreferenced,
            "bytes_budget_used":max_bytes-budget,"quiescence":"operator_required"}


def main(argv=None):
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--database",required=True)
    parser.add_argument("--directory",required=True)
    parser.add_argument("--max-entries",type=int,default=1000)
    parser.add_argument("--max-bytes",type=int,default=2**30)
    parser.add_argument("--receiver-stopped",action="store_true",required=True)
    args=parser.parse_args(argv)
    try:
        if os.getuid()==0:
            raise ValueError("run as dedicated non-root operator")
        directory=private_path(args.directory,directory=True)
        db=private_path(args.database)
        private_path(db.parent,directory=True)
        with closing(sqlite3.connect(db.as_uri()+"?mode=ro",uri=True)) as connection:
            connection.execute("BEGIN")
            result=audit(connection,directory,max_entries=args.max_entries,max_bytes=args.max_bytes)
        print(json.dumps(result))
        return 0 if result["complete"] and not result["unreferenced"] else 1
    except (OSError,ValueError,sqlite3.Error):
        print("Offline audit rejected or limit exceeded.",file=sys.stderr)
        return 2


if __name__=="__main__":
    sys.exit(main())
