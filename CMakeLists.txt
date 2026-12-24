cmake_minimum_required(VERSION 3.16)
project(ArenaServer VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# TLS is on by default. Pass -DARENA_ENABLE_TLS=OFF to build without OpenSSL
# (plain TCP only). This keeps offline builds possible on machines that do not
# have OpenSSL installed yet.
option(ARENA_ENABLE_TLS   "Build with TLS support (OpenSSL API)" ON)
option(ARENA_ENABLE_MYSQL "Build the MySQL storage backend"     ON)
option(ARENA_BUILD_TESTS  "Build unit tests"                    ON)

# Offline builds: the TLS library and the MySQL client library ship in
# third_party/ and are built as part of this project. Turn these OFF to link
# an installed OpenSSL / MySQL (MariaDB) client library instead.
option(ARENA_BUNDLED_TLS        "Build the bundled LibreSSL (third_party/) instead of using an installed OpenSSL" ON)
option(ARENA_BUNDLED_MYSQL      "Build the bundled MariaDB Connector/C (third_party/) instead of using an installed MySQL client library" ON)
option(ARENA_BUILD_OPENSSL_TOOL "Also build LibreSSL's openssl command line tool (certificates on machines without OpenSSL)" OFF)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

# Third-party code is added before the project's warning flags so those apply
# only to our own sources.
add_subdirectory(third_party)

if(MSVC)
  add_compile_options(/W4 /permissive- /Zc:__cplusplus /utf-8 /MP)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0601)
else()
  add_compile_options(-Wall -Wextra -Wpedantic -Wno-unused-parameter)
endif()

if(ARENA_BUILD_TESTS)
  enable_testing()          # in the top-level directory, otherwise ctest finds no tests in the build root
endif()
add_subdirectory(server)

option(ARENA_BUILD_MONITOR "Build the Qt monitoring application (needs Qt 6 or 5)" OFF)
if(ARENA_BUILD_MONITOR)
  add_subdirectory(monitor)
endif()
