#!/usr/bin/env bash
set -euo pipefail
[[ $EUID == 0 ]] || { echo "Run as root"; exit 1; }
APP=/opt/novacloud
[[ -f "$APP/server/novaAgent.cjs" && -f "$APP/.env" ]] || { echo "Update NovaCloud before installing the agent"; exit 1; }
apt-get update
DEBIAN_FRONTEND=noninteractive apt-get install -y qemu-system-x86 qemu-utils openssl
id nova-compute >/dev/null 2>&1 || useradd --system --no-create-home --shell /usr/sbin/nologin nova-compute
if getent group kvm >/dev/null; then usermod -aG kvm nova-compute; fi
install -d -m 0700 -o nova-compute -g nova-compute /var/lib/novacloud-agent/{instances,images,disks}
chown nova-compute:nova-compute /var/lib/novacloud-agent
chmod 0700 /var/lib/novacloud-agent
TOKEN=$(openssl rand -hex 32)
umask 077
printf 'NOVA_AGENT_TOKEN=%s\nNOVA_ALLOW_TCG=%s\n' "$TOKEN" "${NOVA_ALLOW_TCG:-false}" >/etc/novacloud-agent.env
sed -i '/^NOVA_AGENT_TOKEN=/d' "$APP/.env"
printf '\nNOVA_AGENT_TOKEN=%s\n' "$TOKEN" >>"$APP/.env"
chown novacloud:novacloud "$APP/.env"
chmod 600 "$APP/.env"
install -d -m 0755 /usr/local/lib/novacloud
install -m 0644 "$APP/server/novaAgent.cjs" /usr/local/lib/novacloud/novaAgent.cjs
cat >/etc/systemd/system/nova-agent.service <<'UNIT'
[Unit]
Description=NovaCloud local compute agent
After=network.target
[Service]
User=nova-compute
Group=nova-compute
EnvironmentFile=/etc/novacloud-agent.env
RuntimeDirectory=novacloud-agent
RuntimeDirectoryMode=0700
RuntimeDirectoryPreserve=yes
ExecStart=/usr/bin/node /usr/local/lib/novacloud/novaAgent.cjs
Restart=on-failure
NoNewPrivileges=true
ProtectSystem=strict
ProtectHome=true
ReadWritePaths=/var/lib/novacloud-agent /run/novacloud-agent
KillMode=process
[Install]
WantedBy=multi-user.target
UNIT
systemctl daemon-reload
systemctl enable nova-agent
systemctl restart nova-agent
systemctl restart novacloud
systemctl is-active nova-agent novacloud
echo "Stage trusted ISO files in /var/lib/novacloud-agent/images as nova-compute-readable files. No physical disks were changed."
