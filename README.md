# Cyverax Nova

> **Proprietary software — active development.** Cyverax Nova is not open source. Development/evaluation access does not grant production-use rights. A valid Cyverax Nova license is required for authorized production, commercial, or continued licensed use. See [LICENSE](LICENSE).

Cyverax Nova is a self-hosted cloud-console application. A fresh installation starts with an empty PostgreSQL-backed inventory; it does not load demonstration infrastructure.

## Licensing

NovaCloud is privately developed proprietary software. Source availability in this repository does **not** grant permission to copy, redistribute, modify, sublicense, resell, host for third parties, or deploy the software outside expressly authorized development/evaluation use.

The current builds are for authorized development and testing. Production, commercial, enterprise, hosted-service, redistribution, and other operational use require a valid license or separate written authorization from the software owner.

License enforcement, editions, feature entitlements, instance limits, subscription terms, and commercial pricing may be introduced or changed as development continues.

## One-command LXC installation

Use a clean Debian 12 or Debian 13 LXC with at least 2 CPU cores, 4 GB RAM, 20 GB storage, systemd, working DNS, and Internet access.

```bash
curl -fsSL https://raw.githubusercontent.com/Ceyeberkepp/Novacloud/main/bootstrap.sh | sudo bash
```

The bootstrap command downloads the current authorized build and launches the interactive installer. Run it directly from the LXC console or an SSH session.

## Create the LXC from a Proxmox node

Run this command as root on a Proxmox VE node:

```bash
bash -c "$(curl -fsSL https://raw.githubusercontent.com/Ceyeberkepp/Novacloud/main/proxmox/create-lxc.sh)"
```

The helper creates an unprivileged Debian 13 LXC and asks for its VMID, storage, bridge, VLAN, DHCP or static network configuration, resources, and Nova administrator account. It then installs and starts Nova inside the container.

### Manual installation

```bash
apt update && apt install -y git && \
git clone https://github.com/Ceyeberkepp/Novacloud.git && \
cd Novacloud && sudo bash install.sh
```

The installer asks for the web hostname, administrator account, optional Gemini key, optional Proxmox provider credentials, and optional HTTPS. It automatically installs Node.js, PostgreSQL, Nginx, the database schema, the Nova service, and Let's Encrypt when selected.

## Update an installed instance

```bash
cd /opt/novacloud
sudo git pull
sudo npm install
sudo npm run db:migrate
sudo npm run build
sudo systemctl restart novacloud
```

## Troubleshooting

```bash
systemctl status novacloud --no-pager
journalctl -u novacloud -n 100 --no-pager
curl http://127.0.0.1:3000/api/health
nginx -t
```

## Real infrastructure data

NovaCloud no longer requires demonstration inventory. The dashboard reads PostgreSQL resources and can synchronize compute and storage inventory directly from Proxmox VE.

For Proxmox, create a dedicated API token with read-only/audit permissions and configure:

```bash
PROXMOX_HOST=https://your-proxmox-host:8006
PROXMOX_TOKEN_ID=novacloud@pve!inventory
PROXMOX_TOKEN_SECRET=your-token-secret
PROXMOX_VERIFY_TLS=true
```

If your Proxmox node uses a self-signed certificate during initial testing, set `PROXMOX_VERIFY_TLS=false`. Prefer a trusted certificate for production.

The dashboard refresh path performs a cached Proxmox inventory sync (at most once every 30 seconds). You can also trigger a provider sync through `POST /api/providers/proxmox/sync` while authenticated.


## Original NovaCloud virtualization engine

NovaCloud is implementing its own engine from scratch in [`native-vmm/`](native-vmm/README.md), with no QEMU, KVM, libvirt or Proxmox dependency. Its initial CPU interpreter is a restricted x86 real-mode prototype with bounded execution and isolated memory. It cannot boot general-purpose operating systems yet. Run `make -C native-vmm test` to validate the current core.

## Legacy compute (optional compatibility lab only)

The earlier QEMU/KVM agent is not the original engine. It is disabled by default, and is retained solely for explicitly opted-in lab compatibility. A pre-existing VM is not automatically stopped or its disk removed. Do not install this backend for new native-engine development. Only if intentionally preserving a legacy lab, run `sudo NOVA_LEGACY_COMPUTE=true bash scripts/install-nova-agent.sh` (add `NOVA_ALLOW_TCG=true` to permit software emulation in a nested container). Physical disks are never initialized. Stage trusted ISO files in `/var/lib/novacloud-agent/images` with ownership/read access for `nova-compute`. The Compute page can create stopped VMs, start, request graceful shutdown, and restart (ACPI shutdown followed by disk boot). Delete requires a stopped VM and exact name confirmation; it archives the metadata and hides the VM from inventory while retaining its disk and reserved capacity for recovery. No automatic permanent purge is implemented. A guest that refuses graceful shutdown is not force-killed. Agent is loopback-only and accessible only to controller administrators; this is not production multi-tenant compute. Live guest telemetry, snapshots, and storage management remain pending.

### Legacy VM console

The existing Compute → Instance → Console tab uses the noVNC library, not a simulated terminal. After updating the controller (`npm install` and `npm run build`), rerun `sudo NOVA_LEGACY_COMPUTE=true bash scripts/install-nova-agent.sh` to update the agent and add the standard Nginx WebSocket route. Start the VM and select Console. Fullscreen requests native browser fullscreen, with an expanded panel fallback; guest resolution changes are requested through RFB when supported, otherwise noVNC scales the guest display to fit. For actual resolution changes, the guest graphics stack must support the requested resize. Clipboard paste and Ctrl+Alt+Del are available where the guest supports those operations.

The console is currently administrator-only. Each connection uses a 30-second single-use ticket with the user session, VM and origin bound to it; access is rechecked during the session. The agent uses a private Unix VNC socket and a token-authenticated loopback relay. For a custom reverse proxy, preserve the original Host and scheme, forward WebSocket upgrades for `/api/native/console/`, disable access logging for that route, and use HTTPS outside isolated lab testing. No public VNC listener is required.

## Original NovaCloud container engine

The independent [`native-container/`](native-container/README.md) runtime uses Linux kernel namespace, mount, capability and seccomp primitives directly, not Docker, LXC, containerd or runc. Initial single-process isolation is implemented; multi-process orchestration, cgroup v2 delegation, images and networking are not yet ready. This project is NovaCloud, independent of LightNAS.

## From-scratch platform architecture

The native VM and container engines are first priorities; subsequent NovaCloud-owned services include compute scheduling and orchestration, storage/volumes, networking/firewalls, registry, identity and access, metering, billing, monitoring, backup/recovery, and compliance evidence. Existing dependencies are not claimed as original engine components. Replacements must be built and validated before retiring compatibility code, and the existing UI design must remain intact. Standard protocols, hardware interfaces, operating system primitives and vetted cryptographic implementation are permitted; no external platform should substitute for NovaCloud core functionality.
