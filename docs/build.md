# Build Guide

## Prerequisites

| Component | Linux | Windows |
|---|---|---|
| Compiler | GCC 9+ or Clang 10+ (C++17; C for the bundled libraries) | Visual Studio 2022 (MSVC 19.3x), "Desktop development with C++" |
| CMake | 3.16 minimum, 3.21+ to use `CMakePresets.json` | bundled with VS 2022 (3.26+) |
| Generator | Ninja (presets) or Make | Visual Studio 17 2022 (presets) |
| TLS library | **bundled**: LibreSSL 4.4.1 in `third_party/`, built with the project | same |
| MySQL client library | **bundled**: MariaDB Connector/C 3.4.12 in `third_party/`, built with the project | same |
| .NET SDK (client only) | `dotnet-sdk-8.0` | .NET 8 SDK / VS 2022 .NET workload |
| OpenSSL CLI (certificates only) | `openssl`, or `-DARENA_BUILD_OPENSSL_TOOL=ON` builds one from `third_party/` | `openssl.exe` (Git for Windows ships one), or the same option |
| MySQL server (only for `db_type=mysql`) | MySQL 8 or MariaDB 10.x, local or remote | same |
| Node.js 20.19+ or 22.12+ (only to change the portal web page) | the built page ships in `web/portal/dist`, its build tools in `web/portal/node_modules` | same; installer included: `tools/windows/node-v22.12.0-x64.msi` (checksum next to it) |

Nothing is downloaded during configure or build, and no development package for OpenSSL or
MySQL has to be installed: both libraries ship as source in `third_party/` and are compiled into
`gameserver` as static libraries (see [third_party/README.md](../third_party/README.md) for
versions, licenses, checksums and upgrade steps). An installed OpenSSL / MySQL client can be used
instead with the `ARENA_BUNDLED_*` options below.

## CMake options

| Option | Default | Effect |
|---|---|---|
| `ARENA_ENABLE_TLS` | `ON` | TLS listener support (`ARENA_HAS_TLS=1`). `OFF` compiles `net/TlsContext` as a stub; the server then refuses `tls_enabled=true`. |
| `ARENA_ENABLE_MYSQL` | `ON` | MySQL storage backend (`ARENA_HAS_MYSQL=1`). `OFF`: `db_type=mysql` fails at startup with "not compiled in"; `db_type=file` still works. |
| `ARENA_BUNDLED_TLS` | `ON` | Build LibreSSL from `third_party/` (static `ssl` + `crypto`). `OFF`: `find_package(OpenSSL REQUIRED)`; `OPENSSL_ROOT_DIR` helps on Windows. |
| `ARENA_BUNDLED_MYSQL` | `ON` | Build MariaDB Connector/C from `third_party/` (static `mariadbclient`, MySQL 8 auth plugins compiled in). `OFF`: search `mysql.h` and one of `mysqlclient`, `libmysql`, `mariadbclient`, `libmariadb`, `mariadb`; not found means `ARENA_HAS_MYSQL=0` with a status message, never an error. |
| `ARENA_BUILD_OPENSSL_TOOL` | `OFF` | Also build LibreSSL's `openssl` command line tool into `bin/` so `tools/gen_cert.*` work on machines without OpenSSL (`OPENSSL=build/<preset>/bin/openssl tools/gen_cert.sh`). |
| `MYSQL_ROOT_DIR` (cache var or env) | unset | Only with `ARENA_BUNDLED_MYSQL=OFF`: hint for an installed connector. Searched suffixes: `include`, `include/mysql`, `include/mariadb`, `lib`, `lib64`, `lib/vs14`, `lib/mysql`, `lib/mariadb`. Default paths include `C:/Program Files/MySQL/MySQL Connector C 6.1`, `C:/Program Files/MariaDB/MariaDB Connector C 64-bit`, `/usr/local`, `/opt/homebrew/opt/mysql-client`. |
| `ARENA_BUILD_TESTS` | `ON` | builds `arena_tests` and registers it with CTest |
| `ARENA_BUILD_MONITOR` | `OFF` | builds the Qt monitoring app (`monitor/`), the only component with an external dependency (Qt 6 or 5) |
| `CMAKE_BUILD_TYPE` | `Release` when unset (single-config generators) | |

