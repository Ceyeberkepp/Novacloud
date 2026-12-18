"""Local reservation prototype. One controller-owned SQLite database."""
import sqlite3
import unittest

def initialize(db):
    db.executescript("""
    CREATE TABLE IF NOT EXISTS capacity(node TEXT PRIMARY KEY, cpu INTEGER NOT NULL CHECK(cpu>=0), memory INTEGER NOT NULL CHECK(memory>=0));
    CREATE TABLE IF NOT EXISTS reservation(id TEXT PRIMARY KEY, node TEXT NOT NULL REFERENCES capacity(node), cpu INTEGER NOT NULL CHECK(cpu>0), memory INTEGER NOT NULL CHECK(memory>0));
    """)
def reserve(db, key, node, cpu, memory):
    if not key or not node or any(type(x) is not int or x<=0 or x>2**62 for x in (cpu,memory)):
        raise ValueError("invalid reservation")
    db.execute("BEGIN IMMEDIATE")
    try:
        row=db.execute("SELECT cpu,memory FROM capacity WHERE node=?",(node,)).fetchone()
        if row is None:
            raise ValueError("unknown node")
        existing=db.execute("SELECT node,cpu,memory FROM reservation WHERE id=?",(key,)).fetchone()
        if existing is not None:
            if existing!=(node,cpu,memory):
                raise ValueError("reservation identity conflict")
            db.commit()
            return True
        used=db.execute("SELECT COALESCE(SUM(cpu),0),COALESCE(SUM(memory),0) FROM reservation WHERE node=?",(node,)).fetchone()
        if used[0]+cpu>row[0] or used[1]+memory>row[1]:
            db.rollback()
            return False
        db.execute("INSERT INTO reservation VALUES(?,?,?,?)",(key,node,cpu,memory))
        db.commit()
        return True
    except BaseException:
        db.rollback()
        raise

class Tests(unittest.TestCase):
    def test_reserve(self):
        db=sqlite3.connect(":memory:")
        initialize(db)
        db.execute("INSERT INTO capacity VALUES('a',1000,1024)")
        db.commit()
        self.assertTrue(reserve(db,"one","a",500,512))
        self.assertTrue(reserve(db,"one","a",500,512))
        self.assertFalse(reserve(db,"two","a",501,512))
        with self.assertRaises(ValueError): reserve(db,"one","a",1,1)
        self.assertTrue(reserve(db,"two","a",500,512))
        db.close()
if __name__=="__main__": unittest.main()
