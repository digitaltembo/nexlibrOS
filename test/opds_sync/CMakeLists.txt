add_executable(OpdsSyncTest
  OpdsSyncTest.cpp
  ${REPO_ROOT}/src/util/OpdsSync.cpp
  ${REPO_ROOT}/src/util/OpdsFilename.cpp
  ${REPO_ROOT}/src/util/StringUtils.cpp
  ${REPO_ROOT}/src/util/UrlUtils.cpp
  ${REPO_ROOT}/lib/LibraryIndex/LibraryText.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
)
target_include_directories(OpdsSyncTest PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/stubs
  ${REPO_ROOT}/src/util
  ${REPO_ROOT}/lib/LibraryIndex
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/lib/Utf8
)
target_link_libraries(OpdsSyncTest PRIVATE crosspoint_test_common GTest::gtest_main)
gtest_discover_tests(OpdsSyncTest)
