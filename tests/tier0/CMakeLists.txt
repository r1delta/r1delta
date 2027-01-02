cmake_minimum_required( VERSION 3.16 )

# Standalone test of the crash report minidump section. It compiles the two
# tier0 sources it tests directly, so it does not pull in the hooking runtime.
add_module( "exe" "crash_report_minidump_tests" "" "Tests" TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Private"
    "crash_report_minidump_tests.cpp"
)

add_sources( SOURCE_GROUP "Tested"
    "${ENGINE_SOURCE_DIR}/tier0/crash_report_memory_capture.cpp"
    "${ENGINE_SOURCE_DIR}/tier0/crash_report_minidump.cpp"
    "${ENGINE_SOURCE_DIR}/tier0/crashhandler_heap.cpp"
)

end_sources( "${R1D_BINARY_DIR}/tests/" )

target_compile_definitions( ${PROJECT_NAME} PRIVATE
    "NOMINMAX"
)

target_link_libraries( ${PROJECT_NAME} PRIVATE
    "libzstd"
    "dbghelp.lib"
)

# Real DLL lifecycle coverage, including detours, deferred IAT hooks and slots
# outside the unloading owner image.
add_module( "shared_lib" "hook_lifecycle_fixture" "" "Tests" TRUE TRUE )
start_sources()
add_sources( SOURCE_GROUP "Private"
    "hook_lifecycle_fixture.cpp"
    "hook_member_fixture.h"
)
end_sources( "${R1D_BINARY_DIR}/tests/" )

add_module( "exe" "hook_lifecycle_tests" "vpc" "Tests" TRUE TRUE )
start_sources()
add_sources( SOURCE_GROUP "Private"
    "hook_lifecycle_tests.cpp"
    "hook_member_fixture.h"
)
add_sources( SOURCE_GROUP "Tested"
    "${ENGINE_SOURCE_DIR}/tier0/callbacks.cpp"
    "${ENGINE_SOURCE_DIR}/tier0/hooks.cpp"
    "${ENGINE_SOURCE_DIR}/tier0/module.cpp"
    "${ENGINE_SOURCE_DIR}/tier0/module_statics.cpp"
    "${ENGINE_SOURCE_DIR}/tier0/utility.cpp"
)
end_sources( "${R1D_BINARY_DIR}/tests/" )
target_link_libraries( ${PROJECT_NAME} PRIVATE "libdetours" "tier1" "Rpcrt4" )
add_dependencies( ${PROJECT_NAME} hook_lifecycle_fixture )
