"""Read-only source receipt status; never reports live peer health."""
import argparse
from contextlib import closing
import json
import os
import sqlite3
import sys

from replica_outbox import _id, _hash


def status(db,tenant,volume,peer,fingerprint):
    _id(tenant,volume,peer)
    _hash(fingerprint)
    # One statement gives a consistent snapshot even during a new generation.
    row=db.execute("""SELECT s.generation,s.size,s.sha256,
                             a.generation,a.size,a.sha256,a.fingerprint
                      FROM replica_source s LEFT JOIN replica_ack a
                      ON a.tenant=s.tenant AND a.volume=s.volume AND a.peer=?
                      WHERE s.tenant=? AND s.volume=?""",(peer,tenant,volume)).fetchone()
    result={"tenant":tenant,"volume":volume,"peer":peer,"remote_health":"unknown"}
    if row is None:
        return dict(result,status="not_registered",desired=None,receipt=None)
    generation,size,digest,ack_gen,ack_size,ack_digest,ack_pin=row
    expected=dict(generation=generation,size=size,sha256=digest)
    receipt=None if ack_gen is None else dict(generation=ack_gen,size=ack_size,sha256=ack_digest)
    if receipt is None:
        state="pending"
    elif ack_pin!=fingerprint:
        state="peer_identity_changed"
    elif receipt!=expected:
        state="stale_receipt"
    else:
        state="previously_acknowledged"
    return dict(result,status=state,desired=expected,receipt=receipt)


def main(argv=None):
    # Import the shared path guard lazily; status itself is independent of TLS.
    from replica_cli import private_path
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ("state","tenant","volume","peer","fingerprint"):
        parser.add_argument("--"+key,required=True)
    args=parser.parse_args(argv)
    try:
        if os.getuid()==0:
            raise ValueError("run as a dedicated non-root operator")
        db=private_path(args.state)
        private_path(db.parent,directory=True)
        with closing(sqlite3.connect(db.as_uri()+"?mode=ro",uri=True)) as connection:
            result=status(connection,args.tenant,args.volume,args.peer,args.fingerprint)
        print(json.dumps(result))
        return 0 if result["status"]=="previously_acknowledged" else 1
    except (OSError,ValueError,sqlite3.Error):
        print("Source receipt inspection failed.",file=sys.stderr)
        return 2


if __name__=="__main__":
    sys.exit(main())
