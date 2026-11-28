cmake_minimum_required( VERSION 3.16 )

# The version resource takes its numbers from src/public/r1dversion.h, the
# header release CI stamps (the GUI launcher reads the same one). "vX.Y.Z"
# becomes X.Y.Z.0, anything else (for example "dev") becomes 0.0.0.0.
set( R1D_VERSION_HEADER "${ENGINE_SOURCE_DIR}/public/r1dversion.h" )
set_property( DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${R1D_VERSION_HEADER}" )

file( STRINGS "${R1D_VERSION_HEADER}" R1D_VERSION_LINE REGEX "^#define R1D_VERSION \"" LIMIT_COUNT 1 )
if( NOT R1D_VERSION_LINE MATCHES "^#define R1D_VERSION \"([^\"]*)\"" )
    message( FATAL_ERROR "R1D_VERSION is not defined in ${R1D_VERSION_HEADER}" )
endif()
set( LOADER_PRODUCT_VERSION_STR "${CMAKE_MATCH_1}" )

if( LOADER_PRODUCT_VERSION_STR MATCHES "^v([0-9]+)\\.([0-9]+)\\.([0-9]+)" )
    set( LOADER_FILE_VERSION_NUM "${CMAKE_MATCH_1},${CMAKE_MATCH_2},${CMAKE_MATCH_3},0" )
    set( LOADER_FILE_VERSION_STR "${CMAKE_MATCH_1}.${CMAKE_MATCH_2}.${CMAKE_MATCH_3}.0" )
else()
    set( LOADER_FILE_VERSION_NUM "0,0,0,0" )
    set( LOADER_FILE_VERSION_STR "0.0.0.0" )
endif()

# The client and the dedicated server share one bootstrap source file. The
# dedicated server is a console application so its output can be piped.
macro( add_loader_project PROJECT_NAME OUTPUT_FILE_NAME )
add_module( "exe" ${PROJECT_NAME} "" ${FOLDER_CONTEXT} TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Private"
    "loader.cpp"
    "loader.rc"
    "loader_resource.h"
)

end_sources()

# loader.rc includes the generated numbers; the rc compiler gets the target's
# include directories.
configure_file( "${CMAKE_CURRENT_SOURCE_DIR}/loader_version.h.in"
    "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}/loader_version.h" @ONLY )
target_include_directories( ${PROJECT_NAME} PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}"
)

set_target_properties( ${PROJECT_NAME} PROPERTIES OUTPUT_NAME ${OUTPUT_FILE_NAME} )

if( ${PROJECT_NAME} STREQUAL "loader_ds" )
target_compile_definitions( ${PROJECT_NAME} PRIVATE
    "LOADER_DEDICATED"
)
else()
set_target_properties( ${PROJECT_NAME} PROPERTIES WIN32_EXECUTABLE TRUE )
endif()

target_link_options( ${PROJECT_NAME} PRIVATE
    "/STACK:8000000" # Match game executable stack reserve size
)
endmacro()

add_loader_project( "loader" "Titanfall" )
add_loader_project( "loader_ds" "R1Delta_DS" )
