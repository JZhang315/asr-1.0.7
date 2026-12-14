# third_party/CMakeLists.txt - libraries bundled with the source so the server
# builds offline. Only a C/C++ compiler and CMake are needed; Qt (used by the
# optional monitor app only) is the one dependency that is not bundled.
#
#   libressl-4.4.1/              TLS with the OpenSSL API  -> targets ssl, crypto   (ARENA_BUNDLED_TLS, default ON)
#   mariadb-connector-c-3.4.12/  MySQL client, <mysql.h>   -> target mariadbclient  (ARENA_BUNDLED_MYSQL, default ON)
#
# This file exposes two interface targets that server/CMakeLists.txt links:
#   arena::tls    the TLS library (bundled LibreSSL, or the installed OpenSSL when ARENA_BUNDLED_TLS=OFF)
#   arena::mysql  the MySQL client (bundled Connector/C, or an installed client library when ARENA_BUNDLED_MYSQL=OFF)
# See third_party/README.md for versions, licenses, checksums and how to upgrade.

# CMake 4 refuses projects whose cmake_minimum_required() is below 3.5 (the
# zlib shipped inside the connector says 2.4.4). This keeps them configurable.
if(NOT DEFINED CMAKE_POLICY_VERSION_MINIMUM)
  set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
endif()

set(ARENA_LIBRESSL_VERSION 4.4.1)
set(ARENA_MARIADB_VERSION  3.4.12)
set(ARENA_LIBRESSL_DIR ${CMAKE_CURRENT_SOURCE_DIR}/libressl-${ARENA_LIBRESSL_VERSION})
set(ARENA_MARIADB_DIR  ${CMAKE_CURRENT_SOURCE_DIR}/mariadb-connector-c-${ARENA_MARIADB_VERSION})

# The MySQL connector needs a crypto library as well (RSA for MySQL 8's
# caching_sha2_password, TLS to the database), so the TLS library is built
# whenever either consumer wants it.
set(_need_tls_lib OFF)
if(ARENA_ENABLE_TLS OR (ARENA_ENABLE_MYSQL AND ARENA_BUNDLED_MYSQL))
  set(_need_tls_lib ON)
endif()

