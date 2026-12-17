"""Run standalone policy tests as separate bounded processes."""
from pathlib import Path
import subprocess
import sys

MODULES=("placement","lifecycle","network_plan","quota","volume_manifest",
         "ip_lease","heartbeat","attachment","retention","generation",
         "reservation","route_table","metering","quorum","authorization",
         "backup_integrity","volume_file","switch_table","billing","replica_health",
         "reservation_release","restore_stage")

def main():
    root=Path(__file__).resolve().parent
    found=0
    failures=[]
    for module in MODULES:
        path=root/(module+".py")
        if not path.is_file():
            print("NOT PRESENT:",module)
            continue
        found+=1
        try:
            result=subprocess.run([sys.executable,str(path)],cwd=root,timeout=30,check=False)
            if result.returncode: failures.append(module)
        except subprocess.TimeoutExpired:
            failures.append(module)
    print("Executed:",found,"Failed:",failures)
    return int(not found or bool(failures))

if __name__=="__main__": sys.exit(main())
