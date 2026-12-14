# third_party - libraries bundled for offline builds

Everything the C++ server needs besides a compiler and CMake is in this directory and is built
as part of the normal CMake build. Nothing is downloaded at configure or build time. The only
dependencies that are **not** bundled are Qt (used solely by the optional `monitor/` desktop app)
and the .NET 8 SDK (test client only).

| Directory | Library | Version | License | Used for | CMake target |
|---|---|---|---|---|---|
| `libressl-4.4.1/` | LibreSSL (OpenSSL-compatible API) | 4.4.1 | ISC / OpenSSL / SSLeay (see `COPYING`) | TLS listener (`net/TlsContext`), crypto for the MySQL connector | `ssl`, `crypto` via `arena::tls` |
| `mariadb-connector-c-3.4.12/` | MariaDB Connector/C (`<mysql.h>` API) | 3.4.12 | LGPL 2.1 (see `COPYING.LIB`) | `db/MySqlAccountRepository`, works with MySQL 5.7/8.x and MariaDB | `mariadbclient` via `arena::mysql` |

`CHECKSUMS.sha256` holds the SHA-256 of the upstream release tarballs these trees were unpacked
from. LibreSSL's `tests/` directory (14 MB of test vectors) was removed; everything else is the
unmodified upstream tree. No source file was patched: all configuration happens in
`third_party/CMakeLists.txt`.

## Why these two

* **LibreSSL instead of OpenSSL**: OpenSSL's own build needs Perl (and NASM for assembly on
  Windows), which offline Windows machines usually do not have. LibreSSL builds with CMake alone,
  on MSVC, mingw, GCC and Clang, and exposes the OpenSSL API the server was written against
  (`SSL_CTX_*`, `SSL_*`, `ERR_*`). If a system OpenSSL is preferred, `-DARENA_BUNDLED_TLS=OFF`
  switches back to `find_package(OpenSSL)`.
* **MariaDB Connector/C instead of libmysqlclient**: it has a CMake build, is small, speaks the
  MySQL wire protocol including MySQL 8's `caching_sha2_password` (compiled in statically here, with
  RSA key exchange through LibreSSL so no TLS to the database is required), and its license permits
  bundling. `-DARENA_BUNDLED_MYSQL=OFF` goes back to searching for an installed libmysqlclient /
  Connector/C.

## How they are built

`third_party/CMakeLists.txt` adds both trees with `add_subdirectory(... EXCLUDE_FROM_ALL)`, so
only the targets the server links are built, and sets their options:

| LibreSSL | Connector/C |
|---|---|
| static `ssl` + `crypto`, no apps, no tests, no install | static `mariadbclient`, `WITH_SSL=OPENSSL` pointed at the bundled LibreSSL (or the installed OpenSSL) |
| `ARENA_BUILD_OPENSSL_TOOL=ON` also builds `bin/openssl` (for `tools/gen_cert.*` on machines without OpenSSL) | plugins compiled in: `mysql_native_password`, `caching_sha2_password`, `sha256_password`, `zlib`, `pvio_socket` (+ `pvio_npipe`/`pvio_shmem` on Windows); everything else off; no curl, zstd, GSSAPI, unit tests or docs |

The project's warning flags (`-Wall -Wextra -Wpedantic`, `/W4`) are added after this directory,
so they apply to our code only. The resulting `gameserver` has no dynamic dependency on
libssl/libcrypto/libmysqlclient (`ldd` on Linux shows only libc/libstdc++/libm/pthread).

Build time for both libraries is roughly one minute with 16 cores; they rebuild only when their
sources change.

## Verified

| Configuration | Result |
|---|---|
| Linux GCC, bundled (default preset) | 30 unit tests; TLS handshakes and the full C# scenario suite through a gateway; MySQL 8.0 with `caching_sha2_password` |
| Windows x64 via mingw-w64 cross-build, run under wine | 30 unit tests; `gameserver.exe` serving TLS with the bundled LibreSSL, scenario suite 11 pass / 2 skip |
| Linux GCC, `ARENA_BUNDLED_TLS=OFF ARENA_BUNDLED_MYSQL=OFF` | builds against OpenSSL 3.0 and libmysqlclient 8, 30 unit tests |

Visual Studio 2022 is the upstream-supported compiler for both libraries but has not been run here.

## Upgrading

1. Download the release tarball from the upstream site (LibreSSL: `https://ftp.openbsd.org/pub/OpenBSD/LibreSSL/`,
   Connector/C: `https://archive.mariadb.org/connector-c-<ver>/`), verify its SHA-256 against the
   upstream `SHA256` / `sha256sums.txt` file, and record it in `CHECKSUMS.sha256`.
2. Unpack it next to the old directory, delete `libressl-<ver>/tests` if you want the smaller tree
   (`man/` must stay, LibreSSL's CMake adds it unconditionally on non-MSVC builds).
3. Update `ARENA_LIBRESSL_VERSION` / `ARENA_MARIADB_VERSION` in `third_party/CMakeLists.txt`,
   remove the old directory, rebuild, run `arena_tests` and the C# scenario suite.

## License notes

LibreSSL's ISC/OpenSSL licenses only require keeping the copyright notices. MariaDB Connector/C is
LGPL 2.1: it is linked statically here, which is fine for in-house use; if the server binary is
ever distributed to third parties, ship the connector's source (this directory) or object files
with it, or switch to the shared `libmariadb` so users can relink.
