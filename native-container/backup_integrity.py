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
    size,sha=digest(stream)
    return size==expected_size and hmac.compare_digest(sha,expected_sha)

class Tests(unittest.TestCase):
    def test_integrity(self):
        size,sha=digest(io.BytesIO(b"nova"))
        self.assertTrue(verify(io.BytesIO(b"nova"),size,sha))
        self.assertFalse(verify(io.BytesIO(b"Nova"),size,sha))
        self.assertFalse(verify(io.BytesIO(b"nova"),size+1,sha))
if __name__=="__main__": unittest.main()