Targets: `arena_core` (static library, everything except `main.cpp`), `gameserver`, `arena_tests`,
plus `ssl`, `crypto`, `mariadbclient` from `third_party/` (built on demand, about a minute on
16 cores, rebuilt only when their sources change). A post-build step copies `config/` and `certs/`
next to `gameserver`.

Configure output tells you which libraries are in use:

```
-- TLS: enabled (bundled LibreSSL 4.4.1)
-- MySQL: enabled (bundled MariaDB Connector/C 3.4.12)
   with ARENA_BUNDLED_*=OFF:
-- TLS: enabled (installed OpenSSL 3.0.13)
-- MySQL: enabled (/usr/lib/x86_64-linux-gnu/libmysqlclient.so)
-- MySQL: client library not found, backend disabled (db_type=file only)
```

Warnings: `/W4 /permissive-` on MSVC, `-Wall -Wextra -Wpedantic` elsewhere, applied to the
project's own sources only (`third_party/` is added before those flags).

## Linux

```bash
sudo apt install build-essential cmake ninja-build       # Ubuntu/Debian; nothing else is needed
cmake --preset linux-release              # Ninja, Release, build/linux-release
cmake --build --preset linux-release -j
ctest --preset linux-release              # or: ./build/linux-release/bin/arena_tests [filter]
cmake --preset linux-debug                # Debug variant in build/linux-debug
cmake --preset linux-release-systemlibs   # installed libssl-dev + libmysqlclient-dev instead of third_party/
```

Without presets (CMake 3.16 to 3.20): `cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j`.

Smallest possible build (no TLS, no MySQL, nothing from `third_party/` compiled):

```bash
cmake -S . -B build -DARENA_ENABLE_TLS=OFF -DARENA_ENABLE_MYSQL=OFF
./build/bin/gameserver --tls_enabled=false        # db_type=file is the default
```

Outputs: `build/<preset>/bin/gameserver`, `build/<preset>/bin/arena_tests`, copied `config/` and `certs/`.
`ldd gameserver` shows no libssl, libcrypto or libmysqlclient: they are linked statically.

## Windows, Visual Studio 2022

No OpenSSL or MySQL installation is needed; both come from `third_party/` and are linked
statically, so `gameserver.exe` runs without extra DLLs.

```powershell
cmake --preset windows-vs2022                       # build\windows-vs2022\ArenaServer.sln
cmake --build --preset windows-vs2022-release       # or open the .sln and build Release|x64
ctest --preset windows-vs2022
```

