#!/usr/bin/env bash
# Generates a self-signed development certificate (ECDSA P-256, 10 years).
# Usage: tools/gen_cert.sh [out_dir] [common_name]
#   OPENSSL=<path> selects the openssl binary, e.g. the one built from third_party/ with
#   -DARENA_BUILD_OPENSSL_TOOL=ON (build/linux-release/bin/openssl) on machines without OpenSSL.
set -euo pipefail
OUT="${1:-$(dirname "$0")/../certs}"
CN="${2:-arena-dev}"
OPENSSL_BIN="${OPENSSL:-openssl}"
# A self-contained config so the command works even when the tool has no default openssl.cnf.
export OPENSSL_CONF="${OPENSSL_CONF:-$(cd "$(dirname "$0")" && pwd)/openssl.cnf}"
mkdir -p "$OUT"
"$OPENSSL_BIN" req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes \
  -keyout "$OUT/server.key" -out "$OUT/server.crt" -days 3650 \
  -subj "/CN=$CN/O=Arena Dev" \
  -addext "subjectAltName=DNS:localhost,IP:127.0.0.1" 2>/dev/null
chmod 600 "$OUT/server.key"
echo "wrote $OUT/server.crt and $OUT/server.key"
