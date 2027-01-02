cmake_minimum_required( VERSION 3.16 )
add_module( "lib" "networksystem" "vpc" ${FOLDER_CONTEXT} TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Private"
    "networksystem.cpp"
    "networksystem.h"
)

add_sources( SOURCE_GROUP "HTTP"
    "httpclient.cpp"
    "httpclient.h"
    "publicip.cpp"
)

add_sources( SOURCE_GROUP "MasterServer"
    "masterserver.cpp"
    "masterserver_internal.h"
    "masterserver_list.cpp"
)

add_sources( SOURCE_GROUP "ScriptErrorTelemetry"
    "scripterror_modding.cpp"
    "scripterror_modding.h"
    "scripterror_modstate.cpp"
    "scripterror_modstate.h"
    "scripterror_payload.cpp"
    "scripterror_report.h"
    "scripterror_sanitize.cpp"
    "scripterror_telemetry.cpp"
    "scripterror_upload.cpp"
    "${ENGINE_SOURCE_DIR}/public/networksystem/scripterror_telemetry.h"
)

add_sources( SOURCE_GROUP "P2P"
    "p2p/p2p.cpp"
    "p2p/p2p.h"
    "p2p/p2p_challenge_watch.cpp"
    "p2p/p2p_challenge_watch.h"
    "p2p/p2p_connect.cpp"
    "p2p/p2p_connect.h"
    "p2p/p2p_control.cpp"
    "p2p/p2p_crypto_win.cpp"
    "p2p/p2p_eos_bridge.h"
    "p2p/p2p_identity.cpp"
    "p2p/p2p_identity.h"
    "p2p/p2p_invite.cpp"
    "p2p/p2p_invite.h"
    "p2p/p2p_log.h"
    "p2p/p2p_mux.cpp"
    "p2p/p2p_mux.h"
    "p2p/p2p_netinfo.cpp"
    "p2p/p2p_netinfo.h"
    "p2p/p2p_plugin.cpp"
    "p2p/p2p_plugin.h"
    "p2p/p2p_protocol.cpp"
    "p2p/p2p_protocol.h"
    "p2p/p2p_public.cpp"
    "p2p/p2p_route_monitor.h"
    "p2p/p2p_route_probe.h"
    "p2p/p2p_server.cpp"
    "p2p/p2p_server.h"
    "p2p/p2p_settings.h"
    "p2p/p2p_socket.cpp"
    "p2p/p2p_socket.h"
    "p2p/p2p_turn.cpp"
    "p2p/p2p_turn.h"
    "p2p/p2p_upnp.cpp"
    "p2p/p2p_upnp.h"
    "p2p/p2p_wire.h"
    "p2p/stun.cpp"
    "p2p/stun.h"
    "p2p/upnp_codec.cpp"
    "p2p/upnp_codec.h"
    "p2p/plugins/r1p_plugin.h"
    "${ENGINE_SOURCE_DIR}/public/networksystem/p2p.h"
)

add_sources( SOURCE_GROUP "EOS"
    "${ENGINE_SOURCE_DIR}/eossdk/eos_api.cpp"
    "${ENGINE_SOURCE_DIR}/eossdk/eos_api.h"
    "${ENGINE_SOURCE_DIR}/eossdk/eos_layer.cpp"
    "${ENGINE_SOURCE_DIR}/eossdk/eos_layer.h"
    "${ENGINE_SOURCE_DIR}/eossdk/eos_logging.cpp"
    "${ENGINE_SOURCE_DIR}/eossdk/eos_logging.h"
    "${ENGINE_SOURCE_DIR}/eossdk/eos_network.cpp"
    "${ENGINE_SOURCE_DIR}/eossdk/eos_network.h"
    "${ENGINE_SOURCE_DIR}/eossdk/eos_threading.h"
    "${ENGINE_SOURCE_DIR}/eossdk/fake_ip_layer.cpp"
    "${ENGINE_SOURCE_DIR}/eossdk/fake_ip_layer.h"
)

add_sources( SOURCE_GROUP "Public"
    "${ENGINE_SOURCE_DIR}/public/networksystem/masterserver.h"
    "${ENGINE_SOURCE_DIR}/public/networksystem/publicip.h"
    "${ENGINE_SOURCE_DIR}/public/r1dversion.h"
)

end_sources()

target_link_libraries( ${PROJECT_NAME} PRIVATE
    "nlohmann"
    "CURL::libcurl_static"
    "Ws2_32"
)

# P2P: adapter enumeration (GetAdaptersAddresses, GetBestRoute) and identity
# token verification (CNG).
target_link_libraries( ${PROJECT_NAME} PRIVATE
    "iphlpapi"
    "bcrypt"
)

# Script error telemetry: HTTPS upload of anonymous script error reports.
target_link_libraries( ${PROJECT_NAME} PRIVATE
    "winhttp"
)

add_subdirectory( "${CMAKE_SOURCE_DIR}/tests/network" "${CMAKE_BINARY_DIR}/tests/network" )
add_subdirectory( "${CMAKE_SOURCE_DIR}/tests/p2p" "${CMAKE_BINARY_DIR}/tests/p2p" )
add_subdirectory( "${CMAKE_SOURCE_DIR}/tests/scripterror" "${CMAKE_BINARY_DIR}/tests/scripterror" )
