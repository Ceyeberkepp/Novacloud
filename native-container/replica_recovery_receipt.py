"""Export a historical exact receipt and use a trusted offline copy for recovery."""
import argparse
from contextlib import closing
import json
import os
import sqlite3
import sys

from replica_cli import private_path
from replica_outbox import desired,acknowledged,_id,_hash
from replica_transport import _manifest
from replica_recovery import recover


def export_receipt(db,tenant,volume,peer,pin):
    _id(tenant,volume,peer)
    _hash(pin)
    # A single SQLite snapshot across the desired and acknowledged rows.
    db.execute("BEGIN")
    try:
        m=desired(db,tenant,volume)
        if m is None or not acknowledged(db,m,peer,pin):
            raise ValueError("no exact historical receipt")
        return parse_receipt({"format":"nova-recovery-receipt-v1",
                              "manifest":m,"peer":peer,"fingerprint":pin})
    finally:
        db.rollback()


def parse_receipt(value):
    if (not isinstance(value,dict) or set(value)!={"format","manifest","peer","fingerprint"}
        or value["format"]!="nova-recovery-receipt-v1"):
        raise ValueError("invalid receipt format")
    _manifest(value["manifest"],2**30)
    _id(value["peer"])
    _hash(value["fingerprint"])
    return value


def open_readonly(path):
    db=private_path(path)
    private_path(db.parent,directory=True)
    return sqlite3.connect(db.as_uri()+"?mode=ro",uri=True)


def load_receipt(path):
    path=private_path(path)
    with path.open("rb") as stream:
        blob=stream.read(4097)
    if len(blob)>4096:
        raise ValueError("receipt too large")
    from replica_transport import _object
    return parse_receipt(json.loads(blob,object_pairs_hook=_object))


def main(argv=None):
    parser=argparse.ArgumentParser(description=__doc__)
    sub=parser.add_subparsers(dest="command",required=True)
    p=sub.add_parser("export")
    for key in ("state","tenant","volume","peer","fingerprint"):
        p.add_argument("--"+key,required=True)
    p=sub.add_parser("restore")
    for key in ("receipt","database","directory","output-directory","name","peer","fingerprint"):
        p.add_argument("--"+key,required=True)
    args=parser.parse_args(argv)
    try:
        if os.getuid()==0:
            raise ValueError("dedicated non-root operator required")
        if args.command=="export":
            with closing(open_readonly(args.state)) as db:
                result=export_receipt(db,args.tenant,args.volume,args.peer,args.fingerprint)
        else:
            value=load_receipt(args.receipt)
            # Check against independent receiver identity configuration.
            if (value["peer"],value["fingerprint"])!=(args.peer,args.fingerprint):
                raise ValueError("receipt peer mismatch")
            m=value["manifest"]
            directory=private_path(args.directory,directory=True)
            output=private_path(args.output_directory,directory=True)
            if os.path.samefile(directory,output):
                raise ValueError("separate output directory required")
            with closing(open_readonly(args.database)) as db:
                db.execute("BEGIN")
                result=recover(db,directory,m["tenant"],m["volume"],m["generation"],
                               m["size"],m["sha256"],output,args.name)
        print(json.dumps(result))
        return 0
    except (OSError,ValueError,TypeError,KeyError,RecursionError,sqlite3.Error):
        print("Recovery receipt operation rejected.",file=sys.stderr)
        return 1


if __name__=="__main__":
    sys.exit(main())
