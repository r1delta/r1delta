cmake_minimum_required( VERSION 3.16 )

# Standalone tests of the libcurl-backed blocking HTTP/HTTPS client: URL
# validation/normalization and live loopback HTTP requests (GET, POST with
# body/Content-Type, DELETE, non-200 status, timeout, error handling).
add_module( "exe" "httpclient_tests" "" "Tests" TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Private"
    "httpclient_tests.cpp"
)

add_sources( SOURCE_GROUP "Tested"
    "${ENGINE_SOURCE_DIR}/networksystem/httpclient.cpp"
)

end_sources( "${R1D_BINARY_DIR}/tests/" )

target_link_libraries( ${PROJECT_NAME} PRIVATE
    "CURL::libcurl_static"
    "Ws2_32"
)
