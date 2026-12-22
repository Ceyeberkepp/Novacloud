"""Single-controller admission store; no guest execution or distributed locking.

The caller must supply an authenticated tenant and trusted roles. Node and
tenant configuration is a separate administrator/bootstrap responsibility.
"""
from contextlib import contextmanager
import sqlite3

from authorization import authorized
from generation import next_generation
from lifecycle import transition
from placement import Capacity, choose_node
from quota import Resources, admit


def initialize(db):
    db.execute("PRAGMA foreign_keys=ON")
    db.executescript("""
    CREATE TABLE IF NOT EXISTS controller_nodes(
      id TEXT PRIMARY KEY, cpu INTEGER NOT NULL CHECK(cpu>=0),
      memory INTEGER NOT NULL CHECK(memory>=0),
      storage INTEGER NOT NULL CHECK(storage>=0),
      enabled INTEGER NOT NULL CHECK(enabled IN (0,1))
    );
    CREATE TABLE IF NOT EXISTS controller_tenants(
      id TEXT PRIMARY KEY, cpu INTEGER NOT NULL CHECK(cpu>=0),
      memory INTEGER NOT NULL CHECK(memory>=0),
      storage INTEGER NOT NULL CHECK(storage>=0),
      workloads INTEGER NOT NULL CHECK(workloads>=0)
    );
    CREATE TABLE IF NOT EXISTS controller_workloads(
      tenant TEXT NOT NULL REFERENCES controller_tenants(id),
      id TEXT NOT NULL, node TEXT NOT NULL REFERENCES controller_nodes(id),
      cpu INTEGER NOT NULL CHECK(cpu>0), memory INTEGER NOT NULL CHECK(memory>0),
      storage INTEGER NOT NULL CHECK(storage>0),
      state TEXT NOT NULL, generation INTEGER NOT NULL CHECK(generation>=0),
      PRIMARY KEY(tenant,id)
    );
    CREATE TABLE IF NOT EXISTS controller_recovery_holds(
      tenant TEXT NOT NULL, workload TEXT NOT NULL,
      token TEXT NOT NULL UNIQUE, generation INTEGER NOT NULL CHECK(generation>=0),
      source TEXT NOT NULL REFERENCES controller_nodes(id),
      target TEXT NOT NULL REFERENCES controller_nodes(id),
      cpu INTEGER NOT NULL CHECK(cpu>0), memory INTEGER NOT NULL CHECK(memory>0),
      storage INTEGER NOT NULL CHECK(storage>0),
      PRIMARY KEY(tenant,workload),
      FOREIGN KEY(tenant,workload) REFERENCES controller_workloads(tenant,id),
      CHECK(source<>target)
    );
    """)
    db.execute("CREATE INDEX IF NOT EXISTS controller_workloads_node ON controller_workloads(node,state)")


@contextmanager
def transaction(db):
    db.execute("BEGIN IMMEDIATE")
    try:
        yield
        db.commit()
    except BaseException:
        db.rollback()
        raise


def _id(value):
    if not isinstance(value,str) or not value or len(value)>128:
        raise ValueError("invalid identity")


def _require(tenant, resource_tenant, roles, action):
    if not authorized(tenant,resource_tenant,roles,action):
        raise PermissionError("tenant operation denied")


def node_capacity(db):
    """Unallocated local capacity, including offline recovery holds."""
    rows=db.execute("""WITH allocated AS (
      SELECT node,cpu,memory,storage FROM controller_workloads WHERE state!='deleted'
      UNION ALL
      SELECT target,cpu,memory,storage FROM controller_recovery_holds
    )
    SELECT n.id,n.cpu-COALESCE(SUM(a.cpu),0),n.memory-COALESCE(SUM(a.memory),0),
           n.storage-COALESCE(SUM(a.storage),0),n.enabled
    FROM controller_nodes n LEFT JOIN allocated a ON a.node=n.id GROUP BY n.id""").fetchall()
    return [Capacity(r[0],max(0,r[1]),max(0,r[2]),max(0,r[3]),bool(r[4])) for r in rows]


def create_workload(db, tenant, roles, workload_id, request):
    """Atomically admit a stopped workload and hold its CPU, RAM and storage."""
    _id(tenant)
    _id(workload_id)
    _require(tenant,tenant,roles,"create")
    if not isinstance(request,Resources) or request.workloads!=1 or any(
        type(n) is not int or not 0<n<=2**62 for n in request.values()
    ):
        raise ValueError("invalid workload resources")
    with transaction(db):
        existing=db.execute(
            "SELECT node,cpu,memory,storage,state,generation FROM controller_workloads WHERE tenant=? AND id=?",
            (tenant,workload_id)).fetchone()
        if existing:
            if tuple(existing[1:4])!=request.values()[:3] or existing[4]=="deleted":
                raise ValueError("workload identity conflict")
            return existing[0],existing[5]
        limit=db.execute("SELECT cpu,memory,storage,workloads FROM controller_tenants WHERE id=?",(tenant,)).fetchone()
        if limit is None:
            raise PermissionError("unknown tenant")
        used=db.execute("""SELECT COALESCE(SUM(cpu),0),COALESCE(SUM(memory),0),COALESCE(SUM(storage),0),COUNT(*)
          FROM controller_workloads WHERE tenant=? AND state!='deleted'""",(tenant,)).fetchone()
        if admit(Resources(*limit),Resources(*used),request):
            raise ValueError("tenant quota exceeded")
        candidates=node_capacity(db)
        node=choose_node(candidates,*request.values()[:3])
        if node is None:
            raise ValueError("insufficient node capacity")
        db.execute("INSERT INTO controller_workloads VALUES(?,?,?,?,?,?,'stopped',0)",
                   (tenant,workload_id,node.node,*request.values()[:3]))
        return node.node,0


def request_transition(db, tenant, roles, workload_id, expected_generation, event):
    """Persist user intent only. Runtime acknowledgments are not user actions."""
    actions={"start":"start","stop":"stop","delete":"delete","reset":"configure"}
    action=actions.get(event)
    if action is None:
        raise PermissionError("not a user lifecycle event")
    _require(tenant,tenant,roles,action)
    return _transition(db,tenant,workload_id,expected_generation,event)


def _transition(db,tenant,workload_id,expected_generation,event):
    _id(tenant)
    _id(workload_id)
    with transaction(db):
        row=db.execute("SELECT state,generation FROM controller_workloads WHERE tenant=? AND id=?",
                       (tenant,workload_id)).fetchone()
        if row is None:
            raise LookupError("workload not found")
        state=transition(row[0],event)
        generation=next_generation(row[1],expected_generation)
        db.execute("UPDATE controller_workloads SET state=?,generation=? WHERE tenant=? AND id=?",
                   (state,generation,tenant,workload_id))
        return state,generation


def acknowledge_runtime(db,tenant,workload_id,expected_generation,event):
    """Internal adapter only; never expose directly to a tenant API."""
    if event not in ("ready","failed","exited","deleted"):
        raise ValueError("invalid runtime acknowledgment")
    return _transition(db,tenant,workload_id,expected_generation,event)

