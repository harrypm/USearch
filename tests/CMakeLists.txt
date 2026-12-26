find_package(Qt6 REQUIRED COMPONENTS Test)

function(usearch_test name)
  add_executable(${name} ${name}.cpp ${ARGN})
  target_link_libraries(${name} PRIVATE usearch_core Qt6::Test)
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
  add_test(NAME ${name} COMMAND ${name})
  set_tests_properties(${name} PROPERTIES TIMEOUT 300 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endfunction()

usearch_test(tst_query)
usearch_test(tst_scanner)
usearch_test(tst_manager)
usearch_test(tst_ntfs)
usearch_test(tst_crypto)
usearch_test(tst_dupes)
usearch_test(tst_update)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  usearch_test(tst_mounts)
endif()
target_include_directories(tst_crypto PRIVATE ${PROJECT_SOURCE_DIR}/third_party/monocypher)
usearch_test(tst_gui
  ${PROJECT_SOURCE_DIR}/src/gui/mainwindow.cpp
  ${PROJECT_SOURCE_DIR}/src/gui/resultmodel.cpp
  ${PROJECT_SOURCE_DIR}/src/gui/settingsdialog.cpp
  ${PROJECT_SOURCE_DIR}/src/gui/theme.cpp
  ${PROJECT_SOURCE_DIR}/src/gui/elevate.cpp
  ${PROJECT_SOURCE_DIR}/src/gui/securitydialogs.cpp
  ${PROJECT_SOURCE_DIR}/src/gui/openwith.cpp
  ${PROJECT_SOURCE_DIR}/src/gui/updatedialog.cpp)
target_link_libraries(tst_gui PRIVATE Qt6::Widgets)
if(WIN32)
  target_link_libraries(tst_gui PRIVATE dwmapi shell32 shlwapi ole32 uuid)
endif()
