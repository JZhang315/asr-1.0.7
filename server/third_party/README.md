# Bundled third-party software

Everything needed to build the servers and to run the photo storage is in this directory, so the project can be
built and deployed on a network **without internet access**. Every item was downloaded from the official source and
verified (GPG signature and/or the checksum published by the vendor) before it was added.

| Software | Version | Path | License | Source / verification |
|----------|---------|------|---------|-----------------------|
| Boost (subset: Asio, Beast, JSON, System + dependencies, headers only) | 1.83.0 | `boost/` | Boost Software License 1.0 (`boost/LICENSE_1_0.txt`) | `https://archives.boost.io/release/1.83.0/source/boost_1_83_0.tar.bz2`, SHA-256 `6478edfe2f3305127cffe8caf73ea0176c53769f4bf1585be237eb30798c3b8e` (matches the published `.json`). Subset extracted with `bcp asio beast json system`. |
| SQLite (amalgamation) | 3.55.0 | `sqlite3/` | Public domain | `https://www.sqlite.org/2026/sqlite-amalgamation-3550000.zip`, SHA3-256 `d1ae05ff834bde94ce8d795034d3727ea12fae09711b96703539ba580b824214` (matches sqlite.org download page). |
| OpenSSL, Linux x64 (static `libssl.a`, `libcrypto.a`) | 3.5.10 (LTS) | `prebuilt/linux-x64/openssl/` | Apache 2.0 | **Built here** from `openssl-3.5.10.tar.gz` (GitHub release), GPG signature OK (`OpenSSL <openssl@openssl.org>`, `C46ED3F2CBEFDA1FDAADA44264ED7B1DCCE71CB2`), SHA-256 `809c7302…c456ca03`. Recipe: `prebuilt/build-linux.sh`. |
| MySQL client, Linux x64 (static `libmysqlclient.a`, zlib/zstd inside) | 8.4.11 (LTS) | `prebuilt/linux-x64/mysql/` | GPLv2 + Universal FOSS Exception (`LICENSE`) | **Built here** from `mysql-8.4.11.tar.gz` (cdn.mysql.com), GPG signature OK (`MySQL Release Engineering`, `BCA43417C3B485DD128EC6D4B7B3B788A8D3785C`), SHA-256 `eb305116…3f1394c2`, linked against the OpenSSL above. Recipe: `prebuilt/build-linux.sh`. |
| OpenSSL, Windows x64 (`libssl.lib`/`libcrypto.lib` import libs + `libssl-3-x64.dll`, `libcrypto-3-x64.dll`) | 3.5.10 (LTS) | `prebuilt/windows-x64/openssl/` | Apache 2.0 | FireDaemon OpenSSL build (MSVC), `https://download.firedaemon.com/FireDaemon-OpenSSL/openssl-3.5.10.zip`, SHA-256 `4526dede16e734b270873920ff5c49b3902bdc00c63dd8fb140e76d225553c98` (matches the checksum published on firedaemon.com). x64 files only. |
| MySQL client, Windows x64 (`libmysql.lib` import lib + `libmysql.dll`) | 8.4.11 (LTS) | `prebuilt/windows-x64/mysql/` | GPLv2 + Universal FOSS Exception (`LICENSE`) | Oracle `mysql-8.4.11-winx64.zip` (cdn.mysql.com), GPG signature OK (`BCA43417…A8D3785C`), SHA-256 `a492371d…b423d25c`. Only `include/`, `lib/libmysql.lib`, `lib/libmysql.dll` were taken. |
| SeaweedFS server (`weed`, Linux x64) | 4.58 | `seaweedfs/` | Apache 2.0 (`seaweedfs/LICENSE`) | Official release `linux_amd64.tar.gz` from github.com/seaweedfs/seaweedfs, MD5 `1492f340…f035` matches the published `.md5`; SHA-256 in `seaweedfs/*.sha256`. Install: `scripts/install-seaweedfs.sh`. |

