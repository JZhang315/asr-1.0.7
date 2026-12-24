# arena_monitor - Qt desktop monitoring application for the Arena server.
# Builds standalone (cmake -S monitor -B build/monitor) or as a subdirectory
# of the top-level project (-DARENA_BUILD_MONITOR=ON). Needs Qt 6 or Qt 5.15
# (Widgets + Network); charts and gauges are painted with QPainter, so no
# QtCharts / WebEngine is required.
cmake_minimum_required(VERSION 3.16)
project(ArenaMonitor VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# Standalone build: same warning level and bin/ layout as the top-level project.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  if(MSVC)
    add_compile_options(/W4 /permissive- /Zc:__cplusplus /utf-8 /MP)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
  else()
    add_compile_options(-Wall -Wextra -Wpedantic -Wno-unused-parameter)
  endif()
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
endif()

find_package(Qt6 COMPONENTS Widgets Network QUIET)
if(Qt6_FOUND)
  set(ARENA_MONITOR_QT_LIBS Qt6::Widgets Qt6::Network)
  message(STATUS "arena_monitor: using Qt ${Qt6_VERSION}")
else()
  find_package(Qt5 5.15 COMPONENTS Widgets Network REQUIRED)
  set(ARENA_MONITOR_QT_LIBS Qt5::Widgets Qt5::Network)
  message(STATUS "arena_monitor: using Qt ${Qt5_VERSION}")
endif()

set(ARENA_MONITOR_SOURCES
  src/main.cpp
  src/Theme.h
  src/Units.h
  src/Units.cpp
  src/MetricsClient.h
  src/MetricsClient.cpp
  src/PanelSpec.h
  src/DashboardPage.h
  src/DashboardPage.cpp
  src/TopBar.h
  src/TopBar.cpp
  src/MainWindow.h
  src/MainWindow.cpp
  src/widgets/PanelFrame.h
  src/widgets/PanelFrame.cpp
  src/widgets/RowHeader.h
  src/widgets/RowHeader.cpp
  src/widgets/GaugeWidget.h
  src/widgets/GaugeWidget.cpp
  src/widgets/StatWidget.h
  src/widgets/StatWidget.cpp
  src/widgets/PressureWidget.h
  src/widgets/PressureWidget.cpp
  src/widgets/TimeSeriesWidget.h
  src/widgets/TimeSeriesWidget.cpp
  src/widgets/TableWidget.h
  src/widgets/TableWidget.cpp)

add_executable(arena_monitor WIN32 MACOSX_BUNDLE ${ARENA_MONITOR_SOURCES})
target_include_directories(arena_monitor PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(arena_monitor PRIVATE ${ARENA_MONITOR_QT_LIBS})
target_compile_definitions(arena_monitor PRIVATE ARENA_MONITOR_VERSION="${PROJECT_VERSION}")
if(MSVC)
  # Keep a console for --help / --screenshot output when started from a shell.
  set_target_properties(arena_monitor PROPERTIES WIN32_EXECUTABLE OFF)
endif()
