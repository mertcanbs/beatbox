beatbox_add_catch2()
include(Catch)

# Everything under tests/ except tests/plugin/ is a core test.
file(GLOB_RECURSE BEATBOX_TEST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/*.h)
list(FILTER BEATBOX_TEST_SOURCES EXCLUDE REGEX "^${CMAKE_CURRENT_SOURCE_DIR}/plugin/")

add_executable(beatbox_core_tests ${BEATBOX_TEST_SOURCES})
# core/src too: stage tests reach their stage's Config and the dsp helpers.
target_include_directories(beatbox_core_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/core/src)
target_link_libraries(beatbox_core_tests PRIVATE beatbox::core Catch2::Catch2WithMain beatbox_warnings)
catch_discover_tests(beatbox_core_tests DISCOVERY_MODE PRE_TEST)

# Plugin tests: tests/plugin/ plus the shared synthetic signals, linked against the plugin's shared code (the static
# library JUCE builds for target Beatbox), like JUCE's own format wrappers.
if(TARGET Beatbox)
    file(GLOB_RECURSE BEATBOX_PLUGIN_TEST_SOURCES CONFIGURE_DEPENDS
        ${CMAKE_CURRENT_SOURCE_DIR}/plugin/*.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/plugin/*.h)
    add_executable(beatbox_plugin_tests
        ${BEATBOX_PLUGIN_TEST_SOURCES}
        ${CMAKE_CURRENT_SOURCE_DIR}/support/signals.cpp)
    target_include_directories(beatbox_plugin_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/plugin)
    # The JUCE module headers, as the shared code sees them; SYSTEM keeps beatbox_warnings off JUCE.
    target_include_directories(beatbox_plugin_tests SYSTEM PRIVATE $<TARGET_PROPERTY:Beatbox,INCLUDE_DIRECTORIES>)
    target_link_libraries(beatbox_plugin_tests PRIVATE Beatbox beatbox::core Catch2::Catch2 beatbox_warnings)
    catch_discover_tests(beatbox_plugin_tests DISCOVERY_MODE PRE_TEST)
endif()
