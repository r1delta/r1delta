cmake_minimum_required( VERSION 3.16 )
add_module( "lib" "libmimalloc" "" ${FOLDER_CONTEXT} FALSE FALSE )

# mimalloc v3.7.2 (https://github.com/microsoft/mimalloc, MIT), the single-file
# amalgamation src/static.c with its include/ and src/ trees.

start_sources()

add_sources( SOURCE_GROUP "Source"
    "src/static.c"
)

end_sources()

target_include_directories( ${PROJECT_NAME} PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_compile_definitions( ${PROJECT_NAME} PRIVATE
    "MI_STATIC_LIB"
)
set_target_properties( ${PROJECT_NAME} PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
)
