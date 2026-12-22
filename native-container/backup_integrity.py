import hashlib
import hmac
import re
import io
import unittest

def digest(stream):
    total=0
    sha=hashlib.sha256()
    while True:
        chunk=stream.read(1024*1024)
        if not chunk: break
        if not isinstance(chunk,bytes): raise ValueError("binary stream required")
        total+=len(chunk)
        sha.update(chunk)
    return total,sha.hexdigest()

def verify(stream,expected_size,expected_sha):
    if type(expected_size) is not int or expected_size<0 or not isinstance(expected_sha,str) or not re.fullmatch(r"[0-9a-f]{64}",expected_sha):
        raise ValueError("invalid backup manifest")
    remaining=expected_size
    sha=hashlib.sha256()
    while remaining:
        requested=min(remaining,1024*1024)
        chunk=stream.read(requested)
        if not isinstance(chunk,bytes) or len(chunk)>requested:
            raise ValueError("invalid binary stream")
        if not chunk:
            return False
        sha.update(chunk)
        remaining-=len(chunk)
    extra=stream.read(1)
    if not isinstance(extra,bytes) or len(extra)>1:
        raise ValueError("invalid binary stream")
    return not extra and hmac.compare_digest(sha.hexdigest(),expected_sha)

class Tests(unittest.TestCase):
    def test_integrity(self):
        size,sha=digest(io.BytesIO(b"nova"))
        self.assertTrue(verify(io.BytesIO(b"nova"),size,sha))
        self.assertFalse(verify(io.BytesIO(b"Nova"),size,sha))
        self.assertFalse(verify(io.BytesIO(b"nova"),size+1,sha))
    def test_verify_reads_at_most_expected_plus_one(self):
        class Growing:
            def __init__(self):
                self.read_count=0
            def read(self,n):
                self.read_count+=n
                return b"x"*n
        stream=Growing()
        self.assertFalse(verify(stream,4,hashlib.sha256(b"xxxx").hexdigest()))
        self.assertEqual(stream.read_count,5)
        stream=Growing()
        self.assertFalse(verify(stream,0,hashlib.sha256(b"").hexdigest()))
        self.assertEqual(stream.read_count,1)
        self.assertTrue(verify(io.BytesIO(b""),0,hashlib.sha256(b"").hexdigest()))

if __name__=="__main__": unittest.main()

