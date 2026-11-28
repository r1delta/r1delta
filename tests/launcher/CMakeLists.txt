cmake_minimum_required( VERSION 3.16 )

# Standalone test of the load failure diagnosis of the launcher (src/launcher).
# It compiles the diagnosis source directly, so it does not pull in the hooking
# runtime. The PowerShell tests of the C# launcher in this directory are not
# part of the CMake build (docs/SDKLAUNCHER.md).
add_module( "exe" "dll_load_diagnostics_tests" "" "Tests" TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Private"
    "dll_load_diagnostics_tests.cpp"
)

add_sources( SOURCE_GROUP "Tested"
    "${ENGINE_SOURCE_DIR}/launcher/dll_load_diagnostics.cpp"
)

end_sources( "${R1D_BINARY_DIR}/tests/" )

target_compile_definitions( ${PROJECT_NAME} PRIVATE
    "NOMINMAX"
)
