# Every third-party pin lives here. CI keys its dependency cache on this file's hash.
#
# Sources download once per machine into CPM_SOURCE_CACHE (env var or cache var); defaults to a per-user
# directory so worktrees share it. CPM takes a file lock per package, so concurrent configures are safe.
# Builds of the dependencies stay in each build tree. Pass -DCPM_SOURCE_CACHE=OFF to keep sources in the build tree.
if(NOT DEFINED CPM_SOURCE_CACHE AND NOT DEFINED ENV{CPM_SOURCE_CACHE})
    if(WIN32)
        file(TO_CMAKE_PATH "$ENV{LOCALAPPDATA}/CPM" _beatbox_cpm_cache)
    else()
        set(_beatbox_cpm_cache "$ENV{HOME}/.cache/CPM")
    endif()
    set(CPM_SOURCE_CACHE "${_beatbox_cpm_cache}" CACHE PATH "Directory to download CPM dependencies")
endif()
set(CPM_DONT_CREATE_PACKAGE_LOCK ON CACHE BOOL "" FORCE)
include(${CMAKE_CURRENT_LIST_DIR}/CPM.cmake)

macro(beatbox_add_juce)
    CPMAddPackage(
        NAME JUCE
        VERSION 8.0.17
        URL https://github.com/juce-framework/JUCE/archive/refs/tags/8.0.17-security.tar.gz
        URL_HASH SHA256=d37bab9f2330c50f42ba979575f6b55d5d3b23fa94221c2e57cac3abb69ac6d9
        SYSTEM YES)
endmacro()

macro(beatbox_add_catch2)
    CPMAddPackage(
        NAME Catch2
        VERSION 3.16.1
        URL https://github.com/catchorg/Catch2/archive/refs/tags/v3.16.1.tar.gz
        URL_HASH SHA256=d16bd1b8b2364918bd472cb216394acb93bde6784890df0d91bccfb3f28d777d
        SYSTEM YES
        OPTIONS "CATCH_INSTALL_DOCS OFF" "CATCH_INSTALL_EXTRAS OFF")
    list(APPEND CMAKE_MODULE_PATH ${Catch2_SOURCE_DIR}/extras)
endmacro()
