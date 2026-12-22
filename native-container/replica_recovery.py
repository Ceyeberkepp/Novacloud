"""Recover an exact verified replica into a new offline raw image.

This is a data recovery primitive only. It never replaces a volume, attaches
it to a guest, or changes workload ownership. The operator must supply the
expected generation, size and checksum from a trusted independent receipt.
"""
import os
import re
import stat

from replica_catalog import current
from restore_stage import restore

_NAME=re.compile(r"replica-[0-9a-f]{32}\.replica")
_HASH=re.compile(r"[0-9a-f]{64}")


def recover(db,replica_directory,tenant,volume,generation,size,sha256,output_directory,name):
    if (type(generation) is not int or not 0<=generation<2**63 or
        type(size) is not int or not 0<=size<=2**30 or
        not isinstance(sha256,str) or not _HASH.fullmatch(sha256)):
        raise ValueError("invalid expected replica receipt")
    receipt=current(db,tenant,volume)
    if receipt is None or (receipt.generation,receipt.size,receipt.sha256)!=(generation,size,sha256):
        raise ValueError("expected replica generation or checksum not present")
    if not isinstance(receipt.filename,str) or not _NAME.fullmatch(receipt.filename):
        raise ValueError("invalid replica filename")
    directory=os.open(replica_directory,os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW)
    try:
        fd=os.open(receipt.filename,os.O_RDONLY|os.O_NOFOLLOW|os.O_NONBLOCK,dir_fd=directory)
        with os.fdopen(fd,"rb") as stream:
            info=os.fstat(stream.fileno())
            if (not stat.S_ISREG(info.st_mode) or info.st_size!=size or info.st_nlink!=1
                or info.st_uid!=os.getuid() or info.st_mode&0o077):
                raise ValueError("invalid replica file")
            # restore() verifies every byte before publishing a new filename.
            filename=restore(output_directory,name,stream,size,sha256)
    finally:
        os.close(directory)
    return {"status":"recovered","generation":generation,"size":size,"sha256":sha256,"filename":filename}

