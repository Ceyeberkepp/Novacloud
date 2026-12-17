"""Restore a verified binary stream into a new file in a trusted directory.
Never overwrite an existing volume. Caller coordinates workload shutdown.
"""
import hashlib
import os
import re
import tempfile
import unittest
import io

def restore(directory,name,stream,size,sha):
    if not isinstance(name,str) or not re.fullmatch(r"[a-z0-9][a-z0-9-]{0,62}",name):
        raise ValueError("invalid name")
    if type(size) is not int or size<0 or not isinstance(sha,str) or not re.fullmatch(r"[0-9a-f]{64}",sha):
        raise ValueError("invalid manifest")
    d=os.open(directory,os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW)
    temp=None
    try:
        import secrets
        temp=".restore-"+secrets.token_hex(16)
        fd=os.open(temp,os.O_WRONLY|os.O_CREAT|os.O_EXCL|os.O_NOFOLLOW,0o600,dir_fd=d)
        try:
            with os.fdopen(fd,"wb") as out:
                digest=hashlib.sha256()
                remaining=size
                while remaining:
                    chunk=stream.read(min(1048576,remaining))
                    if not isinstance(chunk,bytes) or not chunk or len(chunk)>remaining:
                        raise ValueError("invalid backup length")
                    out.write(chunk)
                    digest.update(chunk)
                    remaining-=len(chunk)
                if stream.read(1)!=b"" or digest.hexdigest()!=sha:
                    raise ValueError("backup integrity mismatch")
                out.flush()
                os.fsync(out.fileno())
            os.link(temp,name+".raw",src_dir_fd=d,dst_dir_fd=d,follow_symlinks=False)
        finally:
            os.unlink(temp,dir_fd=d)
        os.fsync(d)
        return name+".raw"
    finally:
        os.close(d)

class Tests(unittest.TestCase):
    def test_restore(self):
        data=b"nova"
        sha=hashlib.sha256(data).hexdigest()
        with tempfile.TemporaryDirectory() as d:
            with self.assertRaises(ValueError): restore(d,"bad",io.BytesIO(b"xxxx"),4,sha)
            self.assertEqual(os.listdir(d),[])
            self.assertEqual(restore(d,"disk",io.BytesIO(data),4,sha),"disk.raw")
            with self.assertRaises(FileExistsError): restore(d,"disk",io.BytesIO(data),4,sha)
            with open(os.path.join(d,"disk.raw"),"rb") as f: self.assertEqual(f.read(),data)
if __name__=="__main__": unittest.main()
