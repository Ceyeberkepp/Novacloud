import unittest

_ROLES={
    "viewer": frozenset(("read",)),
    "operator": frozenset(("read","start","stop")),
    "admin": frozenset(("read","start","stop","create","delete","configure")),
}
def authorized(principal_tenant, resource_tenant, roles, action):
    """Roles must be obtained from a trusted, authenticated identity store."""
    if not isinstance(principal_tenant,str) or not principal_tenant or principal_tenant!=resource_tenant:
        return False
    return any(action in _ROLES.get(role,()) for role in roles if isinstance(role,str))

class Tests(unittest.TestCase):
    def test_scope(self):
        self.assertTrue(authorized("a","a",["operator"],"start"))
        self.assertFalse(authorized("a","b",["admin"],"read"))
        self.assertFalse(authorized("a","a",["viewer"],"delete"))
        self.assertFalse(authorized("a","a",["unknown"],"read"))
if __name__=="__main__": unittest.main()
