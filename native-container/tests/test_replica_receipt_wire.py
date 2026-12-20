"""Strict receipt field types in the actual sender wire decoder."""
import pathlib
import sys
import unittest

sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]))
from replica_transport import _validate_receipt,TransferError


class ReceiptWireTests(unittest.TestCase):
    def test_strict_types(self):
        m=dict(generation=1,size=1,sha256="a"*64)
        exact=dict(ok=True,**m)
        self.assertEqual(_validate_receipt(exact,m),exact)
        for bad in (dict(exact,ok=1),dict(exact,generation=True),
                    dict(exact,generation=1.0),dict(exact,size=True),
                    dict(exact,size=1.0),dict(exact,sha256="b"*64),
                    dict(exact,extra="unexpected"),None,[],False):
            with self.subTest(receipt=bad):
                with self.assertRaises(TransferError):
                    _validate_receipt(bad,m)


if __name__=="__main__":
    unittest.main()
