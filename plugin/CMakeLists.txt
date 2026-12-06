beatbox_add_juce()

set(BEATBOX_PLUGIN_FORMATS VST3 Standalone)
if(APPLE)
    list(APPEND BEATBOX_PLUGIN_FORMATS AU)
endif()

juce_add_plugin(Beatbox
    PRODUCT_NAME "Beatbox"
    COMPANY_NAME "mertcanbs"
    BUNDLE_ID io.github.mertcanbs.beatbox
    PLUGIN_MANUFACTURER_CODE Mcbs
    PLUGIN_CODE Bbox
    FORMATS ${BEATBOX_PLUGIN_FORMATS}
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT TRUE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    VST3_CATEGORIES Fx Tools
    AU_MAIN_TYPE kAudioUnitType_Effect
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "Beatbox records your voice to turn it into a drum pattern."
    COPY_PLUGIN_AFTER_BUILD FALSE)

file(GLOB_RECURSE BEATBOX_PLUGIN_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/*.h)
target_sources(Beatbox PRIVATE ${BEATBOX_PLUGIN_SOURCES})
target_include_directories(Beatbox PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

target_compile_definitions(Beatbox PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(Beatbox
    PRIVATE
        beatbox::core
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# Downloads a pluginval release binary into the build tree on first use and validates the VST3.
set(BEATBOX_PLUGINVAL_VERSION v1.0.4)
add_custom_target(pluginval
    COMMAND ${CMAKE_COMMAND}
        -DVERSION=${BEATBOX_PLUGINVAL_VERSION}
        -DDIR=${CMAKE_BINARY_DIR}/pluginval
        -DPLUGIN=$<GENEX_EVAL:$<TARGET_PROPERTY:Beatbox_VST3,JUCE_PLUGIN_ARTEFACT_FILE>>
        -DSTRICTNESS=5
        -P ${PROJECT_SOURCE_DIR}/cmake/pluginval.cmake
    DEPENDS Beatbox_VST3
    USES_TERMINAL
    VERBATIM)
