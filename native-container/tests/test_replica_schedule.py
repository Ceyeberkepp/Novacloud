import json
import os
import pathlib
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]))
from replica_schedule import state_lock, AlreadyRunning


class ScheduleTests(unittest.TestCase):
    def test_lock_released_and_symlink_rejected(self):
        with tempfile.TemporaryDirectory() as root:
            state=pathlib.Path(root)/"state.db"
            with state_lock(state):
                with self.assertRaises(AlreadyRunning):
                    with state_lock(state):
                        self.fail("overlapping run")
            with state_lock(state):
                pass
            lock=state.with_name(state.name+".schedule.lock")
            lock.unlink()
            target=state.with_name("target")
            target.write_bytes(b"untouched")
            lock.symlink_to(target)
            with self.assertRaises(OSError):
                with state_lock(state):
                    self.fail("symlink accepted")
            self.assertEqual(target.read_bytes(),b"untouched")

    @unittest.skipIf(os.getuid()==0,"CLI deliberately rejects root")
    def test_cli_busy_without_touching_state(self):
        with tempfile.TemporaryDirectory() as root:
            state=pathlib.Path(root)/"state.db"
            cmd=[sys.executable,str(pathlib.Path(__file__).resolve().parents[1]/"replica_schedule.py"),
                 "--config",str(state.parent/"missing.json"),"--state",str(state),
                 "--source",str(state.parent/"missing.raw"),"--tenant","a","--volume","disk"]
            with state_lock(state):
                result=subprocess.run(cmd,capture_output=True,text=True,timeout=5)
                self.assertEqual(result.returncode,3,result.stderr)
                self.assertEqual(json.loads(result.stdout)["status"],"already_running")
            result=subprocess.run(cmd,capture_output=True,text=True,timeout=5)
            self.assertEqual(result.returncode,2,result.stderr)
            self.assertFalse(state.exists())


if __name__=="__main__":
    unittest.main()
