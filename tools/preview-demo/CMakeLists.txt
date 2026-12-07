# Renders each preview-kit drum and demo grooves to WAV files for listening, and times a dense pattern. The kit is plain
# C++, so it is compiled in directly rather than linking the JUCE plugin.
add_executable(beatbox_preview_demo main.cpp ${PROJECT_SOURCE_DIR}/plugin/preview/preview_kit.cpp)
target_include_directories(beatbox_preview_demo PRIVATE ${PROJECT_SOURCE_DIR}/plugin)
target_link_libraries(beatbox_preview_demo PRIVATE beatbox::core beatbox_warnings)
