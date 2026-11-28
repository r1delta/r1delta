cmake_minimum_required( VERSION 3.16 )
project( r1delta )

# Keep the game directory separate from the CMake build tree.
set( R1D_BINARY_DIR_DEFAULT "${CMAKE_BINARY_DIR}/game" )
if( NOT EXISTS "${CMAKE_SOURCE_DIR}/config.cmake" )
    configure_file( "${CMAKE_SOURCE_DIR}/config.cmake.in"
        "${CMAKE_SOURCE_DIR}/config.cmake" @ONLY )
endif()
include( "${CMAKE_SOURCE_DIR}/config.cmake" )
if( NOT DEFINED R1D_BINARY_DIR )
    set( R1D_BINARY_DIR "${R1D_BINARY_DIR_DEFAULT}" )
endif()
get_filename_component( R1D_BINARY_DIR "${R1D_BINARY_DIR}" ABSOLUTE
    BASE_DIR "${CMAKE_SOURCE_DIR}" )
message( STATUS "R1Delta: Building to ${R1D_BINARY_DIR}" )

set( ENGINE_SOURCE_DIR "${CMAKE_SOURCE_DIR}/src" CACHE PATH "Engine source directory" )

include( "${ENGINE_SOURCE_DIR}/cmake/Configure.cmake" )
include( "${ENGINE_SOURCE_DIR}/cmake/Macros.cmake" )
include( "${ENGINE_SOURCE_DIR}/cmake/Options.cmake" )

initial_setup()
setup_build_configurations()
define_compiler_variables()
apply_project_settings()

include_directories( "${ENGINE_SOURCE_DIR}" )
include_directories( "${ENGINE_SOURCE_DIR}/public" )
include_directories( "${THIRDPARTY_SOURCE_DIR}" )

# Include the subdirectories that contain the individual projects
add_subdirectory( "${ENGINE_SOURCE_DIR}" )
