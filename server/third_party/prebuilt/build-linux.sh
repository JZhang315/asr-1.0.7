#!/usr/bin/env bash
# Rebuilds third_party/prebuilt/linux-x64 (static OpenSSL + static libmysqlclient) from signed sources.
# Run on a CONNECTED Ubuntu 24.04 x64 machine (same distro as the build/deploy machines), then copy the
# result into the offline network. Needs: build-essential cmake ninja-build perl gpg curl (~6 GB temp space).
#
#   ./build-linux.sh [OPENSSL_VERSION] [MYSQL_VERSION]      e.g. ./build-linux.sh 3.5.10 8.4.11
#
# Security: when OpenSSL or MySQL publish a security release, run this again with the new versions,
# update the table in third_party/README.md and rebuild/redeploy the servers (the libraries are linked statically).
set -euo pipefail
OSSL=${1:-3.5.10}
MYSQL=${2:-8.4.11}
MYSQL_SERIES=${MYSQL%.*}                       # 8.4
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=$HERE/linux-x64
WORK=$(mktemp -d /tmp/vc-prebuilt.XXXXXX)
JOBS=$(nproc)
export GNUPGHOME=$WORK/gnupg; mkdir -m700 "$GNUPGHOME"

# Release signing keys (full fingerprints; check them against openssl-library.org / dev.mysql.com if they change)
OPENSSL_KEY=C46ED3F2CBEFDA1FDAADA44264ED7B1DCCE71CB2    # "OpenSSL <openssl@openssl.org>"
MYSQL_KEY=BCA43417C3B485DD128EC6D4B7B3B788A8D3785C      # "MySQL Release Engineering <mysql-build@oss.oracle.com>"
gpg -q --keyserver hkps://keyserver.ubuntu.com --recv-keys $OPENSSL_KEY $MYSQL_KEY

cd "$WORK"
echo "== download + verify"
curl -fLO https://github.com/openssl/openssl/releases/download/openssl-$OSSL/openssl-$OSSL.tar.gz
curl -fLO https://github.com/openssl/openssl/releases/download/openssl-$OSSL/openssl-$OSSL.tar.gz.asc
curl -fLO https://cdn.mysql.com/Downloads/MySQL-$MYSQL_SERIES/mysql-$MYSQL.tar.gz
curl -fLO https://cdn.mysql.com/Downloads/MySQL-$MYSQL_SERIES/mysql-$MYSQL.tar.gz.asc
gpg --status-fd 1 --verify openssl-$OSSL.tar.gz.asc openssl-$OSSL.tar.gz 2>/dev/null | grep -q "VALIDSIG $OPENSSL_KEY" || { echo "OpenSSL signature check FAILED"; exit 1; }
gpg --status-fd 1 --verify mysql-$MYSQL.tar.gz.asc mysql-$MYSQL.tar.gz 2>/dev/null | grep -q "VALIDSIG $MYSQL_KEY" || { echo "MySQL signature check FAILED"; exit 1; }
sha256sum openssl-$OSSL.tar.gz mysql-$MYSQL.tar.gz | tee sha256.txt

OSSL_OPTS="no-tests no-docs no-module no-legacy enable-ec_nistp_64_gcc_128 -fPIC --openssldir=/etc/ssl --libdir=lib"
echo "== OpenSSL $OSSL (static, used by our binaries)"
mkdir s && tar xzf openssl-$OSSL.tar.gz -C s
(cd s/openssl-$OSSL && ./Configure linux-x86_64 no-shared no-apps $OSSL_OPTS --prefix=$WORK/ossl-static >/dev/null \
  && make -j$JOBS >/dev/null && make install_sw >/dev/null)
echo "== OpenSSL $OSSL (shared, only needed by MySQL's CMake checks)"
mkdir d && tar xzf openssl-$OSSL.tar.gz -C d
(cd d/openssl-$OSSL && ./Configure linux-x86_64 shared $OSSL_OPTS --prefix=$WORK/ossl-shared >/dev/null \
  && make -j$JOBS >/dev/null && make install_sw >/dev/null)

echo "== MySQL $MYSQL client library (static, no LTO)"
tar xzf mysql-$MYSQL.tar.gz
mkdir mb && cd mb
# PATCHELF_EXECUTABLE=true: patchelf is only used to install private copies of custom shared OpenSSL,
# which we do not need (we only take the static libmysqlclient.a).
cmake ../mysql-$MYSQL -G Ninja -DCMAKE_BUILD_TYPE=Release -DPATCHELF_EXECUTABLE=/usr/bin/true -DWITHOUT_SERVER=ON \
  -DWITH_UNIT_TESTS=OFF -DWITH_ROUTER=OFF -DWITH_NDB=OFF -DWITH_MYSQLX=OFF -DWITH_LTO=OFF \
  -DWITH_AUTHENTICATION_LDAP=OFF -DWITH_AUTHENTICATION_KERBEROS=OFF -DWITH_AUTHENTICATION_FIDO=OFF \
  -DWITH_AUTHENTICATION_WEBAUTHN=OFF -DWITH_AUTHENTICATION_CLIENT_PLUGINS=OFF \
  -DWITH_SSL=$WORK/ossl-shared -DWITH_ZLIB=bundled -DWITH_ZSTD=bundled -DWITH_LZ4=bundled \
  -DWITH_PROTOBUF=bundled -DWITH_ICU=bundled -DCMAKE_POSITION_INDEPENDENT_CODE=ON >/dev/null
ninja mysqlclient >/dev/null
cd "$WORK"

echo "== install into $OUT"
rm -rf "$OUT/openssl" "$OUT/mysql"
mkdir -p "$OUT/openssl/lib" "$OUT/mysql/lib"
cp -r ossl-static/include "$OUT/openssl/"
cp ossl-static/lib/libssl.a ossl-static/lib/libcrypto.a "$OUT/openssl/lib/"
cp s/openssl-$OSSL/LICENSE.txt "$OUT/openssl/"
cp mb/archive_output_directory/libmysqlclient.a "$OUT/mysql/lib/"
strip --strip-debug "$OUT/mysql/lib/libmysqlclient.a"
# public client headers, installed exactly as MySQL's own "Development" package does
cmake --install mb --component Development --prefix "$WORK/mysql-dev" >/dev/null
cp -r "$WORK/mysql-dev/include" "$OUT/mysql/"
cp mysql-$MYSQL/LICENSE mysql-$MYSQL/README "$OUT/mysql/"
cp sha256.txt "$OUT/SOURCES.sha256"
echo "done. Temp dir: $WORK (delete when satisfied)"
