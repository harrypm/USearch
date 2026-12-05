cmake_minimum_required(VERSION 3.19)
project(USearch VERSION 0.1.0 LANGUAGES C CXX)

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
  src/core/crypto.cpp
  src/core/duplicates.cpp
  third_party/monocypher/monocypher.c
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
target_include_directories(usearch_core PUBLIC src PRIVATE third_party/monocypher)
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

if(WIN32)
  enable_language(RC)
  set(USEARCH_PLATFORM_ICON assets/usearch.rc)
elseif(APPLE)
  set(USEARCH_PLATFORM_ICON assets/icons/usearch.icns)
  set_source_files_properties(assets/icons/usearch.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
endif()

add_executable(usearch WIN32 MACOSX_BUNDLE
  ${USEARCH_PLATFORM_ICON}
  src/gui/main.cpp
  src/gui/mainwindow.cpp
  src/gui/resultmodel.cpp
  src/gui/settingsdialog.cpp
  src/gui/theme.cpp
  src/gui/elevate.cpp
  src/gui/securitydialogs.cpp
)
target_link_libraries(usearch PRIVATE usearch_core Qt6::Widgets)
qt_add_resources(usearch "usearch_icons" PREFIX "/" BASE assets FILES
  assets/icons/usearch-16.png assets/icons/usearch-24.png assets/icons/usearch-32.png
  assets/icons/usearch-48.png assets/icons/usearch-64.png assets/icons/usearch-128.png
  assets/icons/usearch-256.png assets/icons/usearch-512.png)
if(WIN32)
  target_link_libraries(usearch PRIVATE dwmapi shell32)
endif()
set_target_properties(usearch PROPERTIES
  MACOSX_BUNDLE_BUNDLE_NAME USearch
  MACOSX_BUNDLE_GUI_IDENTIFIER org.usearch.USearch
  MACOSX_BUNDLE_ICON_FILE usearch.icns
  MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
  MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION})

add_executable(usearch-cli src/cli/main.cpp)
target_link_libraries(usearch-cli PRIVATE usearch_core)

include(GNUInstallDirs)
install(TARGETS usearch usearch-cli
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
  BUNDLE DESTINATION .)
if(UNIX AND NOT APPLE)
  install(FILES assets/usearch.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  foreach(size 16 24 32 48 64 128 256 512)
    install(FILES assets/icons/usearch-${size}.png
      DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${size}x${size}/apps RENAME usearch.png)
  endforeach()
  install(FILES assets/usearch.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
endif()

if(USEARCH_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

# Linux .deb (cpack -G DEB). Library dependencies come from dpkg-shlibdeps.
if(UNIX AND NOT APPLE)
  set(CPACK_PACKAGE_NAME usearch)
  set(CPACK_PACKAGE_VENDOR "USearch")
  set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Instant file name search (Universal Search)")
  set(CPACK_PACKAGE_INSTALL_DIRECTORY /usr)
  set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
  set(CPACK_DEBIAN_PACKAGE_MAINTAINER "harrypm")
  set(CPACK_DEBIAN_PACKAGE_SECTION utils)
  set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
  set(CPACK_DEBIAN_PACKAGE_DEPENDS "qt6-qpa-plugins")
  set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
  set(CPACK_RESOURCE_FILE_LICENSE ${PROJECT_SOURCE_DIR}/LICENSE)
  include(CPack)
endif()
