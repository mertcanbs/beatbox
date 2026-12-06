file(GLOB_RECURSE BEATBOX_CORE_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.h
    ${CMAKE_CURRENT_SOURCE_DIR}/include/*.h)

add_library(beatbox_core STATIC ${BEATBOX_CORE_SOURCES})
add_library(beatbox::core ALIAS beatbox_core)
target_include_directories(beatbox_core
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(beatbox_core PUBLIC cxx_std_20)
target_compile_definitions(beatbox_core PRIVATE BEATBOX_VERSION="${PROJECT_VERSION}")
target_link_libraries(beatbox_core PRIVATE beatbox_warnings)
set_target_properties(beatbox_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
