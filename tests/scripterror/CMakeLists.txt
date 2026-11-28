cmake_minimum_required( VERSION 3.16 )

# Standalone tests of the script error report: the modded classification
# rules, the content manifest parser and the report body of both wire schemas.
# They compile the tested sources directly, so no hooking runtime or game
# module is involved.
add_module( "exe" "scripterror_tests" "" "Tests" TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Private"
    "scripterror_tests.cpp"
)

add_sources( SOURCE_GROUP "Tested"
    "${ENGINE_SOURCE_DIR}/networksystem/scripterror_modding.cpp"
    "${ENGINE_SOURCE_DIR}/networksystem/scripterror_payload.cpp"
)

end_sources( "${R1D_BINARY_DIR}/tests/" )

target_link_libraries( ${PROJECT_NAME} PRIVATE
    "nlohmann"
)
