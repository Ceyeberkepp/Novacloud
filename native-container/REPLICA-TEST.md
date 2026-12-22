# Native replica peer lab

The receiver and sender below transfer one immutable raw file to a separate
controller-owned replica catalog using the NovaCloud framed protocol over mutual
TLS. They do not configure or start a persistent service, alter host networking,
mount storage, or perform VM failover. Test on dedicated lab data only.

## Prerequisites

- Python 3.10+ and OpenSSL (OpenSSL is used by the test suite).
- A dedicated, non-root operator on each test node.
- An operator-owned, permission-0700 directory for the receiving database and
  files; configuration and private key files must be mode 0600. Keep the
  database and repository files off untrusted or tenant-writable directories.
- A private CA with strict X.509-compliant CA key usage and separate client/server
  leaf certificates. The server certificate must contain the hostname or IP
  used by the sender as a subject alternative name. Give the leaf certificates
  the appropriate clientAuth/serverAuth extended key usage.
- Use exact SHA-256 DER leaf fingerprints, provisioned through a trusted channel.
  For example, with the operator's own leaf certificate:
  
  ```sh
  openssl x509 -in peer.pem -outform DER | openssl dgst -sha256
  ```

## Configuration

Receiver configuration (replace paths and fingerprint with real values):

```json
{
  "ca": "/home/nova/lab/ca.pem",
  "cert": "/home/nova/lab/server.pem",
  "key": "/home/nova/lab/server.key",
  "database": "/home/nova/lab/catalog.db",
  "directory": "/home/nova/lab/replicas",
  "peer_scopes": {
    "REPLACE_WITH_CLIENT_CERT_SHA256_HEX": [["tenant-a", "disk"]]
  }
}
```

Sender configuration:

```json
{
  "ca": "/home/nova/lab/ca.pem",
  "cert": "/home/nova/lab/peer.pem",
  "key": "/home/nova/lab/peer.key",
  "server_fingerprint": "REPLACE_WITH_SERVER_CERT_SHA256_HEX"
}
```

## Run a single transfer

First verify locally from the repository root:

```sh
python3 native-container/tests/test_replica_transport.py
```

On the receiving lab node, run one receiver. Loopback is the default. For an
actual two-node test, set a specific private interface IP and explicitly allow
network binding; configure your lab firewall to permit only the intended
peer. No firewall changes are made by this program.

```sh
python3 native-container/replica_cli.py receive --config /home/nova/lab/receiver.json \
  --bind 127.0.0.1 --port 9444
```

From the sender, using an approved immutable source file:

```sh
python3 native-container/replica_cli.py send --config /home/nova/lab/sender.json \
  --host 127.0.0.1 --port 9444 --tenant tenant-a --volume disk \
  --generation 1 --source /home/nova/lab/source.raw
```

Success is a receipt containing the generation, byte count and SHA-256 digest.
The receiver exits after one attempt. Repeat the receiver for each transfer.
A failed attempt is not a successful replication. On interruption, inspect the
catalog and directory; unreferenced files are retained for later safe cleanup.

## Verify the receiver

On the receiving node, independently check the catalog and the complete
replica file. No TLS private key is needed for this local inspection.

```sh
python3 native-container/replica_cli.py inspect --database /home/nova/lab/catalog.db \
  --directory /home/nova/lab/replicas --tenant tenant-a --volume disk
```

Only `verified` returns exit code zero. A missing or corrupted replica returns
a nonzero code and explicit status; the command does not repair or promote it.
Compare the reported generation and digest to the sender receipt.

This is a bounded lab prototype (16 MiB by default, explicit maximum up to
1 GiB). Real cross-host throughput, certificate rotation, disk quota management,
continuous synchronization, consensus and automatic promotion remain unverified
or unimplemented. Do not use it as a production storage or failover service.

## Repeatable snapshot synchronization (source outbox)

Use a fresh sender state database and an empty receiving volume catalog for
this automatic generation mode. Do not mix manual generation numbering with
the same receiver volume. Keep exactly one authoritative source controller
for the tenant/volume and preserve its state database across restarts.
The source must be a completely written, immutable snapshot; replace the
snapshot atomically between invocations, never replicate a live VM disk.

To accept up to three attempts in a lab, run:

```sh
python3 native-container/replica_cli.py receive --config /home/nova/lab/receiver.json \
  --port 9444 --attempts 3
```

On the source, run the following command whenever the approved snapshot changes
or to retry an interrupted transfer:

```sh
python3 native-container/replica_cli.py sync --config /home/nova/lab/sender.json \
  --host 127.0.0.1 --port 9444 --tenant tenant-a --volume disk \
  --peer node-b --state /home/nova/lab/source-outbox.db --source /home/nova/lab/source.raw
```

The source creates a durable generation for each changed content digest and
records exact successful receipts per peer and certificate fingerprint.
An interrupted attempt leaves the generation pending; running the same
command retries it without allocating a new version. Unchanged content already
acknowledged by that peer returns `previously_acknowledged` and does not contact
the receiver. This is historical receipt state, not current remote health.
Use `--force` to repeat verification by sending the same generation again, or
run receiver-side `inspect`. A failed re-verification does not repair corruption.

Each receiver attempt has a bounded timeout, and the receiver exits after the
configured number of attempts (maximum 100). There is no continuously
running service or live snapshot scheduler installed by this CLI.

## Recover an offline raw image

Use an independent trusted sender receipt for the expected generation, size and
SHA-256. The current catalog must match that exact receipt. Use a separate
private operator-owned output directory that already exists.

```sh
python3 native-container/replica_cli.py recover --database /home/nova/lab/catalog.db \
  --directory /home/nova/lab/replicas --tenant tenant-a --volume disk \
  --generation "$EXPECTED_GENERATION" --size "$EXPECTED_SIZE" --sha256 "$EXPECTED_SHA256" \
  --output-directory /home/nova/lab/recovered --name recovered-disk
```

Recovery streams and verifies the entire selected replica before publishing
a new raw image, never overwrites an existing filename, and does not modify
the catalog. An unavailable generation or corrupt file fails closed. If a
filesystem sync fails, inspect the output before retrying. This is a selected
snapshot, not proof of current remote health or fencing. It does not attach
the recovered disk or promote a workload; coordinate those separately.
