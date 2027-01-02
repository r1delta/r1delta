cmake_minimum_required( VERSION 3.16 )

# Standalone tests of the engine-free game code: the FFA targeting rules, the
# weapon manifest parser, the persistent data codec and the movement message, store and schema
# validator.
add_module( "exe" "game_tests" "" "Tests" TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Private"
    "game_tests.cpp"
    "game_tests.h"
    "dynamic_weapons_manifest_tests.cpp"
    "ffa_targeting_tests.cpp"
    "movement_tests.cpp"
    "miles_bank_tests.cpp"
    "persistentdata_codec_tests.cpp"
    "physics_mindist_tests.cpp"
    "physicscollision_scale_tests.cpp"
    "pointcontents_cache_tests.cpp"
    "titan_insignia_tests.cpp"
    "sound_stream_gate_tests.cpp"
    "voice_opus_tests.cpp"
    "voice_ptt_tests.cpp"
    "vehicle_sound_state_tests.cpp"
    "vehicle_view_clamp_tests.cpp"
    "worldborder_tests.cpp"
)

add_sources( SOURCE_GROUP "Tested"
    "${ENGINE_SOURCE_DIR}/game/server/vehicle_sound_state.h"
    "${ENGINE_SOURCE_DIR}/game/shared/dynamic_weapons_manifest.cpp"
    "${ENGINE_SOURCE_DIR}/game/shared/ffa_targeting.cpp"
    "${ENGINE_SOURCE_DIR}/game/shared/movement/movement_message.cpp"
    "${ENGINE_SOURCE_DIR}/game/shared/persistentdata_codec.cpp"
    "${ENGINE_SOURCE_DIR}/game/shared/persistentdata_schema.cpp"
    "${ENGINE_SOURCE_DIR}/game/shared/persistentdata_store.cpp"
    "${ENGINE_SOURCE_DIR}/game/shared/titan_insignia_image.cpp"
    "${ENGINE_SOURCE_DIR}/game/shared/titan_insignia_wire.cpp"
    "${ENGINE_SOURCE_DIR}/miles/miles_bank.cpp"
    "${ENGINE_SOURCE_DIR}/codecs/voice_opus.cpp"
    "${ENGINE_SOURCE_DIR}/codecs/sound_stream_gate.h"
)

end_sources( "${R1D_BINARY_DIR}/tests/" )

target_link_libraries( ${PROJECT_NAME} PRIVATE
    "libzstd"
    "libstb"
    "bcrypt"
    "libopus"
    "user32"
)
