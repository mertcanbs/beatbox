beatbox_add_catch2()
include(Catch)

file(GLOB_RECURSE BEATBOX_TEST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/*.h)

add_executable(beatbox_core_tests ${BEATBOX_TEST_SOURCES})
# core/src too: stage tests reach their stage's Config and the dsp helpers.
target_include_directories(beatbox_core_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/core/src)
target_link_libraries(beatbox_core_tests PRIVATE beatbox::core Catch2::Catch2WithMain beatbox_warnings)
catch_discover_tests(beatbox_core_tests DISCOVERY_MODE PRE_TEST)
