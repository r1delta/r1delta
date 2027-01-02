cmake_minimum_required( VERSION 3.16 )

# Standalone tests of the engine-free P2P codecs (R1NX control packets,
# overlay framing, STUN/TURN, UPnP/NAT-PMP, identity tokens, invites). They
# compile the tested sources directly, so no hooking runtime or game module
# is involved. plugin_loopback.cpp is the overlay plugin loopback driver
# (built by hand, see docs/re/p2p.md), not part of this executable.
add_module( "exe" "p2p_tests" "" "Tests" TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Private"
    "p2p_tests.cpp"
    "route_probe_tests.cpp"
)

add_sources( SOURCE_GROUP "Tested"
    "${ENGINE_SOURCE_DIR}/networksystem/p2p/p2p_crypto_win.cpp"
    "${ENGINE_SOURCE_DIR}/networksystem/p2p/p2p_identity.cpp"
    "${ENGINE_SOURCE_DIR}/networksystem/p2p/p2p_invite.cpp"
    "${ENGINE_SOURCE_DIR}/networksystem/p2p/p2p_protocol.cpp"
    "${ENGINE_SOURCE_DIR}/networksystem/p2p/stun.cpp"
    "${ENGINE_SOURCE_DIR}/networksystem/p2p/upnp_codec.cpp"
)

end_sources( "${R1D_BINARY_DIR}/tests/" )

target_link_libraries( ${PROJECT_NAME} PRIVATE
    "bcrypt"
    "Ws2_32"
)
