# Fresh receiver replica verification

A newer receiver accepts scoped verification requests on the existing mTLS
listener. It verifies the entire current replica against the expected
generation, size and SHA-256 supplied by its authorized peer. The caller
checks the TLS server hostname, pinned certificate and per-request nonce.
No file or catalog update is performed by the probe.

Use the existing sender configuration and independently trusted sender
receipt (the receiver must be available and accept an attempt):

```sh
python3 native-container/replica_cli.py probe --config /home/nova/lab/sender.json \
  --host 127.0.0.1 --port 9444 --tenant tenant-a --volume disk \
  --generation "$EXPECTED_GENERATION" --size "$EXPECTED_SIZE" --sha256 "$EXPECTED_SHA256"
```

Only status verified returns exit 0. Mismatch, missing, corruption, unavailable
receiver or authentication failure return nonzero. Connection failures never
imply a replica is absent. This is a point-in-time observation of the selected
snapshot, not a lease, workload health check, fencing token, or authorization
to promote. Receiver attempts count completed probe replies even when a
replica is not verified. Older receivers reject this operation.