# ---------------------------------------------------------------------------
# TLS: bundled LibreSSL (CMake-only build, no Perl/NASM) or installed OpenSSL
# ---------------------------------------------------------------------------
if(_need_tls_lib)
  add_library(arena_tls INTERFACE)
  add_library(arena::tls ALIAS arena_tls)
  if(ARENA_BUNDLED_TLS)
    if(NOT EXISTS ${ARENA_LIBRESSL_DIR}/CMakeLists.txt)
      message(FATAL_ERROR "bundled LibreSSL not found at ${ARENA_LIBRESSL_DIR} (set ARENA_BUNDLED_TLS=OFF to use an installed OpenSSL)")
    endif()
    set(LIBRESSL_SKIP_INSTALL ON)
    set(LIBRESSL_APPS ${ARENA_BUILD_OPENSSL_TOOL})   # openssl(1) for making certificates offline
    set(LIBRESSL_TESTS OFF)
    set(ENABLE_NC OFF)
    set(BUILD_SHARED_LIBS OFF)                       # static libcrypto/libssl linked into gameserver
    add_subdirectory(${ARENA_LIBRESSL_DIR} libressl EXCLUDE_FROM_ALL)
    target_link_libraries(arena_tls INTERFACE ssl crypto)
    target_include_directories(arena_tls INTERFACE ${ARENA_LIBRESSL_DIR}/include)
    set(ARENA_TLS_DESCRIPTION "bundled LibreSSL ${ARENA_LIBRESSL_VERSION}")
    if(ARENA_BUILD_OPENSSL_TOOL AND TARGET openssl)
      # bin/openssl: make certificates (tools/gen_cert.*) on machines without an OpenSSL install
      set_target_properties(openssl PROPERTIES EXCLUDE_FROM_ALL FALSE RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
    endif()

    # Let the connector's "IF(NOT OPENSSL_FOUND) FIND_PACKAGE(OpenSSL)" pick the bundled library.
    set(OPENSSL_FOUND TRUE)
    set(OPENSSL_INCLUDE_DIR ${ARENA_LIBRESSL_DIR}/include)
    set(OPENSSL_SSL_LIBRARY ssl)
    set(OPENSSL_CRYPTO_LIBRARY crypto)
    set(OPENSSL_LIBRARIES ssl crypto)
    set(OPENSSL_VERSION "LibreSSL ${ARENA_LIBRESSL_VERSION}")
    if(CMAKE_CROSSCOMPILING)
      # The connector runs a tiny program to read the LibreSSL version string; it cannot run it when cross-compiling.
      set(LIBRESSL_RESULT 0 CACHE STRING "preset for cross builds" FORCE)
      set(LIBRESSL_RESULT__TRYRUN_OUTPUT "LibreSSL ${ARENA_LIBRESSL_VERSION}" CACHE STRING "preset for cross builds" FORCE)
    endif()
  else()
    find_package(OpenSSL REQUIRED)
    target_link_libraries(arena_tls INTERFACE OpenSSL::SSL OpenSSL::Crypto)
    set(ARENA_TLS_DESCRIPTION "installed OpenSSL ${OPENSSL_VERSION}")
  endif()
  set(ARENA_TLS_DESCRIPTION "${ARENA_TLS_DESCRIPTION}" PARENT_SCOPE)
endif()

# ---------------------------------------------------------------------------
# MySQL client: bundled MariaDB Connector/C (static, with the auth plugins
# MySQL 8 needs compiled in) or an installed client library (found in server/)
# ---------------------------------------------------------------------------
if(ARENA_ENABLE_MYSQL AND ARENA_BUNDLED_MYSQL)
  if(NOT EXISTS ${ARENA_MARIADB_DIR}/CMakeLists.txt)
    message(FATAL_ERROR "bundled MariaDB Connector/C not found at ${ARENA_MARIADB_DIR} (set ARENA_BUNDLED_MYSQL=OFF to use an installed client library)")
  endif()
  # Connector options (its CMake uses a 3.12 policy level, so force the cache entries).
  set(WITH_SSL            OPENSSL CACHE STRING "" FORCE)   # bundled LibreSSL or the installed OpenSSL found above
  set(WITH_UNIT_TESTS     OFF     CACHE BOOL   "" FORCE)
  set(WITH_CURL           OFF     CACHE BOOL   "" FORCE)
  set(WITH_EXTERNAL_ZLIB  OFF     CACHE BOOL   "" FORCE)   # uses the zlib shipped in the connector's external/
  set(WITH_MYSQLCOMPAT    OFF     CACHE BOOL   "" FORCE)
  set(WITH_DOCS           OFF     CACHE BOOL   "" FORCE)
  set(WITH_MSI            OFF     CACHE BOOL   "" FORCE)
  set(WITH_SIGNCODE       OFF     CACHE BOOL   "" FORCE)
  set(WITH_DYNCOL         OFF     CACHE BOOL   "" FORCE)
  # Plugins: everything the server uses is linked statically, nothing is loaded at run time.
  set(CLIENT_PLUGIN_CACHING_SHA2_PASSWORD STATIC)   # MySQL 8 default authentication
  set(CLIENT_PLUGIN_SHA256_PASSWORD       STATIC)
  set(CLIENT_PLUGIN_DIALOG                OFF)
  set(CLIENT_PLUGIN_CLIENT_ED25519        OFF)
  set(CLIENT_PLUGIN_PARSEC                OFF)
  set(CLIENT_PLUGIN_AUTH_GSSAPI_CLIENT    OFF)
  set(CLIENT_PLUGIN_MYSQL_OLD_PASSWORD    OFF)
  set(CLIENT_PLUGIN_MYSQL_CLEAR_PASSWORD  OFF)
  set(CLIENT_PLUGIN_PVIO_NPIPE            STATIC)   # Windows-only transports; the connector has no OFF for them
  set(CLIENT_PLUGIN_PVIO_SHMEM            STATIC)
  set(CLIENT_PLUGIN_ZSTD                  OFF)
  set(CLIENT_PLUGIN_REMOTE_IO             OFF)
  set(CLIENT_PLUGIN_REPLICATION           OFF)
  add_subdirectory(${ARENA_MARIADB_DIR} mariadb EXCLUDE_FROM_ALL)
  add_library(arena_mysql INTERFACE)
  add_library(arena::mysql ALIAS arena_mysql)
  target_link_libraries(arena_mysql INTERFACE mariadbclient)
  target_include_directories(arena_mysql INTERFACE
    ${ARENA_MARIADB_DIR}/include                      # mysql.h
    ${CMAKE_CURRENT_BINARY_DIR}/mariadb/include)      # generated mariadb_version.h / ma_config.h
  set(ARENA_MYSQL_DESCRIPTION "bundled MariaDB Connector/C ${ARENA_MARIADB_VERSION}" PARENT_SCOPE)
endif()
