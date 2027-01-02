cmake_minimum_required( VERSION 3.16 )
add_module( "lib" "filesystem" "vpc" ${FOLDER_CONTEXT} TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Hooks"
    "basefilesystem.cpp"
    "basefilesystem.h"
    "basefilesystemasync.cpp"
    "negative_path_cache.cpp"
    "negative_path_cache.h"
    "vpkfilehandle.cpp"
    "vpkfilehandle.h"
)

add_sources( SOURCE_GROUP "Content"
    "addonimage.cpp"
    "addonimage.h"
    "addonimage_decode.cpp"
    "addonimage_decode.h"
    "addonimage_vtf.cpp"
    "addonimage_vtf.h"
    "addonlist_state.cpp"
    "addonmanager.cpp"
    "addonmanager.h"
    "fastdl_archive.cpp"
    "fastdl_archive.h"
    "fastdl_crypto.cpp"
    "fastdl_crypto.h"
    "fastdl_http.cpp"
    "fastdl_http.h"
    "fastdl_manifest.cpp"
    "fastdl_manifest.h"
    "filecache.cpp"
    "filecache.h"
    "kv_merge.cpp"
    "kv_merge.h"
    "memoryfilehandle.h"
    "runtimefiles.cpp"
    "runtimefiles.h"
    "vpkmount.cpp"
    "vpkmount.h"
)

add_sources( SOURCE_GROUP "Titanfall 2 content"
    "r2cache.cpp"
    "r2cache.h"
    "titanfall2_install.cpp"
    "titanfall2_install.h"
    "r5provider.cpp"
    "r5provider.h"
    "r5provider_core.cpp"
    "r5provider_core.h"
    "r5reloaded_install.cpp"
    "r5reloaded_install.h"
)


add_sources( SOURCE_GROUP "Public"
    "${ENGINE_SOURCE_DIR}/public/filesystem.h"
    "${ENGINE_SOURCE_DIR}/public/filesystem/addonlist_state.h"
    "${ENGINE_SOURCE_DIR}/public/filesystem/addons.h"
    "${ENGINE_SOURCE_DIR}/public/filesystem/ifilehandle.h"
    "${ENGINE_SOURCE_DIR}/public/filesystem/filebytes.h"
)

end_sources()


target_link_libraries( ${PROJECT_NAME} PUBLIC
    "vpklib"
    "rtech"
    "datacache"
    "particles"
    "materialsystem"
    "libstb"
    "libzstd"
    "bcrypt"
    "winhttp"
)

add_subdirectory( "${CMAKE_SOURCE_DIR}/tests/filesystem" "${CMAKE_BINARY_DIR}/tests/filesystem" )
add_subdirectory( "${CMAKE_SOURCE_DIR}/tests/fastdl" "${CMAKE_BINARY_DIR}/tests/fastdl" )
