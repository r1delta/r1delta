cmake_minimum_required( VERSION 3.16 )
add_module( "lib" "particles" "" ${FOLDER_CONTEXT} TRUE TRUE )

start_sources()
add_sources( SOURCE_GROUP "Particle conversion"
    "particle_convert.cpp"
    "particle_convert.h"
    "particle_convert_tables.inc"
    "particle_requests.cpp"
    "particle_requests.h"
    "particle_requests.inc"
)
end_sources()

configure_converter_sources( "particle_convert.cpp" "particle_requests.cpp" )
target_link_libraries( ${PROJECT_NAME} PUBLIC "dmxloader" )
