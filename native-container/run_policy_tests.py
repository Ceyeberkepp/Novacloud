"""Run standalone policy tests as separate bounded processes."""
from pathlib import Path
import subprocess
import sys

MODULES=("placement","lifecycle","network_plan","quota","volume_manifest",
         "ip_lease","heartbeat","attachment","retention","generation",
         "reservation","route_table","metering","quorum","authorization",
         "backup_integrity","volume_file","switch_table","billing","replica_health",
         "reservation_release","restore_stage","replica_copy","failover")

def main():
    root=Path(__file__).resolve().parent
    found=0
    failures=[]
    for module in MODULES:
        path=root/(module+".py")
        if not path.is_file():
            print("NOT PRESENT:",module)
            failures.append(module)
            continue
        found+=1
        try:
            result=subprocess.run([sys.executable,str(path)],cwd=root,timeout=30,check=False)
            if result.returncode: failures.append(module)
        except subprocess.TimeoutExpired:
            failures.append(module)
    print("Executed:",found,"Failed:",failures)
    if failures or found != len(MODULES):
        return 1
    for name in ("test_controller_integration.py","test_storage_ha_integration.py","test_controller_store.py","test_probe_jobs.py","test_replica_catalog.py","test_replica_transport.py","test_replica_outbox.py","test_replica_recovery.py","test_replica_status.py","test_replica_audit.py","test_replica_schedule.py","test_recovery_capacity.py"):
        if not (root/"tests"/name).is_file():
            print("MISSING INTEGRATION TEST:",name)
            return 1
    return subprocess.run([sys.executable,"-m","unittest","discover","-s",str(root/"tests"),"-v"],cwd=root,timeout=60,check=False).returncode

if __name__=="__main__": sys.exit(main())


