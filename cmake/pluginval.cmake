# cmake -DVERSION=<tag> -DDIR=<download dir> -DPLUGIN=<plugin path> -DSTRICTNESS=<n> -P pluginval.cmake
if(CMAKE_HOST_APPLE)
    set(platform macOS)
    set(exe ${DIR}/pluginval.app/Contents/MacOS/pluginval)
elseif(CMAKE_HOST_WIN32)
    set(platform Windows)
    set(exe ${DIR}/pluginval.exe)
else()
    set(platform Linux)
    set(exe ${DIR}/pluginval)
endif()

if(NOT EXISTS ${exe})
    set(zip ${DIR}/pluginval_${platform}.zip)
    file(DOWNLOAD https://github.com/Tracktion/pluginval/releases/download/${VERSION}/pluginval_${platform}.zip ${zip}
        STATUS status TLS_VERIFY ON)
    list(GET status 0 code)
    if(NOT code EQUAL 0)
        file(REMOVE ${zip})
        message(FATAL_ERROR "pluginval download failed: ${status}")
    endif()
    file(ARCHIVE_EXTRACT INPUT ${zip} DESTINATION ${DIR})
    file(REMOVE ${zip})
endif()

execute_process(
    COMMAND ${exe} --strictness-level ${STRICTNESS} --validate-in-process --output-dir ${DIR}/logs --validate ${PLUGIN}
    RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "pluginval failed (${result})")
endif()
