cmake_minimum_required( VERSION 3.16 )
add_module( "lib" "mathlib" "vpc" ${FOLDER_CONTEXT} TRUE TRUE )

start_sources()
add_sources( SOURCE_GROUP "Private"
    "mathlib_base.cpp"
)
add_sources( SOURCE_GROUP "Public"
    "${ENGINE_SOURCE_DIR}/public/mathlib/mathlib.h"
)
end_sources()
