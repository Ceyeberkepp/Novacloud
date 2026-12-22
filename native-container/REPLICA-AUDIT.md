# Offline receiver audit

Stop all receiver processes and any other catalog/directory writers before
using this read-only operator command. The flag acknowledges that requirement;
it does not itself stop or lock other processes.

```sh
python3 native-container/replica_audit.py --database /home/nova/lab/catalog.db \
  --directory /home/nova/lab/replicas --receiver-stopped
```

The JSON report separates verified current files, corrupt or missing files,
unsafe entries, files skipped for the byte budget, and unreferenced files.
Older generations and interrupted publications may leave unreferenced files;
they are not necessarily disposable. No files are deleted or repaired.
Exit 0 means every catalog entry verified and no unreferenced entries were
found, exit 1 means issues require review, exit 2 means invalid inputs or
entry limit exceeded. Audit scope is a single stopped receiver, not a cluster.
