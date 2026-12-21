# Fresh multi-receiver replica observations

Use the existing fanout sender configuration (each peer has its own pinned
certificate) and private source outbox database. Ensure each receiver accepts
a probe attempt. The command is read-only and probes up to four peers at once
from the configured membership (maximum eight).

```sh
python3 native-container/replica_cluster_health.py --config /home/nova/lab/peers.json \
 --state /home/nova/lab/outbox.db --tenant tenant-a --volume disk
```

The expected manifest comes from the source ledger, not historical peer
acknowledgments. Each response verifies an exact snapshot. Unknown means
the peer could not be authenticated or queried; it does not mean offline.
The source manifest is checked again after the requests. Observations are
not simultaneous. Exit 0 requires all configured receivers verified and
a still-current manifest. Exit 1 means incomplete/superseded/not registered;
exit 2 means invalid configuration/local error. A majority observed is
a count of verified replicas, not a consensus vote or fencing proof. No
promotion is authorized or performed.
