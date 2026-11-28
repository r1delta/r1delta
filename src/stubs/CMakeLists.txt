cmake_minimum_required( VERSION 3.16 )

# Stand-ins for third-party DLLs the TFO modules import by name. They are loaded
# before the TFO launcher so those imports bind to them instead of the Nexon,
# BugTrap and Coherent binaries.
macro( add_stub_project PROJECT_NAME OUTPUT_FILE_NAME SOURCE_DIR SOURCE_NAME )
add_module( "shared_lib" ${PROJECT_NAME} "" ${FOLDER_CONTEXT} FALSE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Private"
    "${SOURCE_DIR}/${SOURCE_NAME}.cpp"
    "${SOURCE_DIR}/${SOURCE_NAME}.def"
)

end_sources( "${R1D_BINARY_DIR}/r1delta/bin_delta/" )

set_target_properties( ${PROJECT_NAME} PROPERTIES OUTPUT_NAME ${OUTPUT_FILE_NAME} )
endmacro()

add_stub_project( "stub_bugtrap" "BugTrap-x64" "bugtrap" "bugtrap_stub" )
add_stub_project( "stub_coherent_noui" "CoherentUIGT" "coherent_noui" "coherent_noui_stub" )
target_include_directories( stub_coherent_noui PRIVATE "${ENGINE_SOURCE_DIR}/public" )
add_stub_project( "stub_nmcogame" "nmcogame64" "nmcogame" "nmcogame_stub" )
