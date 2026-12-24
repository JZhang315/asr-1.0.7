# ---------------------------------------------------------------------------
# arena_core : everything except main(), built as a static library so the
#              unit tests can link against the same code.
# ---------------------------------------------------------------------------
file(GLOB_RECURSE ARENA_CORE_SOURCES CONFIGURE_DEPENDS
  ${CMAKE_CURRENT_SOURCE_DIR}/src/core/*.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/src/net/*.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/src/proto/*.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/src/game/*.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/src/db/*.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/src/mesh/*.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/src/cluster/*.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/src/web/*.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/src/monitor/*.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/src/portal/*.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/src/app/*.cpp)

# The monitoring web page is kept as a plain file (server/web/monitor.html,
# editable without touching C++) and compiled into the binary at build time as
# a byte array. Changing the html re-runs this step and relinks.
set(ARENA_MONITOR_HTML ${CMAKE_CURRENT_SOURCE_DIR}/web/monitor.html)
set(ARENA_MONITOR_GEN  ${CMAKE_CURRENT_BINARY_DIR}/generated/MonitorPageData.cpp)
add_custom_command(OUTPUT ${ARENA_MONITOR_GEN}
  COMMAND ${CMAKE_COMMAND} -DINPUT=${ARENA_MONITOR_HTML} -DOUTPUT=${ARENA_MONITOR_GEN}
          -DSYMBOL=kMonitorHtml -DNAMESPACE=arena::web::embedded
          -P ${CMAKE_SOURCE_DIR}/cmake/EmbedFile.cmake
  DEPENDS ${ARENA_MONITOR_HTML} ${CMAKE_SOURCE_DIR}/cmake/EmbedFile.cmake
  COMMENT "Embedding server/web/monitor.html"
  VERBATIM)

add_library(arena_core STATIC ${ARENA_CORE_SOURCES} ${ARENA_MONITOR_GEN})
target_include_directories(arena_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)

find_package(Threads REQUIRED)
target_link_libraries(arena_core PUBLIC Threads::Threads)

if(ARENA_ENABLE_TLS)
  target_link_libraries(arena_core PUBLIC arena::tls)        # defined in third_party/CMakeLists.txt
  target_compile_definitions(arena_core PUBLIC ARENA_HAS_TLS=1)
  message(STATUS "TLS: enabled (${ARENA_TLS_DESCRIPTION})")
else()
  target_compile_definitions(arena_core PUBLIC ARENA_HAS_TLS=0)
  message(STATUS "TLS: disabled")
endif()

# MySQL storage backend. Default: the MariaDB Connector/C bundled in
# third_party/ (arena::mysql). With ARENA_BUNDLED_MYSQL=OFF an installed
# libmysqlclient (Linux), MySQL Connector/C or MariaDB Connector/C (Windows) is
# searched instead; set MYSQL_ROOT_DIR to help.
set(ARENA_HAS_MYSQL 0)
if(ARENA_ENABLE_MYSQL AND ARENA_BUNDLED_MYSQL)
  set(ARENA_HAS_MYSQL 1)
  target_link_libraries(arena_core PUBLIC arena::mysql)
  message(STATUS "MySQL: enabled (${ARENA_MYSQL_DESCRIPTION})")
elseif(ARENA_ENABLE_MYSQL)
  find_path(MYSQL_INCLUDE_DIR NAMES mysql.h
    HINTS ${MYSQL_ROOT_DIR} $ENV{MYSQL_ROOT_DIR}
    PATH_SUFFIXES include include/mysql mysql include/mariadb mariadb
    PATHS "C:/Program Files/MySQL/MySQL Connector C 6.1" "C:/Program Files/MariaDB/MariaDB Connector C 64-bit" /usr/local /opt/homebrew/opt/mysql-client)
  find_library(MYSQL_LIBRARY NAMES mysqlclient libmysql mariadbclient libmariadb mariadb
    HINTS ${MYSQL_ROOT_DIR} $ENV{MYSQL_ROOT_DIR}
    PATH_SUFFIXES lib lib64 lib/vs14 lib/mysql lib/mariadb
    PATHS "C:/Program Files/MySQL/MySQL Connector C 6.1" "C:/Program Files/MariaDB/MariaDB Connector C 64-bit" /usr/local /opt/homebrew/opt/mysql-client)
  if(MYSQL_INCLUDE_DIR AND MYSQL_LIBRARY)
    set(ARENA_HAS_MYSQL 1)
    target_include_directories(arena_core PUBLIC ${MYSQL_INCLUDE_DIR})
    target_link_libraries(arena_core PUBLIC ${MYSQL_LIBRARY})
    message(STATUS "MySQL: enabled (${MYSQL_LIBRARY})")
  else()
    message(STATUS "MySQL: client library not found, backend disabled (db_type=file only)")
  endif()
endif()
target_compile_definitions(arena_core PUBLIC ARENA_HAS_MYSQL=${ARENA_HAS_MYSQL})

if(WIN32)
  target_link_libraries(arena_core PUBLIC ws2_32 iphlpapi psapi)   # sockets, GetIfTable2, process memory info
  if(ARENA_ENABLE_TLS)
    target_link_libraries(arena_core PUBLIC crypt32)
  endif()
endif()

# ---------------------------------------------------------------------------
# gameserver executable
# ---------------------------------------------------------------------------
add_executable(gameserver ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp)
target_link_libraries(gameserver PRIVATE arena_core)

# Copy runtime assets next to the binary so "run from build dir" works.
add_custom_command(TARGET gameserver POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/config $<TARGET_FILE_DIR:gameserver>/config
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/certs  $<TARGET_FILE_DIR:gameserver>/certs)

# The player portal's web page (web/portal, React) ships prebuilt in web/portal/dist, so neither
# Node.js nor a network is needed to build the server. Copied on every build: after
# "npm run build" in web/portal, building any target refreshes the copy.
set(ARENA_PORTAL_DIST ${CMAKE_SOURCE_DIR}/web/portal/dist)
if(EXISTS ${ARENA_PORTAL_DIST}/index.html)
  add_custom_target(portal_web ALL
    COMMAND ${CMAKE_COMMAND} -E remove_directory $<TARGET_FILE_DIR:gameserver>/portal
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${ARENA_PORTAL_DIST} $<TARGET_FILE_DIR:gameserver>/portal
    COMMENT "Copying the portal web page"
    VERBATIM)
else()
  message(STATUS "Portal web page: web/portal/dist not found, only the portal API will be available")
endif()

# ---------------------------------------------------------------------------
# unit tests (own tiny harness, no external dependency)
# ---------------------------------------------------------------------------
if(ARENA_BUILD_TESTS)
  file(GLOB ARENA_TEST_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp)
  add_executable(arena_tests ${ARENA_TEST_SOURCES})
  target_link_libraries(arena_tests PRIVATE arena_core)
  add_test(NAME arena_tests COMMAND arena_tests)
endif()
