"""Controller-side state policy; no process execution or persistence."""
import unittest

_TRANSITIONS = {
    "stopped": {"start": "starting", "delete": "deleting"},
    "starting": {"ready": "running", "failed": "failed", "stop": "stopping"},
    "running": {"stop": "stopping", "exited": "stopped", "failed": "failed"},
    "stopping": {"exited": "stopped", "failed": "failed"},
    "failed": {"reset": "stopped"},
    "deleting": {"deleted": "deleted", "failed": "failed"},
    "deleted": {},
}

def transition(state: str, event: str) -> str:
    """Reject illegal transitions rather than silently accepting them."""
    try:
        return _TRANSITIONS[state][event]
    except KeyError as exc:
        raise ValueError("invalid workload transition") from exc

class LifecycleTests(unittest.TestCase):
    def test_normal(self):
        state = "stopped"
        for event in ("start", "ready", "stop", "exited", "delete", "deleted"):
            state = transition(state,event)
        self.assertEqual(state,"deleted")
    def test_invalid(self):
        for state,event in (("running","delete"),("deleted","start"),("stopped","ready")):
            with self.assertRaises(ValueError):
                transition(state,event)
    def test_failure(self):
        self.assertEqual(transition(transition("starting","failed"),"reset"),"stopped")

if __name__ == "__main__":
    unittest.main()
