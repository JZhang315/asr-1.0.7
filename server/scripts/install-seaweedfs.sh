#!/usr/bin/env bash
# Installs the bundled SeaweedFS (server/third_party/seaweedfs) on an offline Linux x64 host. Run as root.
#
#   sudo server/scripts/install-seaweedfs.sh            # binary + user + dirs + S3 credentials + systemd unit
#   sudo systemctl enable --now seaweedfs               # single-machine server (master+volume+filer+S3 on 127.0.0.1:8333)
#
# Then put the printed access/secret key into the media service (media.json -> storage, or
# VC_S3_ACCESS_KEY / VC_S3_SECRET_KEY in /etc/virtualcity/media.env).
# Multi-host production layout: see docs/PHOTOS.md ("SeaweedFS - offline installation", step 4).
set -euo pipefail
VERSION=4.58
HERE=$(cd "$(dirname "$0")/.." && pwd)
PKG=$HERE/third_party/seaweedfs/seaweedfs-$VERSION-linux_amd64.tar.gz
DATA=${SEAWEED_DATA:-/var/lib/seaweedfs}

[[ $(id -u) -eq 0 ]] || { echo "run as root"; exit 1; }
[[ $(uname -m) == x86_64 ]] || { echo "bundled binary is linux x86_64 only"; exit 1; }

echo "== verify package"
(cd "$(dirname "$PKG")" && sha256sum -c "$(basename "$PKG").sha256")

echo "== install /usr/local/bin/weed"
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
tar xzf "$PKG" -C "$tmp" weed
install -m 0755 "$tmp/weed" /usr/local/bin/weed
/usr/local/bin/weed version

echo "== user and directories"
id seaweedfs >/dev/null 2>&1 || useradd --system --home-dir "$DATA" --shell /usr/sbin/nologin seaweedfs
install -d -o seaweedfs -g seaweedfs -m 0750 "$DATA"
install -d -o root -g seaweedfs -m 0750 /etc/seaweedfs

if [[ ! -f /etc/seaweedfs/s3.json ]]; then
  echo "== generate S3 credentials (/etc/seaweedfs/s3.json)"
  ak=vc$(openssl rand -hex 8); sk=$(openssl rand -base64 30 | tr -d '/+=' | cut -c1-40)
  umask 027
  cat > /etc/seaweedfs/s3.json <<EOF
{ "identities": [ { "name": "virtualcity-media",
    "credentials": [ { "accessKey": "$ak", "secretKey": "$sk" } ],
    "actions": ["Read", "Write", "List", "Tagging"] } ] }
EOF
  chgrp seaweedfs /etc/seaweedfs/s3.json
  echo "   accessKey: $ak"
  echo "   secretKey: $sk"
  echo "   -> put these into /etc/virtualcity/media.env as VC_S3_ACCESS_KEY / VC_S3_SECRET_KEY"
else
  echo "== keeping existing /etc/seaweedfs/s3.json"
fi

echo "== systemd unit"
install -m 0644 "$HERE/deploy/seaweedfs.service" /etc/systemd/system/seaweedfs.service
sed -i "s#/var/lib/seaweedfs#$DATA#g" /etc/systemd/system/seaweedfs.service
systemctl daemon-reload
echo "done: systemctl enable --now seaweedfs ; S3 endpoint http://127.0.0.1:8333"
