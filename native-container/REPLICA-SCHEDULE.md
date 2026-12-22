# Periodic immutable snapshot replication (Linux lab)

Use the fanout configuration and a dedicated non-root operator. Install code
in an operator-readable, administrator-controlled directory. Keep the private
state/config directories accessible only by that operator. Publish completed
immutable snapshots by atomic replacement, never point at a live VM disk.
Run a manual dry lab attempt before enabling the timer.

Example service at /etc/systemd/system/nova-replica.service (adapt paths/user):
```ini
[Unit]
Description=NovaCloud snapshot replication lab
After=network-online.target
Wants=network-online.target

[Service]
Type=oneshot
User=nova
Group=nova
UMask=0077
NoNewPrivileges=yes
PrivateTmp=yes
ExecStart=/usr/bin/python3 /opt/novacloud/native-container/replica_schedule.py --config /home/nova/lab/peers.json --state /home/nova/lab/outbox.db --source /home/nova/lab/snapshot.raw --tenant tenant-a --volume disk --timeout 15
TimeoutStartSec=180
```

Example /etc/systemd/system/nova-replica.timer:
```ini
[Unit]
Description=Repeat NovaCloud snapshot replication lab

[Timer]
OnBootSec=2min
OnUnitInactiveSec=5min
Unit=nova-replica.service

[Install]
WantedBy=timers.target
```

Use systemctl daemon-reload, start the service once and inspect the journal,
then enable --now nova-replica.timer if the manual check succeeded.
Each timer run attempts the current immutable snapshot and retries previously
unacknowledged peers. Exit 1 means incomplete, 2 configuration/local error,
3 another scheduled invocation holds the same state lock. No automatic
service install is performed. Do not remove the persistent lock file while
a process might hold it. The advisory lock covers this wrapper only: do not
run direct sync/fanout or multiple authoritative writers concurrently.
Historical receipts are not remote health; this does not create snapshots
or implement workload failover. Disable the timer before changing configuration.
