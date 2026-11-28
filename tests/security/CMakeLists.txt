cmake_minimum_required( VERSION 3.16 )

# Standalone tests of the SDK's parsers of untrusted input and of the input
# hardening guards' decision functions (docs/HARDENING.md).
add_module( "exe" "security_tests" "" "Tests" TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Private"
    "security_tests.cpp"
    "security_tests.h"
    "accounthold_tests.cpp"
    "connectionless_tests.cpp"
    "lzss_encoder.h"
    "lzss_tests.cpp"
    "netframing_tests.cpp"
    "commands_tests.cpp"
    "netmsg_tests.cpp"
    "verify_guards_tests.cpp"
)

add_sources( SOURCE_GROUP "Tested"
    "${ENGINE_SOURCE_DIR}/security/command_policy.cpp"
    "${ENGINE_SOURCE_DIR}/security/command_policy.h"
    "${ENGINE_SOURCE_DIR}/security/datagram_policy.cpp"
    "${ENGINE_SOURCE_DIR}/security/datagram_policy.h"
    "${ENGINE_SOURCE_DIR}/security/message_policy.cpp"
    "${ENGINE_SOURCE_DIR}/security/message_policy.h"
    "${ENGINE_SOURCE_DIR}/security/message_reader.h"
    "${ENGINE_SOURCE_DIR}/security/bounded_lzss.cpp"
    "${ENGINE_SOURCE_DIR}/security/bounded_lzss.h"
    "${ENGINE_SOURCE_DIR}/engine/client/cl_accounthold_logic.h"
    "${ENGINE_SOURCE_DIR}/engine/gl_rmain.h"
    "${ENGINE_SOURCE_DIR}/game/client/weaponinfo.h"
    "${ENGINE_SOURCE_DIR}/materialsystem/cmaterialstate.h"
    "${ENGINE_SOURCE_DIR}/materialsystem/shaderapidx11/texturealias.h"
)

end_sources( "${R1D_BINARY_DIR}/tests/" )

target_compile_definitions( ${PROJECT_NAME} PRIVATE
    SECURITY_TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/security/data"
)

target_link_libraries( ${PROJECT_NAME} PRIVATE "tier1" "Ws2_32" )
