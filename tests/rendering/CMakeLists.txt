cmake_minimum_required( VERSION 3.16 )

# Standalone region-cull differential and native HUD vertex ABI tests.
add_module( "exe" "rendering_tests" "" "Tests" TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Private"
    "rendering_tests.cpp"
    "rendering_tests.h"
    "region_cull_tests.cpp"
    "region_cull_reference.h"
    "entglow_policy_tests.cpp"
    "model_sequence_order_tests.cpp"
    "${ENGINE_SOURCE_DIR}/datacache/model_sequence_order.h"
    "r2look_propdraw_tests.cpp"
    "gfx_texture_format_tests.cpp"
    "wide_staticprops_tests.cpp"
    "${ENGINE_SOURCE_DIR}/materialsystem/shaderapidx11/gfx_textures.h"
    "${ENGINE_SOURCE_DIR}/game/client/culling_region_core.h"
    "${ENGINE_SOURCE_DIR}/game/client/entglow_policy.h"
    "${ENGINE_SOURCE_DIR}/engine/r2look_propdraw_filter.h"
    "${ENGINE_SOURCE_DIR}/engine/wide_staticprops_core.h"
    "hudwarp_vertex_abi_tests.cpp"
)

# Assemble the real production bridge and a caller that keeps volatile registers
# live, as the optimized native tessellator does.
get_filename_component( RENDERING_ML64_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY )
foreach( BRIDGE_SOURCE
    "${ENGINE_SOURCE_DIR}/vguimatsurface/hudwarp_vertex_bridge.asm"
    "${CMAKE_CURRENT_SOURCE_DIR}/hudwarp_vertex_abi_probe.asm"
)
    get_filename_component( BRIDGE_NAME "${BRIDGE_SOURCE}" NAME_WE )
    set( BRIDGE_OBJECT "${CMAKE_CURRENT_BINARY_DIR}/${BRIDGE_NAME}.obj" )
    add_custom_command(
        OUTPUT "${BRIDGE_OBJECT}"
        COMMAND "${RENDERING_ML64_DIR}/ml64.exe" /nologo /WX /c "/Fo${BRIDGE_OBJECT}" "${BRIDGE_SOURCE}"
        DEPENDS "${BRIDGE_SOURCE}"
        COMMENT "Assembling ${BRIDGE_NAME}.asm"
    )
    set_source_files_properties( "${BRIDGE_OBJECT}" PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE )
    set_source_files_properties( "${BRIDGE_SOURCE}" PROPERTIES HEADER_FILE_ONLY TRUE )
    add_sources( SOURCE_GROUP "Private" "${BRIDGE_SOURCE}" "${BRIDGE_OBJECT}" )
endforeach()

end_sources( "${R1D_BINARY_DIR}/tests/" )
