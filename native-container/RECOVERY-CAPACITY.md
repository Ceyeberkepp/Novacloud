# Local recovery staging capacity hold

A private operator may reserve target CPU, RAM and storage in the same
single-controller SQLite allocation database used by normal admission.
Use a verified recovery candidate report and its workload generation.
This command does not verify the report, data, disk mappings or fencing.

```sh
python3 native-container/recovery_capacity.py hold --controller /home/nova/lab/controller.db \
 --tenant tenant-a --workload vm-a --target node-b --generation 2
```

Retain the returned token. Normal admission and recovery candidate reports
both account for held resources. A hold survives restart and workload state
changes; it must be explicitly released by the operator after confirming
that any staging files or reservations outside the controller are cleaned up.

```sh
python3 native-container/recovery_capacity.py release --controller /home/nova/lab/controller.db \
 --tenant tenant-a --workload vm-a --token "$HOLD_TOKEN" --staging-cleaned
```

The flag is an operator assertion, not a cleanup action. No guest execution,
capacity enforcement outside this local controller, or distributed ownership
is implemented. No automatic expiration or promotion is allowed.

Existing controller databases need the updated controller schema initialized
before running the revised read-only candidate report. The hold/release
operator command initializes the schema. Use the same controller version
for all admission processes; older versions do not account for holds.
