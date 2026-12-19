cmake_minimum_required( VERSION 3.16 )

# Standalone tests of the engine-free playlist command validation and Squirrel
# mod hook ordering rules (header-only logic).
add_module( "exe" "modding_logic_tests" "" "Tests" TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Private"
    "modding_logic_tests.cpp"
)

end_sources( "${R1D_BINARY_DIR}/tests/" )
