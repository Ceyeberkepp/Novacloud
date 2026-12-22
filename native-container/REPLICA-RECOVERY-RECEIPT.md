# Portable offline recovery receipt

Export an exact current source manifest only when the specified configured
peer has acknowledged that generation and certificate fingerprint:

```sh
umask 077
python3 native-container/replica_recovery_receipt.py export --state /home/nova/lab/outbox.db \
  --tenant tenant-a --volume disk --peer node-b --fingerprint "$RECEIVER_SHA256" > receipt.json
```

Check command success before retaining the file. Store a protected independent
copy offline. The JSON is unsigned and must be protected from tampering;
it is historical acknowledgment evidence, not proof of current remote state.

On the stopped receiving node, with the known identity from independent
configuration and a separate private output directory:

```sh
python3 native-container/replica_recovery_receipt.py restore --receipt /home/nova/lab/receipt.json \
 --database /home/nova/lab/catalog.db --directory /home/nova/lab/replicas \
 --output-directory /home/nova/lab/recovered --name recovered-disk \
 --peer node-b --fingerprint "$RECEIVER_SHA256"
```

Only the exact generation and digest can be restored. No existing raw
file is overwritten, no catalog state is changed and no guest is attached
or promoted. A valid local receipt cannot establish cluster ownership.
