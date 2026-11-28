cmake_minimum_required( VERSION 3.16 )
add_module( "lib" "rtech" "" ${FOLDER_CONTEXT} TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "RPak"
    "pakfile.h"
    "pakparse.cpp"
    "pakdecode.h"
    "pakdecode.cpp"
    "asset_headers/texture.h"
    "asset_headers/material.h"
    "asset_headers/shaderset.h"
    "THIRD_PARTY_NOTICES.txt"
)

add_sources( SOURCE_GROUP "rBSP"
    "bsp/bspfile.h"
    "bsp/bsp_convert.cpp"
    "bsp/bsp_convert.h"
    "bsp/bsp_convert_internal.h"
    "bsp/bsp_materials.cpp"
    "bsp/bsp_materials.h"
    "bsp/bsp_edit.cpp"
    "bsp/bsp_edit.h"
    "bsp/bsp_entity_lighting.cpp"
    "bsp/bsp_entity_lighting.h"
    "bsp/r2patch.h"
    "bsp/collision.cpp"
    "bsp/cubemaps.cpp"
    "bsp/lighting.cpp"
    "bsp/meshclip.cpp"
    "bsp/physics.cpp"
    "bsp/shadow.cpp"
    "bsp/sprp.cpp"
    "bsp/sprp.h"
    "bsp/tangents.cpp"
    "bsp/tricoll.cpp"
    "bsp/vcalpha.cpp"
    "bsp/trigger_brush.cpp"
    "bsp/trigger_brush.h"
)

end_sources()

get_target_property( RTECH_CONVERTER_SOURCES ${PROJECT_NAME} SOURCES )
list( FILTER RTECH_CONVERTER_SOURCES INCLUDE REGEX "[.]cpp$" )
configure_converter_sources( ${RTECH_CONVERTER_SOURCES} )
