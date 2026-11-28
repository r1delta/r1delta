cmake_minimum_required( VERSION 3.16 )
add_module( "lib" "vpklib" "vpc" ${FOLDER_CONTEXT} TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Private"
    "packedstore.cpp"
    "packedstore_cache.cpp"
    "packedstore_file.cpp"
    "packedstore_prefetch.cpp"
)

add_sources( SOURCE_GROUP "Public"
    "${ENGINE_SOURCE_DIR}/public/vpklib/packedstore.h"
    "${ENGINE_SOURCE_DIR}/public/vpklib/packedstore_cache.h"
    "${ENGINE_SOURCE_DIR}/public/vpklib/packedstore_prefetch.h"
)

end_sources()

target_link_libraries( ${PROJECT_NAME} PUBLIC
    "liblzham"
    "libzstd"
)
