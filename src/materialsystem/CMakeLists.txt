cmake_minimum_required( VERSION 3.16 )
add_module( "lib" "materialsystem" "vpc" ${FOLDER_CONTEXT} TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Private"
    "cmaterialsystem.cpp"
    "cmaterialsystem.h"
    "cmatrendercontext.h"
    "cmatrendercontextbase.h"
    "cmatqueuedrendercontext.h"
    "imatrendercontextinternal.h"
    "cmaterial.h"
    "cmaterial.cpp"
    "cmaterialstate.h"
    "materialshader.cpp"
    "imaterialinternal.h"
    "itextureinternal.h"
    "ctexture.cpp"
    "ctexture.h"
    "uigtmgr.cpp"
    "uigtmgr.h"
    "r1content_shadercombos.cpp"
    "r1content_shadercombos.h"
    "imaterialsysteminternal.h"
    "igfxutil.h"
    "world_index_buffer_limit.cpp"
)

add_sources( SOURCE_GROUP "Source material and texture conversion"
    "r2_material_convert.cpp"
    "r2_material_convert.h"
    "r2_texture_bc1_encode.inc"
    "r2_texture_uberpack.inc"
)

add_sources( SOURCE_GROUP "Dedicated"
    "materialsystem_nodx.cpp"
    "materialsystem_nodx.h"
)

add_sources( SOURCE_GROUP "Shader packs"
    "shaderpacks.cpp"
    "shaderpacks.h"
    "r2look_shadercompiler.cpp"
    "r2look_shadercompiler.h"
    "r2look_shaderoverride.cpp"
    "r2look_shaderoverride.h"
    "r2look_shadersources.h"
    "r2look_shadersource_lmg.h"
    "r2look_shadersource_vlg.h"
    "r2look_shadersource_postfx.h"
    "r2look_xegtao_hlsl.inl"
    "r2look_hdr_post.cpp"
    "r2look_hdr_post.h"
    "r2look_static_shadow.cpp"
    "r2look_static_shadow.h"
    "r2look_water_depth.cpp"
    "r2look_water_depth.h"
)

set_source_files_properties( "${CMAKE_CURRENT_SOURCE_DIR}/shaderpacks.cpp"
    PROPERTIES SKIP_UNITY_BUILD_INCLUSION TRUE )

add_sources( SOURCE_GROUP "FlightRecorder"
    "graphics_flight_recorder.cpp"
    "graphics_flight_recorder.h"
    "graphics_flight_recorder_hooks.cpp"
    "graphics_flight_recorder_hooks.h"
    "graphics_flight_recorder_storage.h"
)

add_sources( SOURCE_GROUP "Rendering"
    "hudwarp_process.cpp"
    "hudwarp_process.h"
    "hudwarp_render.cpp"
    "hudwarp_render.h"
    "worldborder_glow.cpp"
    "worldborder_glow.h"
    "${ENGINE_SOURCE_DIR}/vguimatsurface/hudwarp_surface.cpp"
    "${ENGINE_SOURCE_DIR}/vguimatsurface/hudwarp_surface.h"
    "${ENGINE_SOURCE_DIR}/vguimatsurface/MatSystemSurface.h"
    "${ENGINE_SOURCE_DIR}/geforce/gpu_latency.cpp"
    "${ENGINE_SOURCE_DIR}/geforce/gpu_latency.h"
    "${ENGINE_SOURCE_DIR}/geforce/nvprofile.cpp"
    "${ENGINE_SOURCE_DIR}/geforce/reflex.cpp"
    "${ENGINE_SOURCE_DIR}/geforce/reflex.h"
    "${ENGINE_SOURCE_DIR}/radeon/antilag.cpp"
    "${ENGINE_SOURCE_DIR}/radeon/antilag.h"
    "${ENGINE_SOURCE_DIR}/radeon/ffx_antilag2_dx11.h"
)

