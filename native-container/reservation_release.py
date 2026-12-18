"""Companion to reservation ledger; caller supplies controller-owned database."""
import sqlite3
import unittest

def release(db, key, node):
    if not isinstance(key,str) or not key or not isinstance(node,str) or not node:
        raise ValueError("invalid reservation identity")
    db.execute("BEGIN IMMEDIATE")
    try:
        row=db.execute("SELECT node FROM reservation WHERE id=?",(key,)).fetchone()
        if row is None:
            db.commit()
            return False
        if row[0]!=node:
            raise ValueError("reservation node mismatch")
        db.execute("DELETE FROM reservation WHERE id=? AND node=?",(key,node))
        db.commit()
        return True
    except BaseException:
        db.rollback()
        raise

class Tests(unittest.TestCase):
    def test_release(self):
        with sqlite3.connect(":memory:") as db:
            db.execute("CREATE TABLE reservation(id TEXT PRIMARY KEY,node TEXT)")
            db.execute("INSERT INTO reservation VALUES('r','a')")
            db.commit()
            with self.assertRaises(ValueError): release(db,"r","b")
            self.assertTrue(release(db,"r","a"))
            self.assertFalse(release(db,"r","a"))
if __name__=="__main__": unittest.main()
