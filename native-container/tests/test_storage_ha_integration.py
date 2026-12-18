"""Local recovery and HA planning integration, without live failover."""
import io
import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from backup_integrity import digest, verify
from replica_copy import copy_replica
from restore_stage import restore
from heartbeat import classify
from quorum import has_quorum
from failover import choose_target


class StorageHAIntegration(unittest.TestCase):
    def test_verified_replica_to_restore(self):
        data = b"NovaCloud backup"*8192
        size, checksum = digest(io.BytesIO(data))
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(copy_replica(io.BytesIO(data),directory,"replica",size,checksum))
            with path.open("rb") as stream:
                self.assertTrue(verify(stream,size,checksum))
            with path.open("rb") as stream:
                restored = restore(directory,"recovered",stream,size,checksum)
            self.assertEqual((path.parent/restored).read_bytes(),data)
            path.write_bytes(b"corrupt")
            with path.open("rb") as stream:
                with self.assertRaises(ValueError):
                    restore(directory,"bad",stream,size,checksum)
            self.assertFalse((path.parent/"bad.raw").exists())

    def test_quorum_and_current_replica_gate(self):
        members = ["a","b","c"]
        now = 60000
        heartbeats = {"a":0,"b":now,"c":now}
        reachable = [node for node in members if classify(heartbeats[node],now)=="healthy"]
        self.assertTrue(has_quorum(members,reachable))
        self.assertEqual(choose_target("a",[(n,n in reachable,g,1024) for n,g in [("a",4),("b",4),("c",3)]],4),"b")
        self.assertIsNone(choose_target("a",[("b",True,3,1024),("c",True,3,1024)],4))
        self.assertFalse(has_quorum(members,["b"]))

if __name__ == "__main__":
    unittest.main()
