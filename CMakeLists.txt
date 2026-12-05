cmake_minimum_required(VERSION 3.19)
project(USearch VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(USEARCH_BUILD_TESTS "Build the tests" ON)

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets)
find_package(Threads REQUIRED)

set(CORE_SOURCES
  src/core/index.cpp
  src/core/config.cpp
  src/core/scanner.cpp
  src/core/platform.cpp
  src/core/update.cpp
  src/core/query.cpp
  src/core/search.cpp
  src/core/database.cpp
  src/core/indexmanager.cpp
  src/core/searchcontroller.cpp
)
if(WIN32)
  list(APPEND CORE_SOURCES src/core/ntfs_mft.cpp src/core/watcher_win.cpp)
elseif(APPLE)
  list(APPEND CORE_SOURCES src/core/watcher_mac.cpp)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  list(APPEND CORE_SOURCES src/core/watcher_linux.cpp)
else()
  list(APPEND CORE_SOURCES src/core/watcher_none.cpp)
endif()

add_library(usearch_core STATIC ${CORE_SOURCES})
target_include_directories(usearch_core PUBLIC src)
target_link_libraries(usearch_core PUBLIC Qt6::Core Threads::Threads)
target_compile_definitions(usearch_core PUBLIC USEARCH_VERSION="${PROJECT_VERSION}")
if(WIN32)
  target_compile_definitions(usearch_core PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE _WIN32_WINNT=0x0A00)
  target_link_libraries(usearch_core PUBLIC advapi32)
elseif(APPLE)
  target_link_libraries(usearch_core PUBLIC "-framework CoreServices")
endif()
if(MSVC)
  target_compile_options(usearch_core PUBLIC /W3 /utf-8)
else()
  target_compile_options(usearch_core PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_executable(usearch WIN32 MACOSX_BUNDLE
  src/gui/main.cpp
  src/gui/mainwindow.cpp
  src/gui/resultmodel.cpp
  src/gui/settingsdialog.cpp
  src/gui/theme.cpp
  src/gui/elevate.cpp
)
target_link_libraries(usearch PRIVATE usearch_core Qt6::Widgets)
if(WIN32)
  target_link_libraries(usearch PRIVATE dwmapi shell32)
endif()
set_target_properties(usearch PROPERTIES
  MACOSX_BUNDLE_BUNDLE_NAME USearch
  MACOSX_BUNDLE_GUI_IDENTIFIER org.usearch.USearch
  MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
  MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION})

add_executable(usearch-cli src/cli/main.cpp)
target_link_libraries(usearch-cli PRIVATE usearch_core)

include(GNUInstallDirs)
install(TARGETS usearch usearch-cli
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
  BUNDLE DESTINATION .)

if(USEARCH_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
