cmake_minimum_required(VERSION 3.20)
project(VirtualCityServer VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# Dependencies (everything needed to build is in third_party/ -> works on an offline network)
#   VC_BUNDLED_DEPS  : Boost 1.83 subset (header-only) + SQLite amalgamation (source)
#   VC_PREBUILT_DEPS : OpenSSL 3.5 LTS + MySQL 8.4 LTS client, prebuilt for linux-x64 / windows-x64
#                      (third_party/prebuilt/, see third_party/README.md). OFF = use system packages / vcpkg.
option(VC_BUNDLED_DEPS "Use Boost and SQLite from third_party/ instead of system packages" ON)
option(VC_PREBUILT_DEPS "Use OpenSSL and MySQL client from third_party/prebuilt/" ON)
option(VC_WITH_MYSQL "Build with MySQL support (libmysqlclient)" ON)

set(VC_THIRD_PARTY ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
set(VC_RUNTIME_DLLS "")   # Windows: DLLs copied next to the executables
if(VC_PREBUILT_DEPS)
  if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64|x64)$")
    message(FATAL_ERROR "third_party/prebuilt only has x64 binaries (processor: ${CMAKE_SYSTEM_PROCESSOR}). Use -DVC_PREBUILT_DEPS=OFF.")
  endif()
  if(WIN32)
    set(VC_PREBUILT ${VC_THIRD_PARTY}/prebuilt/windows-x64)
    set(OPENSSL_SSL_LIBRARY    ${VC_PREBUILT}/openssl/lib/libssl.lib    CACHE FILEPATH "" FORCE)
    set(OPENSSL_CRYPTO_LIBRARY ${VC_PREBUILT}/openssl/lib/libcrypto.lib CACHE FILEPATH "" FORCE)
    set(MYSQL_LIBRARY          ${VC_PREBUILT}/mysql/lib/libmysql.lib    CACHE FILEPATH "" FORCE)
    list(APPEND VC_RUNTIME_DLLS
      ${VC_PREBUILT}/openssl/bin/libssl-3-x64.dll ${VC_PREBUILT}/openssl/bin/libcrypto-3-x64.dll)
    if(VC_WITH_MYSQL)
      list(APPEND VC_RUNTIME_DLLS ${VC_PREBUILT}/mysql/bin/libmysql.dll)
    endif()
  else()
    # Static libraries: the binaries need only glibc/libstdc++ at runtime.
    set(VC_PREBUILT ${VC_THIRD_PARTY}/prebuilt/linux-x64)
    set(OPENSSL_USE_STATIC_LIBS TRUE)
    set(OPENSSL_SSL_LIBRARY    ${VC_PREBUILT}/openssl/lib/libssl.a       CACHE FILEPATH "" FORCE)
    set(OPENSSL_CRYPTO_LIBRARY ${VC_PREBUILT}/openssl/lib/libcrypto.a    CACHE FILEPATH "" FORCE)
    set(MYSQL_LIBRARY          ${VC_PREBUILT}/mysql/lib/libmysqlclient.a CACHE FILEPATH "" FORCE)
  endif()
  set(OPENSSL_INCLUDE_DIR ${VC_PREBUILT}/openssl/include CACHE PATH "" FORCE)
  set(OPENSSL_ROOT_DIR    ${VC_PREBUILT}/openssl)
  set(MYSQL_INCLUDE_DIR   ${VC_PREBUILT}/mysql/include CACHE PATH "" FORCE)
endif()

find_package(OpenSSL 3.0 REQUIRED)
find_package(Threads REQUIRED)
message(STATUS "OpenSSL ${OPENSSL_VERSION}: ${OPENSSL_SSL_LIBRARY}")

# MySQL client (production database). VC_PREBUILT_DEPS=OFF -> Linux: apt install libmysqlclient-dev ; Windows: vcpkg "libmysql".
if(VC_WITH_MYSQL)
  find_path(MYSQL_INCLUDE_DIR mysql.h PATH_SUFFIXES mysql REQUIRED)
  find_library(MYSQL_LIBRARY NAMES mysqlclient libmysql REQUIRED)
  message(STATUS "MySQL client: ${MYSQL_LIBRARY}")
  add_library(vc_mysql INTERFACE)
  target_include_directories(vc_mysql SYSTEM INTERFACE ${MYSQL_INCLUDE_DIR})
  # Static libmysqlclient needs OpenSSL after it on the link line (zlib/zstd are inside the archive).
  target_link_libraries(vc_mysql INTERFACE ${MYSQL_LIBRARY} OpenSSL::SSL OpenSSL::Crypto)
  if(UNIX)
    target_link_libraries(vc_mysql INTERFACE resolv ${CMAKE_DL_LIBS} Threads::Threads)
  endif()
endif()

add_library(vc_deps INTERFACE)
if(VC_BUNDLED_DEPS)
  # Bundled Boost headers must win over any system Boost.
  target_include_directories(vc_deps SYSTEM BEFORE INTERFACE ${VC_THIRD_PARTY}/boost)

  add_library(vc_sqlite3 STATIC ${VC_THIRD_PARTY}/sqlite3/sqlite3.c)
  target_include_directories(vc_sqlite3 SYSTEM PUBLIC ${VC_THIRD_PARTY}/sqlite3)
  target_compile_definitions(vc_sqlite3 PRIVATE
    SQLITE_THREADSAFE=1 SQLITE_DEFAULT_WAL_SYNCHRONOUS=1 SQLITE_OMIT_LOAD_EXTENSION SQLITE_DQS=0 SQLITE_USE_ALLOCA)
  set_target_properties(vc_sqlite3 PROPERTIES POSITION_INDEPENDENT_CODE ON)
  if(NOT MSVC)
    target_compile_options(vc_sqlite3 PRIVATE -w)
  endif()
  target_link_libraries(vc_deps INTERFACE vc_sqlite3)
else()
  if(POLICY CMP0167)
    cmake_policy(SET CMP0167 NEW)
  endif()
  find_package(Boost 1.81 REQUIRED)           # header-only use (Asio, Beast, JSON via src.hpp)
  find_package(SQLite3 REQUIRED)
  target_link_libraries(vc_deps INTERFACE Boost::boost SQLite::SQLite3)
endif()

# Image codecs for the media service (Linux: libjpeg-turbo8-dev libpng-dev libwebp-dev; Windows: vcpkg)
find_package(JPEG REQUIRED)
find_package(PNG REQUIRED)
find_path(WEBP_INCLUDE_DIR webp/decode.h REQUIRED)
find_library(WEBP_LIBRARY NAMES webp libwebp REQUIRED)

# ---- shared core: common utilities + database layer
file(GLOB VC_CORE_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/common/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/db/*.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/src/cluster/*.cpp)
add_library(vc_core STATIC ${VC_CORE_SOURCES})
target_include_directories(vc_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(vc_core PUBLIC
  VC_VERSION="${PROJECT_VERSION}"
  BOOST_ASIO_NO_DEPRECATED
  BOOST_ALL_NO_LIB)                            # no MSVC auto-linking: everything is header-only
target_link_libraries(vc_core PUBLIC vc_deps OpenSSL::SSL OpenSSL::Crypto Threads::Threads)
if(VC_WITH_MYSQL)
  target_compile_definitions(vc_core PUBLIC VC_WITH_MYSQL)
  target_link_libraries(vc_core PUBLIC vc_mysql)
endif()

# ---- game server
file(GLOB VC_SERVER_SOURCES CONFIGURE_DEPENDS
  ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/src/game/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/net/*.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/src/admin/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/telemetry/*.cpp)
add_executable(virtualcity-server ${VC_SERVER_SOURCES})
target_link_libraries(virtualcity-server PRIVATE vc_core)

# ---- media service (photo upload / processing / download)
file(GLOB VC_MEDIA_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/media/*.cpp)
add_executable(virtualcity-media ${VC_MEDIA_SOURCES})
target_include_directories(virtualcity-media SYSTEM PRIVATE ${WEBP_INCLUDE_DIR})
target_link_libraries(virtualcity-media PRIVATE vc_core JPEG::JPEG PNG::PNG ${WEBP_LIBRARY})

# ---- login gateway (cluster mode, PROTOCOL.md §9)
add_executable(virtualcity-gateway ${CMAKE_CURRENT_SOURCE_DIR}/src/gateway/Gateway.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/net/Listener.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/src/net/Session.cpp)
target_link_libraries(virtualcity-gateway PRIVATE vc_core)

foreach(t vc_core virtualcity-server virtualcity-media virtualcity-gateway)
  if(MSVC)
    # /wd4100: unused parameters (same policy as -Wno-unused-parameter on GCC/Clang)
    # /wd4702: "unreachable code" reported inside Boost.Asio headers at code generation (not suppressible by /external)
    target_compile_options(${t} PRIVATE /W4 /permissive- /utf-8 /bigobj /Zc:__cplusplus /wd4100 /wd4702)
    # _CRT_SECURE_NO_WARNINGS: we use portable std::getenv / sscanf, not the MSVC-only *_s variants
    target_compile_definitions(${t} PRIVATE _WIN32_WINNT=0x0A00 NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
  else()
    target_compile_options(${t} PRIVATE -Wall -Wextra -Wno-unused-parameter)
  endif()
endforeach()
if(MSVC)
  target_link_libraries(vc_core PUBLIC ws2_32 mswsock iphlpapi psapi crypt32)
endif()

# Copy runtime config next to the binary for convenience (VS2022 "Debug" target uses build dir).
add_custom_command(TARGET virtualcity-server POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/config $<TARGET_FILE_DIR:virtualcity-server>/config)

# Windows: put the prebuilt DLLs next to the executables (build dir and install dir).
if(VC_RUNTIME_DLLS)
  foreach(t virtualcity-server virtualcity-media virtualcity-gateway)
    add_custom_command(TARGET ${t} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different ${VC_RUNTIME_DLLS} $<TARGET_FILE_DIR:${t}>)
  endforeach()
  install(FILES ${VC_RUNTIME_DLLS} DESTINATION bin)
endif()

install(TARGETS virtualcity-server virtualcity-media virtualcity-gateway RUNTIME DESTINATION bin)
install(DIRECTORY config/ DESTINATION etc/virtualcity)
