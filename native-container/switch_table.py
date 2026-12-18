"""In-memory forwarding decision prototype; no packet I/O."""
import re
import unittest

class Switch:
    def __init__(self, limit=1024, ttl=300):
        if type(limit) is not int or type(ttl) is not int or limit<1 or ttl<1:
            raise ValueError("invalid limits")
        self.limit,self.ttl=limit,ttl
        self.entries={}
        self.last=0
    def learn(self, mac, port, now):
        if not isinstance(mac,str) or not re.fullmatch(r"[0-9a-f]{12}",mac) or int(mac[:2],16)&1 or mac=="000000000000":
            raise ValueError("invalid source MAC")
        if not isinstance(port,str) or not port: raise ValueError("invalid port")
        self.expire(now)
        if mac not in self.entries and len(self.entries)>=self.limit:
            return False
        self.entries[mac]=(port,now)
        return True
    def expire(self,now):
        if type(now) is not int or now<self.last: raise ValueError("nonmonotonic clock")
        self.last=now
        self.entries={m:v for m,v in self.entries.items() if now-v[1]<self.ttl}
    def lookup(self,mac,now):
        self.expire(now)
        entry=self.entries.get(mac)
        return entry[0] if entry else None

class Tests(unittest.TestCase):
    def test_learning(self):
        s=Switch(1,10)
        self.assertTrue(s.learn("020000000001","p1",0))
        self.assertFalse(s.learn("020000000002","p2",1))
        self.assertEqual(s.lookup("020000000001",9),"p1")
        self.assertIsNone(s.lookup("020000000001",10))
        self.assertTrue(s.learn("020000000002","p2",10))
if __name__=="__main__": unittest.main()
