"""Trusted controller-owned directory only; not a tenant-facing API."""
import os
import re
import tempfile
import unittest

def provision(directory, name, size_mib):
    if not isinstance(name,str) or not re.fullmatch(r"[a-z0-9][a-z0-9-]{0,62}",name):
        raise ValueError("invalid volume name")
    if type(size_mib) is not int or not 1<=size_mib<=1048576:
        raise ValueError("invalid size")
    d=os.open(directory,os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW)
    filename=name+".raw"
    try:
        fd=os.open(filename,os.O_WRONLY|os.O_CREAT|os.O_EXCL|os.O_NOFOLLOW,0o600,dir_fd=d)
        try:
            try:
                os.ftruncate(fd,size_mib*1048576)
                os.fsync(fd)
            except BaseException:
                os.unlink(filename,dir_fd=d)
                raise
        finally:
            os.close(fd)
        os.fsync(d)
    finally:
        os.close(d)
    return filename

class Tests(unittest.TestCase):
    def test_provision(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(provision(d,"disk",2),"disk.raw")
            self.assertEqual(os.stat(os.path.join(d,"disk.raw")).st_size,2097152)
            with self.assertRaises(FileExistsError): provision(d,"disk",1)
            with self.assertRaises(ValueError): provision(d,"../disk",1)
if __name__=="__main__": unittest.main()
