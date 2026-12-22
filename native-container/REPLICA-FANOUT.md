# One-shot multi-peer replication lab

Use a private JSON sender configuration with the existing absolute ca, cert
and key paths and a peers array of objects containing peer, host, port and
fingerprint (expected SHA-256 DER certificate fingerprint). Each peer needs
a distinct name, endpoint and certificate. Configure each receiver with the
sender certificate's exact tenant/volume scope.

Run as a dedicated non-root operator:
```sh
python3 native-container/replica_fanout.py --config /home/nova/lab/peers.json \
  --state /home/nova/lab/source-outbox.db --source /home/nova/lab/snapshot.raw \
  --tenant tenant-a --volume disk
```
Keep one authoritative source controller and a completely written immutable
snapshot. One invocation allocates one generation and attempts up to eight
peers sequentially; a failed peer does not prevent later attempts. Rerun to
retry missing exact receipts; use --force to send again. Exit 0 means each
configured peer has either a new or a historical exact receipt for the
registered generation at the final source check; exit 1 means incomplete,
exit 2 invalid configuration or local error. This is not quorum, fencing,
live remote health, physical-node qualification or automatic promotion.
