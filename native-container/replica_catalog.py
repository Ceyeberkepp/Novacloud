"""Durable local replica receipts, not a distributed consensus protocol.

The directory and catalog are controller-owned. Remote authentication,
transport, fencing, and garbage collection are deliberately not implemented.
An interrupted publication may leave an unreferenced immutable replica file;
it is never advertised as current until the database commit succeeds.
"""
from dataclasses import dataclass
import os
import re
import secrets
import stat

from backup_integrity import verify
from controller_store import transaction
from replica_copy import copy_replica

_ID=re.compile(r"[a-z0-9][a-z0-9-]{0,62}")
_HASH=re.compile(r"[0-9a-f]{64}")
_FILE=re.compile(r"replica-[0-9a-f]{32}\.replica")


@dataclass(frozen=True)
class Receipt:
    generation: int
    size: int
    sha256: str
    filename: str


def initialize_catalog(db):
    db.executescript("""
    CREATE TABLE IF NOT EXISTS local_replica_catalog(
      tenant TEXT NOT NULL, volume TEXT NOT NULL,
      generation INTEGER NOT NULL CHECK(generation>=0),
      size INTEGER NOT NULL CHECK(size>=0), sha256 TEXT NOT NULL,
      filename TEXT NOT NULL UNIQUE,
      PRIMARY KEY(tenant,volume)
    );
    """)


def _identity(tenant,volume):
    if any(not isinstance(s,str) or not _ID.fullmatch(s) for s in (tenant,volume)):
        raise ValueError("invalid volume identity")


def current(db,tenant,volume):
    _identity(tenant,volume)
    row=db.execute("""SELECT generation,size,sha256,filename FROM local_replica_catalog
                      WHERE tenant=? AND volume=?""",(tenant,volume)).fetchone()
    return None if row is None else Receipt(*row)


def _check(existing,generation,size,sha256):
    if existing is None:
        return False
    if generation<existing.generation:
        raise ValueError("stale replica generation")
    if generation==existing.generation:
        if (size,sha256)!=(existing.size,existing.sha256):
            raise ValueError("conflicting replica generation")
        return True
    return False


def publish(db,directory,tenant,volume,generation,source,size,sha256):
    """Import a verified immutable generation, then atomically publish receipt."""
    _identity(tenant,volume)
    if type(generation) is not int or not 0<=generation<2**63:
        raise ValueError("invalid generation")
    if type(size) is not int or not 0<=size<=2**62 or not isinstance(sha256,str) or not _HASH.fullmatch(sha256):
        raise ValueError("invalid manifest")
    prior=current(db,tenant,volume)
    if _check(prior,generation,size,sha256):
        # An idempotent retry only succeeds if the already published file verifies.
        if not _verify_receipt(directory,prior):
            raise ValueError("published replica failed verification")
        return prior
    name="replica-"+secrets.token_hex(16)
    path=copy_replica(source,directory,name,size,sha256)
    receipt=Receipt(generation,size,sha256,os.path.basename(path))
    # Do not hold SQLite write lock during potentially long data transfer.
    with transaction(db):
        prior=current(db,tenant,volume)
        if _check(prior,generation,size,sha256):
            if not _verify_receipt(directory,prior):
                raise ValueError("published replica failed verification")
            result=prior
        else:
            db.execute("""INSERT INTO local_replica_catalog VALUES(?,?,?,?,?,?)
                          ON CONFLICT(tenant,volume) DO UPDATE SET
                          generation=excluded.generation,size=excluded.size,
                          sha256=excluded.sha256,filename=excluded.filename""",
                       (tenant,volume,generation,size,sha256,receipt.filename))
            result=receipt
    if result!=receipt:
        os.unlink(path)
    return result


def verify_current(db,directory,tenant,volume):
    return _verify_receipt(directory,current(db,tenant,volume))


def _verify_receipt(directory,receipt):
    if receipt is None or not isinstance(receipt.filename,str) or not _FILE.fullmatch(receipt.filename):
        return False
    try:
        d=os.open(directory,os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW)
        try:
            fd=os.open(receipt.filename,os.O_RDONLY|os.O_NOFOLLOW|os.O_NONBLOCK,dir_fd=d)
            with os.fdopen(fd,"rb") as data:
                before=os.fstat(data.fileno())
                if (not stat.S_ISREG(before.st_mode) or before.st_size!=receipt.size or
                    before.st_nlink!=1 or before.st_uid!=os.getuid() or before.st_mode&0o077):
                    return False
                valid=verify(data,receipt.size,receipt.sha256)
                after=os.fstat(data.fileno())
                named=os.stat(receipt.filename,dir_fd=d,follow_symlinks=False)
                def stamp(info):
                    return (info.st_dev,info.st_ino,info.st_size,info.st_mtime_ns,
                            info.st_ctime_ns,info.st_nlink,info.st_uid,info.st_mode)
                return valid and stamp(before)==stamp(after)==stamp(named)
        finally:
            os.close(d)
    except (OSError,ValueError):
        return False
