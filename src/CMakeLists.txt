cmake_minimum_required( VERSION 3.16 )
project( sdk )

# Adds a library directory if it has been created. The tree is being filled in
# library by library; a directory without a CMakeLists.txt is skipped.
macro( add_sdk_subdirectory DIR )
    if( EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${DIR}/CMakeLists.txt" )
        add_subdirectory( ${DIR} )
    endif()
endmacro()

# VPC and Tier0 must be the first as this creates the shared PCH!
set( FOLDER_CONTEXT "Foundation" )
add_subdirectory( vpc )
add_subdirectory( tier0 )
add_sdk_subdirectory( tier1 )
add_sdk_subdirectory( tier2 )
add_sdk_subdirectory( mathlib )
add_sdk_subdirectory( appframework )

set( FOLDER_CONTEXT "Thirdparty" )
add_subdirectory( thirdparty )

set( FOLDER_CONTEXT "Launcher" )
add_subdirectory( launcher )
add_subdirectory( loader )

set( FOLDER_CONTEXT "Stubs" )
add_subdirectory( stubs )

set( FOLDER_CONTEXT "Libraries" )
add_sdk_subdirectory( datacache )
add_sdk_subdirectory( dmxloader )
add_sdk_subdirectory( particles )
add_sdk_subdirectory( rtech )
add_sdk_subdirectory( filesystem )
add_sdk_subdirectory( vpklib )
add_sdk_subdirectory( materialsystem )
add_sdk_subdirectory( inputsystem )
add_sdk_subdirectory( networksystem )
add_sdk_subdirectory( vphysics )

set( FOLDER_CONTEXT "Script" )
add_sdk_subdirectory( vscript )

set( FOLDER_CONTEXT "SDK" )
add_sdk_subdirectory( security )
add_sdk_subdirectory( mcp )

set( FOLDER_CONTEXT "Game" )
add_sdk_subdirectory( engine )
add_sdk_subdirectory( game )

set( FOLDER_CONTEXT "/" )
add_subdirectory( core )
