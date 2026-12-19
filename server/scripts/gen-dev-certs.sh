#!/usr/bin/env bash
# Generates a development CA and a server certificate (SAN: localhost, 127.0.0.1, ::1, + extra names).
# Usage: scripts/gen-dev-certs.sh [outDir=certs] [extraDnsOrIp ...]
# NOT for production: use certificates from a real CA there.
set -euo pipefail
OUT="${1:-certs}"; shift || true
mkdir -p "$OUT"
cd "$OUT"
if [[ ! -f ca.key ]]; then
  openssl req -x509 -newkey rsa:3072 -nodes -keyout ca.key -out ca.crt -days 3650 \
    -subj "/CN=VirtualCity Dev Root CA" \
    -addext "basicConstraints=critical,CA:TRUE" -addext "keyUsage=critical,keyCertSign,cRLSign" 2>/dev/null
fi
SAN="DNS:localhost,IP:127.0.0.1,IP:::1"
for n in "$@"; do
  if [[ "$n" =~ ^[0-9.:]+$ ]]; then SAN="$SAN,IP:$n"; else SAN="$SAN,DNS:$n"; fi
done
openssl req -newkey rsa:2048 -nodes -keyout server.key -out server.csr -subj "/CN=localhost" 2>/dev/null
cat > server.ext <<EXT
basicConstraints=CA:FALSE
keyUsage=critical,digitalSignature,keyEncipherment
extendedKeyUsage=serverAuth
subjectAltName=$SAN
EXT
openssl x509 -req -in server.csr -CA ca.crt -CAkey ca.key -CAcreateserial -out server.crt -days 825 -extfile server.ext 2>/dev/null
rm -f server.csr server.ext
chmod 600 ca.key server.key
echo "Generated in $(pwd): ca.crt server.crt server.key (SAN=$SAN)"
