cmake_minimum_required( VERSION 3.16 )
add_module( "lib" "security" "vpc" ${FOLDER_CONTEXT} TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Private"
    "command_policy.h"
    "command_policy.cpp"
    "datagram_policy.h"
    "datagram_policy.cpp"
    "message_policy.h"
    "message_policy.cpp"
    "bounded_lzss.h"
    "bounded_lzss.cpp"
    "guard.h"
    "guard.cpp"
    "message_reader.h"
    "test_injector.cpp"
)

end_sources()

target_link_libraries( ${PROJECT_NAME} PUBLIC "tier1" "libzstd" )

add_subdirectory( "${CMAKE_SOURCE_DIR}/tests/security" "${CMAKE_BINARY_DIR}/tests/security" )
