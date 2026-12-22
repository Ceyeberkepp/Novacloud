# Recovery staging candidate report

For a lab operator, this read-only command probes the specified volume across
configured authenticated receivers and compares observed matching replicas with
the local controller's unallocated CPU, memory and storage. Peer IDs must
exactly match controller node IDs, with an independently verified mapping.
The operator explicitly selects the workload and volume; the report does not
prove attachment identity or recover all workload disks.

```sh
python3 native-container/replica_recovery_plan.py --config /home/nova/lab/peers.json \
 --state /home/nova/lab/outbox.db --controller /home/nova/lab/controller.db \
 --tenant tenant-a --workload vm-a --volume disk
```

Exit 0 means an offline staging candidate was found, not failover readiness.
Exit 1 means no candidate; exit 2 means an input or local read error.
The source node is excluded; disabled and capacity-constrained nodes are
excluded. No reservation, fencing, VM ownership transfer or start occurs.
Capacity and replica observations are point-in-time and may change. The
operator must independently confirm all disk mappings and fencing before
any workload activation. Never treat this report as promotion authorization.