# Each driver SDK keeps independent private state and native API declarations.
set_source_files_properties(
    "${ENGINE_SOURCE_DIR}/geforce/reflex.cpp"
    "${ENGINE_SOURCE_DIR}/radeon/antilag.cpp"
    PROPERTIES SKIP_UNITY_BUILD_INCLUSION TRUE
)

add_sources( SOURCE_GROUP "Shader API/DX11"
    "shaderapidx11/shadermanager.cpp"
    "shaderapidx11/shadermanager.h"
    "shaderapidx11/gfx_resourcebinder.cpp"
    "shaderapidx11/gfx_textures.cpp"
    "shaderapidx11/gfx_textures.h"
    "shaderapidx11/texturealias.h"
    "shaderapidx11/gfxglobalsdx11.h"
    "shaderapidx11/shaderdevicedx11.cpp"
    "shaderapidx11/shaderdevicedx11.h"
    "shaderapidx11/shaderdevicedx11_resources.cpp"
    "shaderapidx11/shaderdevicedx11_resources.h"
)


add_sources( SOURCE_GROUP "Optional ambient occlusion"
    "r2look_ao.cpp"
    "r2look_ao_backend.cpp"
    "r2look_ao_composite.cpp"
    "r2look_ao_internal.h"
    "r2look_ao_shaders.cpp"
    "r2look_ao_timing.cpp"
    "r2look_dxbcpatch.cpp"
    "r2look_dxbcpatch.h"
    "r2look_xegtao.cpp"
    "r2look_xegtao.h"
    "r2look_volumetric.cpp"
    "r2look_volumetric.h"
)


add_sources( SOURCE_GROUP "Public"
    "${ENGINE_SOURCE_DIR}/public/materialsystem/imaterialsystem.h"
    "${ENGINE_SOURCE_DIR}/public/materialsystem/imaterial.h"
    "${ENGINE_SOURCE_DIR}/public/materialsystem/IShader.h"
    "${ENGINE_SOURCE_DIR}/public/VGuiMatSurface/IMatSystemSurface.h"
    "${ENGINE_SOURCE_DIR}/public/Coherent/UIGT/UISystem.h"
    "${ENGINE_SOURCE_DIR}/public/renoir/RendererBackend.h"
    "${ENGINE_SOURCE_DIR}/public/istudiorender.h"
    "${ENGINE_SOURCE_DIR}/public/materialsystem/itexture.h"
)

# The native HUD vertex leaf has a stronger register-preservation contract than
# the Windows x64 ABI. Keep its bridge independent of C++ optimization choices.
get_filename_component( HUDWARP_ML64_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY )
set( HUDWARP_BRIDGE_ASM "${ENGINE_SOURCE_DIR}/vguimatsurface/hudwarp_vertex_bridge.asm" )
set( HUDWARP_BRIDGE_OBJ "${CMAKE_CURRENT_BINARY_DIR}/hudwarp_vertex_bridge.obj" )
add_custom_command(
    OUTPUT "${HUDWARP_BRIDGE_OBJ}"
    COMMAND "${HUDWARP_ML64_DIR}/ml64.exe" /nologo /WX /c "/Fo${HUDWARP_BRIDGE_OBJ}" "${HUDWARP_BRIDGE_ASM}"
    DEPENDS "${HUDWARP_BRIDGE_ASM}"
    COMMENT "Assembling hudwarp_vertex_bridge.asm"
)
set_source_files_properties( "${HUDWARP_BRIDGE_OBJ}" PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE )
set_source_files_properties( "${HUDWARP_BRIDGE_ASM}" PROPERTIES HEADER_FILE_ONLY TRUE )
add_sources( SOURCE_GROUP "Rendering"
    "${HUDWARP_BRIDGE_ASM}"
    "${HUDWARP_BRIDGE_OBJ}"
)

end_sources()

configure_converter_sources( "r2_material_convert.cpp" )
target_link_libraries( ${PROJECT_NAME} PUBLIC "rtech" )