Or in Visual Studio: File, Open, Folder, select the repository; choose the `windows-vs2022` preset; Build All.
Binary and copied assets: `build\windows-vs2022\bin\Release\gameserver.exe`, `...\config\`, `...\certs\`.
The working directory must contain `config/` and `certs/` (or pass `--config=` and absolute `--tls_cert=`/`--tls_key=`).

### Using installed libraries instead (optional)

Preset `windows-vs2022-systemlibs` sets `ARENA_BUNDLED_TLS=OFF` and `ARENA_BUNDLED_MYSQL=OFF`:

* OpenSSL: vcpkg (`vcpkg install openssl:x64-windows` plus the vcpkg toolchain file) or the Win64
  installer with `$env:OPENSSL_ROOT_DIR = "C:\Program Files\OpenSSL-Win64"`; `libssl-3-x64.dll`
  and `libcrypto-3-x64.dll` must then be on `PATH` or beside the exe.
* MySQL client: MySQL Connector/C 6.1 or MariaDB Connector/C 64-bit installers are found
  automatically (copy `libmysql.dll` / `libmariadb.dll` next to the exe); other locations via
  `$env:MYSQL_ROOT_DIR`; or vcpkg `libmysql` / `libmariadb`.
* Preset `windows-vs2022-notls` builds without TLS at all (`--tls_enabled=false`, client `--tls false`).

### Certificate on Windows

```powershell
powershell -ExecutionPolicy Bypass -File tools\gen_cert.ps1 -OutDir certs
# without any openssl.exe on the machine: configure with -DARENA_BUILD_OPENSSL_TOOL=ON, then
powershell -ExecutionPolicy Bypass -File tools\gen_cert.ps1 -OpenSsl build\windows-vs2022\bin\Release\openssl.exe
```

### Windows specifics in the code

| Area | Linux | Windows |
|---|---|---|
| readiness | `epoll` (`net/Poller.cpp`) | `WSAPoll` over a `WSAPOLLFD` vector |
| cross-thread wakeup | `eventfd` | UDP socket connected to itself on 127.0.0.1 |
| accept | `accept4(SOCK_NONBLOCK\|SOCK_CLOEXEC)` | `accept` + `ioctlsocket(FIONBIO)` |
| port reuse | `SO_REUSEADDR` | `SO_EXCLUSIVEADDRUSE` |
| broken pipe | `SIGPIPE` ignored, `MSG_NOSIGNAL` | not applicable |
| stop signal | `SIGINT`/`SIGTERM` | `SetConsoleCtrlHandler` |
| time formatting | `localtime_r` | `localtime_s` |
| host metrics | `/proc`, `statvfs` | `GetSystemTimes`, `GlobalMemoryStatusEx`, `GetIfTable2`, psapi |
| MySQL thread init | `mysql_thread_init/end` per DB thread (same) | same; `mysql_library_init` once |
| linked libs | `pthread` + static `ssl`, `crypto`, `mariadbclient` | `ws2_32`, `iphlpapi`, `psapi`, `crypt32`, `bcrypt`, `ntdll`, `shlwapi` + the same static libraries |

`WSAPoll` is O(n) per wakeup, adequate for development and functional testing. For a Windows
production deployment replace the Windows branch of `Poller` with IOCP or `wepoll`; nothing above
`Poller` changes.

## Offline builds

* The source tree is self-contained: `third_party/` holds LibreSSL and MariaDB Connector/C, built
  by the same CMake run; CMake uses no `FetchContent`, `ExternalProject`, submodules or package
  downloads. The only `find_package` calls are `Threads` (always) and `OpenSSL` / the MySQL client
  search when `ARENA_BUNDLED_*=OFF`.
* The bundled libraries need only the C compiler of the toolchain: no Perl, NASM, curl, zstd or
  GSSAPI. LibreSSL's assembly is pre-generated and used automatically on x86-64 GCC/Clang/mingw.
* The test harness is `server/tests/TestHarness.h`; SHA-256 is implemented in `core/Sha256.cpp`;
  the monitoring page is one HTML file embedded at build time (`cmake/EmbedFile.cmake`).
* The C# projects have zero `PackageReference`s; the .NET SDK ships the `net8.0` targeting pack.
* Not bundled: Qt (only for the optional `monitor/` app) and the MySQL server itself.

Once the compiler, CMake and (for the client) the .NET SDK are installed, the machine can be
disconnected; copying the repository is enough to build everywhere.

## Cross-compile check for Windows from Linux (mingw-w64)

```bash
sudo apt install g++-mingw-w64-x86-64 wine64
cmake -S . -B build/mingw-check -G Ninja -DCMAKE_TOOLCHAIN_FILE=tools/toolchain-mingw64.cmake
cmake --build build/mingw-check -j
wine build/mingw-check/bin/arena_tests.exe
(cd build/mingw-check/bin && wine ./gameserver.exe --mesh_listen_port=17800 --listen_port=17777 --dashboard_port=18080 --db_type=file)
```

TLS and MySQL are built from `third_party/` here too (the connector's LibreSSL version probe is
pre-seeded for cross builds). This checks the Windows code path compiles and runs: the server
under wine accepts TLS connections from the C# client and passes the scenario suite. It does not
replace an MSVC build.

## C# client

```bash
cd client
dotnet build -c Release
dotnet run --project ArenaTestClient -c Release -- selftest
```

Output: `client/ArenaTestClient/bin/Release/net8.0/ArenaTestClient` (`.exe` on Windows). See
[modules/client.md](modules/client.md) and [testing-client.md](testing-client.md).
