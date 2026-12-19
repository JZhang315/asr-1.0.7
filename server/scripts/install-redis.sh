#!/usr/bin/env bash
# Installs the bundled Redis 7.2.16 (server/third_party/redis: official packages.redis.io .debs for Ubuntu 24.04 "noble")
# on an offline host. Run as root. Same Redis version as the Windows package (third_party/redis/windows).
#
#   sudo server/scripts/install-redis.sh [bind-address]     default bind: 127.0.0.1 (use the host's internal IP
#                                                           when game servers / gateways run on other machines)
# Prints the generated password: put it into the game servers' and gateways' environment as VC_REDIS_PASSWORD
# (or cluster.redis.password in server.json / gateway.json).
set -euo pipefail
BIND=${1:-127.0.0.1}
HERE=$(cd "$(dirname "$0")/.." && pwd)
PKG=$HERE/third_party/redis

[[ $(id -u) -eq 0 ]] || { echo "run as root"; exit 1; }
. /etc/os-release
[[ ${VERSION_ID:-} == 24.04 ]] || echo "warning: packages are for Ubuntu 24.04 (this is ${PRETTY_NAME:-unknown})"

echo "== verify packages"
# Offline chain check: Redis signing key (fingerprint published on redis.io) -> signed index (InRelease) ->
# Packages.gz hash -> .deb hashes. gpgv is part of every Ubuntu install.
FPR=7D18B3118601AE8E7164060C1DAFBC586C45B649
TMPK=$(mktemp -d); trap 'rm -rf "$TMPK"' EXIT
gpg --batch --quiet --homedir "$TMPK" --dearmor -o "$TMPK/redis.gpg" "$PKG/redis-archive-keyring.asc"
gpg --batch --quiet --homedir "$TMPK" --show-keys --with-colons "$PKG/redis-archive-keyring.asc" | grep -q "^fpr:::::::::$FPR:" \
  || { echo "signing key fingerprint is not $FPR"; exit 1; }
gpgv --keyring "$TMPK/redis.gpg" "$PKG/noble-InRelease" 2>/dev/null || { echo "InRelease signature INVALID"; exit 1; }
want=$(awk '/^SHA256:/{f=1;next} f && $3=="main/binary-amd64/Packages.gz"{print $1; exit}' "$PKG/noble-InRelease")
[[ $(sha256sum "$PKG/noble-main-amd64-Packages.gz" | cut -d' ' -f1) == "$want" ]] || { echo "Packages.gz hash mismatch"; exit 1; }
zcat "$PKG/noble-main-amd64-Packages.gz" > "$TMPK/Packages"
for deb in "$PKG"/*.deb; do
  h=$(sha256sum "$deb" | cut -d' ' -f1)
  grep -q "^SHA256: $h$" "$TMPK/Packages" || { echo "$(basename "$deb") not in the signed index"; exit 1; }
done
(cd "$PKG" && sha256sum -c SHA256SUMS)
echo "  signature, index and package hashes OK"

echo "== install"
dpkg -i "$PKG"/*.deb

CONF=/etc/redis/redis.conf
PASS=$(openssl rand -base64 32 | tr -d '/+=' | cut -c1-32)
cp -n "$CONF" "$CONF.orig" || true
# cluster data (server registry, presence) is rebuilt by the game servers -> no disk persistence needed
sed -i -E \
  -e "s/^#? *bind .*/bind $BIND/" \
  -e "s/^#? *protected-mode .*/protected-mode yes/" \
  -e "s/^#? *requirepass .*/requirepass $PASS/" \
  -e "s/^#? *save .*/save \"\"/" \
  -e "s/^#? *appendonly .*/appendonly no/" \
  -e "s/^#? *maxclients .*/maxclients 20000/" \
  "$CONF"
grep -q '^requirepass ' "$CONF" || echo "requirepass $PASS" >> "$CONF"
grep -q '^save ""' "$CONF" || echo 'save ""' >> "$CONF"
chown redis:redis "$CONF"; chmod 640 "$CONF"

systemctl enable redis-server
systemctl restart redis-server
sleep 1
redis-cli -h "$BIND" -a "$PASS" --no-auth-warning ping
echo "done: redis on $BIND:6379"
echo "password (VC_REDIS_PASSWORD): $PASS"