**Redis (cluster mode, Linux)** – `redis/`: **Redis 7.2.16** (same version as the Windows package below), the official
packages from the Redis APT repository for Ubuntu 24.04: `redis-server` and `redis-tools` 6:7.2.16-1rl1~noble1
(jemalloc is built in; dependencies `lsb-base`, `libssl3t64`, `libsystemd0`, `adduser` are part of Ubuntu 24.04).
Verification chain, stored next to the packages so it can be re-checked offline (`install-redis.sh` does it every time):
signing key `redis-archive-keyring.asc` (https://packages.redis.io/keys/deb), fingerprint
`7D18B3118601AE8E7164060C1DAFBC586C45B649` as published on redis.io (install page "Install Redis on Linux / APT") →
GPG-signed index `noble-InRelease` (good signature) → `noble-main-amd64-Packages.gz` (SHA-256 listed in the index) →
the .deb SHA-256 values listed in that index. Note: the key was created 2026-12-16 (Redis rotated its repository key;
the old `https://packages.redis.io/gpg` address is retired). License: BSD-3-Clause (Redis 7.2).
Updates: download the newer 7.2.x .debs plus `InRelease`/`Packages.gz` from packages.redis.io, check the key
fingerprint again, run `install-redis.sh` (it refuses packages that are not in the signed index).
Before 2026-12-19 this folder held Ubuntu's own Redis 7.0.15 packages; replaced so Linux and Windows run the same version.

**Redis for Windows (cluster mode on Windows hosts)** – `redis/windows/`: `Redis-7.2.16-Windows-x64-msys2-with-Service.zip`
from https://github.com/redis-windows/redis-windows/releases/tag/7.2.16 (Redis has no official Windows build). Verified:
the release is built by GitHub Actions from the **official** `redis/redis` 7.2.16 source tarball (only the start-up logo
gets one extra line) - workflow run https://github.com/redis-windows/redis-windows/actions/runs/32123546451; SHA-256
`91e663e4…1381` equals the GitHub asset digest and the hash published by that build (`redis/windows/SHA256SUMS`).
Weaker than the other items: there is **no signature**, the checksums come from the same CI that built the file.
License: Redis 7.2 BSD-3 (`COPYING-redis.txt`), service wrapper `RedisService.exe` Apache-2.0
(`LICENSE-redis-windows.txt`), MSYS2 runtime DLLs (msys-2.0.dll: LGPL/GPL with linking exception). Redis 7.2 still gets
security fixes; Redis 8.x is AGPLv3/SSPL/RSALv2 – stay on 7.2.x unless that license is acceptable.
Install: `scripts/install-redis-windows.ps1` (verifies SHA-256, writes the config, installs the `Redis` service).
Updates: download the newer 7.2.x `…-msys2-with-Service.zip` from the same project, compare its hash with the release
page, replace the zip and `SHA256SUMS`.

Full checksums of the downloaded source/binary packages: `prebuilt/linux-x64/SOURCES.sha256`, `prebuilt/windows-x64/SOURCES.sha256`.

## How the build uses them (`server/CMakeLists.txt`)
* `VC_BUNDLED_DEPS=ON` (default): Boost + SQLite from here. All Boost parts are header-only (Boost.JSON is compiled into
  the server via `src/common/BoostJsonImpl.cpp`), so there are no Boost binaries.
* `VC_PREBUILT_DEPS=ON` (default): OpenSSL + MySQL client from `prebuilt/<platform>`.
  * **Linux**: linked **statically**. `virtualcity-server` then needs only glibc/libstdc++ at runtime (`ldd` shows no
    libssl/libmysqlclient), so production hosts do not need `libssl3`/`libmysqlclient` packages. The libraries were built
    on Ubuntu 24.04 (GCC 13, glibc 2.39): build machines must be Ubuntu 24.04 or newer (or rebuild with `build-linux.sh`
    on your distribution).
  * **Windows**: linked against the DLLs; the build copies `libssl-3-x64.dll`, `libcrypto-3-x64.dll`, `libmysql.dll`
    next to the executables and `cmake --install` puts them into `bin/`. Runtime needs the VC++ 2015–2022 x64
    redistributable. `libmysql.dll` uses the same OpenSSL DLLs (OpenSSL 3.x keeps ABI compatibility within 3.x).
  * Only x64 is provided. Other CPUs: `-DVC_PREBUILT_DEPS=OFF`.
* Set either option to `OFF` to use system packages instead (Linux: `libssl-dev libmysqlclient-dev`; Windows: vcpkg with
  `VCPKG_MANIFEST_FEATURES=system-ssl-mysql`).
* **Still from the platform:** the image libraries of the media service (Linux `libjpeg-turbo8-dev libpng-dev
  libwebp-dev`; Windows via vcpkg).

## Security updates (important)
OpenSSL and the MySQL client are now part of **our** binaries, so `apt upgrade` does not update them. When OpenSSL
(openssl-library.org/news/vulnerabilities) or MySQL (Oracle Critical Patch Update, quarterly) publish a security fix:
1. On a connected Ubuntu 24.04 machine: `third_party/prebuilt/build-linux.sh <openssl-ver> <mysql-ver>` (downloads,
   checks the GPG signatures, builds, replaces `prebuilt/linux-x64/`).
2. Windows: download the new FireDaemon OpenSSL zip (check the SHA-256 on firedaemon.com) and Oracle's
   `mysql-<ver>-winx64.zip` (check `gpg --verify` with the `.asc`); copy the files listed in the table above.
3. Update this table, copy the repository into the offline network, rebuild and redeploy the servers.

## Updating the other items
* Boost: download a new release, verify its SHA-256, run `bcp --boost=<src> asio beast json system <tmp>` and replace `boost/boost/`.
* SQLite: replace the three files with a newer amalgamation (verify the SHA3-256 on sqlite.org).
* SeaweedFS: download `linux_amd64.tar.gz` + `.md5` of the new release, verify, rename to `seaweedfs-<ver>-linux_amd64.tar.gz`,
  create the `.sha256`, update `VERSION` in `scripts/install-seaweedfs.sh`.
