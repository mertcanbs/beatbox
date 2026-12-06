# Each tool with a CMakeLists.txt joins the build on its own; no edits here when a tool is added.
file(GLOB BEATBOX_TOOL_LISTS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*/CMakeLists.txt)
foreach(list_file IN LISTS BEATBOX_TOOL_LISTS)
    get_filename_component(tool_dir ${list_file} DIRECTORY)
    add_subdirectory(${tool_dir})
endforeach()
