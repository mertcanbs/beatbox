# dr_wav: public domain or MIT-0. nlohmann/json: MIT.
CPMAddPackage(
    NAME dr_libs
    VERSION 0.14.6
    URL https://github.com/mackron/dr_libs/archive/refs/tags/wav-0.14.6.tar.gz
    URL_HASH SHA256=8497d58110bb0e4cac07a012ead1602b5e0deef37506ace34f5d7e6523586fc5
    DOWNLOAD_ONLY YES)
CPMAddPackage(
    NAME nlohmann_json
    VERSION 3.12.0
    URL https://github.com/nlohmann/json/releases/download/v3.12.0/include.zip
    URL_HASH SHA256=b8cb0ef2dd7f57f18933997c9934bb1fa962594f701cd5a8d3c2c80541559372
    DOWNLOAD_ONLY YES)
find_package(Threads REQUIRED)

# Third-party implementation kept apart so the project's warning flags never see it.
add_library(beatbox_eval_dr_wav STATIC dr_wav.c)
target_include_directories(beatbox_eval_dr_wav SYSTEM PUBLIC ${dr_libs_SOURCE_DIR})

add_library(beatbox_eval_lib STATIC metrics.cpp metrics.h takes.cpp takes.h report.cpp report.h)
target_include_directories(beatbox_eval_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(beatbox_eval_lib SYSTEM PRIVATE ${nlohmann_json_SOURCE_DIR}/single_include)
target_link_libraries(beatbox_eval_lib PUBLIC beatbox::core PRIVATE beatbox_eval_dr_wav beatbox_warnings)

add_executable(beatbox_eval main.cpp)
target_link_libraries(beatbox_eval PRIVATE beatbox_eval_lib Threads::Threads beatbox_warnings)

if(BEATBOX_BUILD_TESTS)
    beatbox_add_catch2()
    include(Catch)
    add_executable(beatbox_eval_tests metrics_test.cpp)
    target_link_libraries(beatbox_eval_tests PRIVATE beatbox_eval_lib Catch2::Catch2WithMain beatbox_warnings)
    catch_discover_tests(beatbox_eval_tests DISCOVERY_MODE PRE_TEST)
endif()
