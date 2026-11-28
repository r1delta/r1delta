cmake_minimum_required( VERSION 3.16 )
add_module( "lib" "mcp" "vpc" ${FOLDER_CONTEXT} TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Private"
    "capture.cpp"
    "capture.h"
    "json.h"
    "nutscan.cpp"
    "nutscan.h"
    "search.cpp"
    "server.cpp"
    "server.h"
    "tools.cpp"
    "tools.h"
    "vmtask.cpp"
    "vmtask.h"
)

end_sources()
