# Source-side snapshot receipt inspection

Run as the same dedicated non-root operator who owns the source outbox.
The state database must already exist with private permissions. Provide the
expected receiver certificate fingerprint from trusted configuration.

```sh
python3 native-container/replica_status.py --state /home/nova/lab/source-outbox.db \
  --tenant tenant-a --volume disk --peer node-b --fingerprint "$RECEIVER_SHA256"
```

Output is JSON, scoped to the selected tenant, volume and peer:
- `previously_acknowledged` (exit 0): exact historical receipt for the
  desired generation, size, digest and expected peer certificate.
- `pending`, `stale_receipt`, `peer_identity_changed`, `not_registered`
  (exit 1): no matching historical receipt.
- Invalid configuration or database read error (exit 2).

This command does not create or update the database, connect to a peer,
or verify remote files. Remote health is always unknown. Use receiver-side
inspection to verify the actual data. This is a local operator utility,
not a tenant-facing authentication or monitoring service.
