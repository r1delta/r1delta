cmake_minimum_required( VERSION 3.16 )
add_module( "lib" "dmxloader" "" ${FOLDER_CONTEXT} TRUE TRUE )

start_sources()
add_sources( SOURCE_GROUP "DMX serialization"
    "dmx.cpp"
    "dmx.h"
)
end_sources()

configure_converter_sources( "dmx.cpp" )
