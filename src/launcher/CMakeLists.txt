cmake_minimum_required( VERSION 3.16 )
add_module( "lib" "launcher" "vpc" ${FOLDER_CONTEXT} TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Runtime"
    "dll_load_diagnostics.cpp"
    "dll_load_diagnostics.h"
    "launcher.cpp"
    "launcher.h"
)

add_sources( SOURCE_GROUP "Dedicated"
    "adminserver_hooks.cpp"
    "launcher_dedicated.cpp"
    "launcher_dedicated.h"
    "launcher_dedicated_gui.cpp"
    "launcher_dedicated_gui.h"
)

end_sources()

add_subdirectory( "${CMAKE_SOURCE_DIR}/tests/launcher" "${CMAKE_BINARY_DIR}/tests/launcher" )
