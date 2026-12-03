find_package(GTest REQUIRED)
include(GoogleTest)

add_executable(store-client-tests store_test.cpp)
target_link_libraries(store-client-tests PRIVATE Dot::StoreClient GTest::gtest_main)
target_compile_definitions(store-client-tests PRIVATE
    FAKE_DOT_UPDATE="${CMAKE_CURRENT_SOURCE_DIR}/fake-dot-update"
    CATALOG_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/catalog.json")
gtest_discover_tests(store-client-tests)
