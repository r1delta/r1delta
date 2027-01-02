cmake_minimum_required( VERSION 3.16 )
add_module( "lib" "datacache" "" ${FOLDER_CONTEXT} TRUE TRUE )

start_sources()
add_sources( SOURCE_GROUP "Studio model cache"
    "mdlcache.cpp"
    "mdlcache.h"
    "model_sequence_order.h"
)
add_sources( SOURCE_GROUP "Studio model conversion"
    "model_convert.cpp"
    "model_convert.h"
    "modelcache_blob.cpp"
    "modelcache_blob.h"
)
end_sources()

configure_converter_sources( "model_convert.cpp" "modelcache_blob.cpp" )
