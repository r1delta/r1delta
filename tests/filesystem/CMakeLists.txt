cmake_minimum_required( VERSION 3.16 )

# Standalone tests of the VPK reader, its index cache, loose override
# resolution and addon list state. Engine-free filesystem sources compile
# directly, so no hooking runtime or game module is involved.
add_module( "exe" "filesystem_tests" "" "Tests" TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Private"
    "filesystem_tests.cpp"
    "filesystem_tests.h"
    "addonimage_tests.cpp"
    "addonlist_state_tests.cpp"
    "filecache_tests.cpp"
    "kv_merge_tests.cpp"
    "packedstore_tests.cpp"
    "r5provider_tests.cpp"
)

add_sources( SOURCE_GROUP "Tested"
    "${ENGINE_SOURCE_DIR}/filesystem/addonimage_decode.cpp"
    "${ENGINE_SOURCE_DIR}/filesystem/addonimage_vtf.cpp"
    "${ENGINE_SOURCE_DIR}/filesystem/addonlist_state.cpp"
    "${ENGINE_SOURCE_DIR}/filesystem/filecache.cpp"
    "${ENGINE_SOURCE_DIR}/filesystem/kv_merge.cpp"
    "${ENGINE_SOURCE_DIR}/filesystem/r5provider_core.cpp"
    "${ENGINE_SOURCE_DIR}/filesystem/r5reloaded_install.cpp"
)

end_sources( "${R1D_BINARY_DIR}/tests/" )

target_include_directories( ${PROJECT_NAME} PRIVATE
    "${ENGINE_SOURCE_DIR}/public"
)

target_link_libraries( ${PROJECT_NAME} PRIVATE
    "vpklib"
    "libzstd"
    "shell32"
)
