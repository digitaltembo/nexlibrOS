add_executable(NavigationHistoryTest NavigationHistoryTest.cpp)

target_include_directories(NavigationHistoryTest PRIVATE ../../src)

target_link_libraries(NavigationHistoryTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(NavigationHistoryTest)
