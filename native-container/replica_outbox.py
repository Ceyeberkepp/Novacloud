"""Persistent source-side replica generation and acknowledgment ledger.

One authoritative source controller per tenant/volume is required. The ledger
does not arbitrate ownership, perform live snapshots or prove remote health.
"""
import re

from controller_store import transaction

_ID=re.compile(r"[a-z0-9][a-z0-9-]{0,62}")
_HASH=re.compile(r"[0-9a-f]{64}")


def initialize_outbox(db):
    db.executescript("""
      CREATE TABLE IF NOT EXISTS replica_source(
        tenant TEXT NOT NULL, volume TEXT NOT NULL, generation INTEGER NOT NULL,
        size INTEGER NOT NULL, sha256 TEXT NOT NULL,
        PRIMARY KEY(tenant,volume)
      );
      CREATE TABLE IF NOT EXISTS replica_ack(
        tenant TEXT NOT NULL, volume TEXT NOT NULL, peer TEXT NOT NULL,
        generation INTEGER NOT NULL, size INTEGER NOT NULL, sha256 TEXT NOT NULL,
        fingerprint TEXT NOT NULL, PRIMARY KEY(tenant,volume,peer)
      );
    """)


def _id(*values):
    if any(not isinstance(v,str) or not _ID.fullmatch(v) for v in values):
        raise ValueError("invalid replica identity")


def _hash(value):
    if not isinstance(value,str) or not _HASH.fullmatch(value):
        raise ValueError("invalid replica hash")


def _manifest(tenant,volume,row):
    return dict(version=1,tenant=tenant,volume=volume,generation=row[0],size=row[1],sha256=row[2])


def desired(db,tenant,volume):
    _id(tenant,volume)
    row=db.execute("SELECT generation,size,sha256 FROM replica_source WHERE tenant=? AND volume=?",
                   (tenant,volume)).fetchone()
    return None if row is None else _manifest(tenant,volume,row)


def register(db,tenant,volume,size,sha256):
    """Allocate persistent monotonically increasing version only on content change."""
    _id(tenant,volume)
    _hash(sha256)
    if type(size) is not int or not 0<=size<=2**30:
        raise ValueError("invalid replica size")
    with transaction(db):
        old=desired(db,tenant,volume)
        if old and (old["size"],old["sha256"])==(size,sha256):
            return old
        generation=1 if old is None else old["generation"]+1
        if generation>=2**63:
            raise OverflowError("replica generation exhausted")
        db.execute("""INSERT INTO replica_source VALUES(?,?,?,?,?)
                      ON CONFLICT(tenant,volume) DO UPDATE SET
                      generation=excluded.generation,size=excluded.size,sha256=excluded.sha256""",
                   (tenant,volume,generation,size,sha256))
        return _manifest(tenant,volume,(generation,size,sha256))


def acknowledged(db,manifest,peer,fingerprint):
    _id(manifest["tenant"],manifest["volume"],peer)
    _hash(fingerprint)
    row=db.execute("""SELECT generation,size,sha256,fingerprint FROM replica_ack
                      WHERE tenant=? AND volume=? AND peer=?""",
                   (manifest["tenant"],manifest["volume"],peer)).fetchone()
    return row==(manifest["generation"],manifest["size"],manifest["sha256"],fingerprint)


def acknowledge(db,manifest,peer,fingerprint,receipt):
    """Accept only an exact receipt for the still-current desired generation."""
    _id(manifest["tenant"],manifest["volume"],peer)
    _hash(fingerprint)
    expected={"ok":True,"generation":manifest["generation"],"size":manifest["size"],"sha256":manifest["sha256"]}
    if (not isinstance(receipt,dict) or receipt!=expected or receipt.get("ok") is not True
        or type(receipt.get("generation")) is not int or type(receipt.get("size")) is not int):
        raise ValueError("replica receipt mismatch")
    with transaction(db):
        if desired(db,manifest["tenant"],manifest["volume"])!=manifest:
            return False
        db.execute("""INSERT INTO replica_ack VALUES(?,?,?,?,?,?,?)
                      ON CONFLICT(tenant,volume,peer) DO UPDATE SET
                      generation=excluded.generation,size=excluded.size,
                      sha256=excluded.sha256,fingerprint=excluded.fingerprint""",
                   (manifest["tenant"],manifest["volume"],peer,manifest["generation"],
                    manifest["size"],manifest["sha256"],fingerprint))
        return True
