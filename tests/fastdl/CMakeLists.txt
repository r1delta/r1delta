cmake_minimum_required( VERSION 3.16 )

# Standalone tests of signed-addon FastDL: Windows CNG SHA-256 & ECDSA P-256
# verification, manifest validation, Zip-Slip/symlink/zip-bomb defenses,
# atomic install receipts, wire protocol helpers, and live local-HTTP fetch.
add_module( "exe" "fastdl_tests" "" "Tests" TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Private"
    "fastdl_tests.cpp"
)

add_sources( SOURCE_GROUP "Tested"
    "${ENGINE_SOURCE_DIR}/filesystem/fastdl_archive.cpp"
    "${ENGINE_SOURCE_DIR}/filesystem/fastdl_archive.h"
    "${ENGINE_SOURCE_DIR}/filesystem/fastdl_crypto.cpp"
    "${ENGINE_SOURCE_DIR}/filesystem/fastdl_crypto.h"
    "${ENGINE_SOURCE_DIR}/filesystem/fastdl_http.cpp"
    "${ENGINE_SOURCE_DIR}/filesystem/fastdl_http.h"
    "${ENGINE_SOURCE_DIR}/filesystem/fastdl_manifest.cpp"
    "${ENGINE_SOURCE_DIR}/filesystem/fastdl_manifest.h"
)

end_sources( "${R1D_BINARY_DIR}/tests/" )
target_include_directories( ${PROJECT_NAME} PRIVATE
    "${ENGINE_SOURCE_DIR}/public"
)

target_link_libraries( ${PROJECT_NAME} PRIVATE
    "libstb"
    "libzstd"
    "bcrypt"
    "winhttp"
)
