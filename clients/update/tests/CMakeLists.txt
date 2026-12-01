find_package(GTest REQUIRED)
include(GoogleTest)

add_executable(update-client-tests update_test.cpp)
target_link_libraries(update-client-tests PRIVATE Dot::UpdateClient GTest::gtest_main)
target_compile_definitions(update-client-tests PRIVATE
    FAKE_DOT_UPDATE="${CMAKE_CURRENT_SOURCE_DIR}/fake-dot-update")
gtest_discover_tests(update-client-tests)
