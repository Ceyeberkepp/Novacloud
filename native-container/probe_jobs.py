"""Durable read-only boot diagnostic queue for a single trusted controller.

A job never changes workload lifecycle state. Only a controller-owned worker
may claim and finish jobs; the administrator supplies binary and image paths.
Running jobs are not automatically retried after a controller crash.
"""
from dataclasses import dataclass
import secrets

from authorization import authorized
from boot_probe import BootResult, ProbeError, probe
from controller_store import transaction


@dataclass(frozen=True)
class Claim:
    job_id: str
    tenant: str
    workload: str
    node: str
    generation: int
    budget: int
    token: str


def initialize_jobs(db):
    db.executescript("""
    CREATE TABLE IF NOT EXISTS boot_probe_jobs(
      id TEXT PRIMARY KEY, tenant TEXT NOT NULL, workload TEXT NOT NULL,
      node TEXT NOT NULL, generation INTEGER NOT NULL, budget INTEGER NOT NULL,
      status TEXT NOT NULL CHECK(status IN ('pending','running','complete','failed','stale')),
      token TEXT, result TEXT, instructions INTEGER, output BLOB,
      FOREIGN KEY(tenant,workload) REFERENCES controller_workloads(tenant,id)
    );
    CREATE UNIQUE INDEX IF NOT EXISTS one_active_boot_probe
      ON boot_probe_jobs(tenant,workload) WHERE status IN ('pending','running');
    """)


def enqueue(db,tenant,roles,workload,generation,budget=100000):
    if not authorized(tenant,tenant,roles,"start"):
        raise PermissionError("tenant operation denied")
    if not isinstance(workload,str) or not workload or len(workload)>128:
        raise ValueError("invalid workload identity")
    if type(generation) is not int or not 0<=generation<2**63:
        raise ValueError("invalid workload generation")
    if type(budget) is not int or not 1<=budget<=10000000:
        raise ValueError("invalid instruction budget")
    with transaction(db):
        w=db.execute("SELECT node,state,generation FROM controller_workloads WHERE tenant=? AND id=?",
                     (tenant,workload)).fetchone()
        if w is None:
            raise LookupError("workload not found")
        if w[1:]!=("stopped",generation):
            raise ValueError("boot probes require current stopped workload")
        active=db.execute("""SELECT id,generation,budget FROM boot_probe_jobs WHERE tenant=? AND workload=?
                    AND status IN ('pending','running')""",(tenant,workload)).fetchone()
        if active is not None:
            if active[1:]!=(generation,budget):
                raise ValueError("another diagnostic is active")
            return active[0]
        job=secrets.token_hex(16)
        db.execute("""INSERT INTO boot_probe_jobs(id,tenant,workload,node,generation,budget,status)
                      VALUES(?,?,?,?,?,?,'pending')""",(job,tenant,workload,w[0],generation,budget))
        return job


def claim_next(db,node):
    """Atomically claim a current job; stale queued intents are discarded."""
    if not isinstance(node,str) or not node:
        raise ValueError("invalid node")
    with transaction(db):
        enabled=db.execute("SELECT enabled FROM controller_nodes WHERE id=?",(node,)).fetchone()
        if enabled!=(1,):
            return None
        db.execute("""UPDATE boot_probe_jobs AS j SET status='stale'
                      WHERE j.node=? AND j.status='pending' AND NOT EXISTS (
                        SELECT 1 FROM controller_workloads w WHERE w.tenant=j.tenant
                        AND w.id=j.workload AND w.node=j.node AND w.state='stopped'
                        AND w.generation=j.generation)""",(node,))
        row=db.execute("""SELECT id,tenant,workload,node,generation,budget FROM boot_probe_jobs
                          WHERE node=? AND status='pending' ORDER BY rowid LIMIT 1""",(node,)).fetchone()
        if row is None:
            return None
        token=secrets.token_hex(32)
        db.execute("UPDATE boot_probe_jobs SET status='running',token=? WHERE id=?",(token,row[0]))
        return Claim(*row,token)


def finish(db,claim,result=None):
    """Record a result only for the current claim; stale generations cannot publish."""
    if not isinstance(claim,Claim) or (result is not None and not isinstance(result,BootResult)):
        raise ValueError("invalid diagnostic completion")
    with transaction(db):
        row=db.execute("""SELECT tenant,workload,node,generation,budget,status,token
                          FROM boot_probe_jobs WHERE id=?""",(claim.job_id,)).fetchone()
        if row!=(claim.tenant,claim.workload,claim.node,claim.generation,claim.budget,"running",claim.token):
            raise ValueError("stale or unknown diagnostic claim")
        w=db.execute("SELECT node,state,generation FROM controller_workloads WHERE tenant=? AND id=?",
                     (claim.tenant,claim.workload)).fetchone()
        if w!=(claim.node,"stopped",claim.generation):
            status="stale"
            result=None
        else:
            status="complete" if result is not None else "failed"
        db.execute("""UPDATE boot_probe_jobs SET status=?,token=NULL,result=?,instructions=?,output=?
                      WHERE id=?""",(status,result.state if result else None,
                                     result.instructions if result else None,
                                     result.output if result else None,claim.job_id))
        return status


def execute_one(db,node,binary,resolve_image):
    """Trusted worker invocation; resolve_image(tenant, workload) is administrator-owned."""
    claim=claim_next(db,node)
    if claim is None:
        return None
    try:
        image=resolve_image(claim.tenant,claim.workload)
        result=probe(binary,image,claim.budget)
    except (ProbeError,ValueError,LookupError,OSError,TypeError):
        result=None
    return claim.job_id,finish(db,claim,result)


def read_job(db,tenant,roles,job_id):
    if not authorized(tenant,tenant,roles,"read"):
        raise PermissionError("tenant operation denied")
    row=db.execute("""SELECT id,workload,node,generation,budget,status,result,instructions
                      FROM boot_probe_jobs WHERE tenant=? AND id=?""",(tenant,job_id)).fetchone()
    if row is None:
        raise LookupError("diagnostic not found")
    return dict(zip(("id","workload","node","generation","budget","status","result","instructions"),row))
