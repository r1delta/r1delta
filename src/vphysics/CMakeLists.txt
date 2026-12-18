cmake_minimum_required( VERSION 3.16 )
add_module( "lib" "vphysics" "vpc" ${FOLDER_CONTEXT} TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Native physics"
    "physics_collide.h"
    "physics_object.h"
    "physics_surfaceprops.h"
)

add_sources( SOURCE_GROUP "Trace index"
    "physicscollision_traceindex.cpp"
    "physicscollision_traceindex.h"
    "physicscollision_aabb.cpp"
    "physicscollision_aabb.h"
)

add_sources( SOURCE_GROUP "Scaled collision"
    "physicscollision_scale.cpp"
    "physicscollision_scale_logic.h"
)

add_sources( SOURCE_GROUP "Mindists"
    "physics_mindist.cpp"
    "physics_mindist_logic.h"
)

add_sources( SOURCE_GROUP "Parallel physics"
    "physics_parallel.cpp"
)

end_sources()
