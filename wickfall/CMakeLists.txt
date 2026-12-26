cmake_minimum_required(VERSION 3.22)
project(wickfall CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

set(WICKFALL_SANITIZE "" CACHE STRING "Sanitizers to build with: 'address,undefined' or 'thread'")
option(WICKFALL_PLUGIN_ONLY "Build only the offline plugin; needs nothing but a compiler" OFF)
option(WICKFALL_SYSTEM_BOOST "Use the Boost that is installed instead of the one in third_party" OFF)
if(MSVC)
  add_compile_options(/W4 /permissive- /utf-8)
else()
  add_compile_options(-Wall -Wextra -Wpedantic -Wshadow)
endif()
if(WICKFALL_SANITIZE)
  add_compile_options(-fsanitize=${WICKFALL_SANITIZE} -fno-omit-frame-pointer)
  add_link_options(-fsanitize=${WICKFALL_SANITIZE})
endif()

if(WICKFALL_SYSTEM_BOOST)
  find_package(Boost 1.75 REQUIRED)
else()  # headers only, so there is nothing to build; SYSTEM: its warnings are not ours
  add_library(wickfall_boost INTERFACE)
  target_include_directories(wickfall_boost SYSTEM INTERFACE ${CMAKE_SOURCE_DIR}/third_party/boost)
  target_compile_definitions(wickfall_boost INTERFACE BOOST_ALL_NO_LIB)  # or Visual C++ looks for compiled parts
  add_library(Boost::headers ALIAS wickfall_boost)
endif()

# Simulation engine: no networking, clocks or threads; deterministic from a seed.
set(GAME_SOURCES
  src/combat/grid.cpp src/combat/movement.cpp src/combat/damage_system.cpp src/combat/status_effects.cpp
  src/combat/triggers.cpp src/combat/ability_system.cpp
  src/combat/combat_ai.cpp src/combat/combat_instance.cpp
  src/game/content.cpp src/game/items.cpp src/game/loot.cpp src/game/pool.cpp src/game/economy.cpp src/game/roster.cpp
  src/game/player.cpp src/game/round_manager.cpp src/game/result_manager.cpp src/game/match.cpp src/game/bot.cpp)

# Offline play against bots, as a native library for the Unity client. Compiled from
# source on its own: everything hidden but its C functions, and no dependencies.
add_library(wickfall_offline SHARED
  src/offline/plugin.cpp src/offline/offline_match.cpp ${GAME_SOURCES}
  src/matchserver/command_validator.cpp src/matchserver/game_json.cpp src/matchserver/replay_recorder.cpp
  src/net/json_fields.cpp src/net/json_impl.cpp)
target_include_directories(wickfall_offline PRIVATE src)
target_link_libraries(wickfall_offline PRIVATE Boost::headers)
set_target_properties(wickfall_offline PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
if(UNIX AND NOT APPLE AND NOT WICKFALL_SANITIZE)
  target_link_options(wickfall_offline PRIVATE -static-libstdc++ -static-libgcc
    -Wl,--version-script=${CMAKE_SOURCE_DIR}/src/offline/exports.map $<$<NOT:$<CONFIG:Debug>>:-s>)
elseif(MINGW)
  target_link_options(wickfall_offline PRIVATE -static -s)
  set_target_properties(wickfall_offline PROPERTIES PREFIX "")
endif()
add_custom_target(unity_plugin
  COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_SOURCE_DIR}/unity/com.wickfall.client/Runtime/Plugins/x86_64
  COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:wickfall_offline> ${CMAKE_SOURCE_DIR}/unity/com.wickfall.client/Runtime/Plugins/x86_64
  COMMENT "Copying the offline plugin into the Unity package")
add_dependencies(unity_plugin wickfall_offline)
if(WICKFALL_PLUGIN_ONLY)
  return()
endif()

find_package(OpenSSL 3.0 REQUIRED)
find_package(Threads REQUIRED)

add_library(wickfall_game STATIC ${GAME_SOURCES})
target_include_directories(wickfall_game PUBLIC src)

# Shared by both services: framed JSON connections, options, secrets.
add_library(wickfall_net STATIC src/net/json_impl.cpp src/net/json_fields.cpp src/net/util.cpp src/net/line_conn.cpp
  src/net/https_client.cpp src/net/http_server.cpp src/net/usage.cpp src/net/tls.cpp)
target_include_directories(wickfall_net PUBLIC src)
target_link_libraries(wickfall_net PUBLIC Boost::headers OpenSSL::SSL OpenSSL::Crypto Threads::Threads)

# Deliberately not linked to wickfall_game: the coordinator knows no rules.
add_library(wickfall_coordinator_lib STATIC
  src/coordinator/session_manager.cpp src/coordinator/matchmaker.cpp
  src/coordinator/group_manager.cpp src/coordinator/profile_store.cpp
  src/coordinator/authenticator.cpp src/coordinator/progression.cpp
  src/coordinator/ranking.cpp src/coordinator/server_allocation.cpp src/coordinator/replay_store.cpp
  src/coordinator/shared_objects.cpp src/coordinator/coordinator.cpp
  src/coordinator/monitor.cpp src/coordinator/status.cpp src/coordinator/metrics.cpp src/coordinator/operator.cpp
  src/coordinator/moderation.cpp src/coordinator/journal.cpp src/coordinator/backup.cpp)
target_link_libraries(wickfall_coordinator_lib PUBLIC wickfall_net)
add_executable(wickfall_coordinator src/coordinator/main.cpp)
target_link_libraries(wickfall_coordinator PRIVATE wickfall_coordinator_lib)

add_library(wickfall_matchserver_lib STATIC
  src/matchserver/session_manager.cpp src/matchserver/command_validator.cpp src/matchserver/match_runner.cpp
  src/matchserver/replication_manager.cpp src/matchserver/spectator_manager.cpp src/matchserver/game_json.cpp src/matchserver/match_server.cpp
  src/matchserver/replay_recorder.cpp)
target_link_libraries(wickfall_matchserver_lib PUBLIC wickfall_net wickfall_game)
add_executable(wickfall_matchserver src/matchserver/main.cpp)
target_link_libraries(wickfall_matchserver PRIVATE wickfall_matchserver_lib)

add_executable(wickfall_sim src/sim_main.cpp)
target_link_libraries(wickfall_sim PRIVATE wickfall_game)

add_executable(wickfall_bench src/bench_main.cpp)
target_link_libraries(wickfall_bench PRIVATE wickfall_matchserver_lib)

add_executable(wickfall_load src/load_main.cpp)
target_link_libraries(wickfall_load PRIVATE wickfall_net)  # and with it OpenSSL

enable_testing()
find_package(GTest)
if(GTest_FOUND)
  add_executable(wickfall_tests tests/combat_test.cpp tests/items_test.cpp tests/match_test.cpp tests/services_test.cpp
    tests/offline_test.cpp src/offline/offline_match.cpp)
  target_link_libraries(wickfall_tests PRIVATE wickfall_coordinator_lib wickfall_matchserver_lib GTest::gtest_main)
  add_test(NAME unit COMMAND wickfall_tests)
endif()
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
  foreach(scenario lobby party session items monitor replays encryption operators backups weak_signal same_name recovery server_loss drain many_matches spectators battle_streaming reconnect state_updates hostile steam workflow)
    add_test(NAME e2e_${scenario} COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/e2e.py
             $<TARGET_FILE:wickfall_coordinator> $<TARGET_FILE:wickfall_matchserver> ${scenario})
    set_tests_properties(e2e_${scenario} PROPERTIES TIMEOUT 60)
  endforeach()

  add_test(NAME protocol_names COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/protocol_names.py)
  add_test(NAME docs COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/docs.py)

  # The monitor's page. Its packages have to be there already: cd monitor && npm install
  find_program(NPM npm)
  if(NPM AND EXISTS ${CMAKE_SOURCE_DIR}/monitor/node_modules)
    add_test(NAME monitor_page COMMAND ${NPM} test --silent)
    set_tests_properties(monitor_page PROPERTIES WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/monitor TIMEOUT 60)
  endif()

  # The Unity package's engine-independent code, against the real servers.
  find_program(DOTNET dotnet)
  if(DOTNET)
    set(CLIENT_OUT ${CMAKE_BINARY_DIR}/unity-client)
    add_test(NAME unity_client_build COMMAND ${DOTNET} build ${CMAKE_SOURCE_DIR}/tests/unity-client/ClientTest
             -c Release --artifacts-path ${CLIENT_OUT})
    add_test(NAME e2e_unity_client COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/e2e.py
             $<TARGET_FILE:wickfall_coordinator> $<TARGET_FILE:wickfall_matchserver> unity_client)
    add_test(NAME e2e_unity_client_3g COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/e2e.py
             $<TARGET_FILE:wickfall_coordinator> $<TARGET_FILE:wickfall_matchserver> unity_client_3g)
    set_tests_properties(e2e_unity_client_3g PROPERTIES FIXTURES_REQUIRED unity_client TIMEOUT 120
      ENVIRONMENT "WICKFALL_CLIENT_TEST=${CLIENT_OUT}/bin/ClientTest/release/ClientTest.dll")
    add_test(NAME e2e_unity_client_service COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/e2e.py
             $<TARGET_FILE:wickfall_coordinator> $<TARGET_FILE:wickfall_matchserver> unity_client_service)
    set_tests_properties(e2e_unity_client_service PROPERTIES FIXTURES_REQUIRED unity_client TIMEOUT 60
      ENVIRONMENT "WICKFALL_CLIENT_TEST=${CLIENT_OUT}/bin/ClientTest/release/ClientTest.dll")
    set_tests_properties(unity_client_build PROPERTIES FIXTURES_SETUP unity_client TIMEOUT 180)
    set_tests_properties(e2e_unity_client PROPERTIES FIXTURES_REQUIRED unity_client TIMEOUT 60
      ENVIRONMENT "WICKFALL_CLIENT_TEST=${CLIENT_OUT}/bin/ClientTest/release/ClientTest.dll")
    if(NOT WICKFALL_SANITIZE)  # .NET cannot load a sanitized library
      add_test(NAME unity_client_offline COMMAND ${DOTNET} ${CLIENT_OUT}/bin/ClientTest/release/ClientTest.dll offline)
      set_tests_properties(unity_client_offline PROPERTIES FIXTURES_REQUIRED unity_client TIMEOUT 60
        ENVIRONMENT "LD_LIBRARY_PATH=$<TARGET_FILE_DIR:wickfall_offline>")
    endif()
  endif()
endif()
