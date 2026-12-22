"""Copy a bounded stream into a new replica file in a trusted directory."""
import hashlib
import os
import tempfile
import unittest
import io

def copy_replica(source, directory, name, expected_size, expected_hash):
    if not isinstance(name,str) or not name.isascii() or not name.replace("-","").isalnum() or len(name)>63:
        raise ValueError("invalid replica name")
    if type(expected_size) is not int or expected_size<0 or not isinstance(expected_hash,str) or len(expected_hash)!=64:
        raise ValueError("invalid manifest")
    fd,tmp=tempfile.mkstemp(prefix=".replica-",dir=directory)
    try:
        with os.fdopen(fd,"wb") as out:
            sha=hashlib.sha256()
            left=expected_size
            while left:
                block=source.read(min(left,1048576))
                if not isinstance(block,bytes) or not block or len(block)>left:
                    raise ValueError("invalid stream length")
                out.write(block)
                sha.update(block)
                left-=len(block)
            if source.read(1)!=b"" or sha.hexdigest()!=expected_hash:
                raise ValueError("replica checksum mismatch")
            out.flush()
            os.fsync(out.fileno())
        target=os.path.join(directory,name+".replica")
        os.link(tmp,target)
        d=os.open(directory,os.O_RDONLY|os.O_DIRECTORY)
        try: os.fsync(d)
        finally: os.close(d)
        return target
    finally:
        os.unlink(tmp)

class Tests(unittest.TestCase):
    def test_copy(self):
        with tempfile.TemporaryDirectory() as d:
            sha=hashlib.sha256(b"nova").hexdigest()
            with self.assertRaises(ValueError): copy_replica(io.BytesIO(b"bad!"),d,"a",4,sha)
            self.assertEqual(os.listdir(d),[])
            p=copy_replica(io.BytesIO(b"nova"),d,"a",4,sha)
            with open(p,"rb") as f: self.assertEqual(f.read(),b"nova")
            with self.assertRaises(FileExistsError): copy_replica(io.BytesIO(b"nova"),d,"a",4,sha)
if __name__=="__main__": unittest.main()
