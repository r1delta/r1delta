cmake_minimum_required( VERSION 3.16 )
add_module( "lib" "tier1" "vpc" ${FOLDER_CONTEXT} TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Private"
    "bitbuf.cpp"
    "bitbuf_native.cpp"
    "characterset.cpp"
    "cmd.cpp"
    "convar.cpp"
    "convar_native.cpp"
    "cvar.cpp"
    "cvar_iface.cpp"
    "cvar_shipped.cpp"
    "keyvalues.cpp"
    "lzss.cpp"
    "net_compress.cpp"
    "utlbuffer.cpp"
    "utlbuffer_native.cpp"
    "utlstring.cpp"
    "strtools.cpp"
    "strtools_unicode.cpp"
    "netadr.cpp"
    "mempool.cpp"
    "gameheap_ownership.cpp"
)

# Standalone consumers use these portable helpers without the game's native
# ConVar/LZSS bindings. Preserve their archive extraction boundaries under unity.
set_source_files_properties(
    "bitbuf.cpp"
    "cmd.cpp"
    "mempool.cpp"
    "net_compress.cpp"
    "gameheap_ownership.cpp"
    "netadr.cpp"
    "characterset.cpp"
    "strtools.cpp"
    "strtools_unicode.cpp"
    "utlbuffer.cpp"
    "utlstring.cpp"
    PROPERTIES SKIP_UNITY_BUILD_INCLUSION TRUE
)

add_sources( SOURCE_GROUP "Public"
    "${ENGINE_SOURCE_DIR}/public/appframework/IAppSystem.h"
    "${ENGINE_SOURCE_DIR}/public/color.h"
    "${ENGINE_SOURCE_DIR}/public/tier1/bitbuf.h"
    "${ENGINE_SOURCE_DIR}/public/tier1/byteswap.h"
    "${ENGINE_SOURCE_DIR}/public/tier1/cmd.h"
    "${ENGINE_SOURCE_DIR}/public/tier1/convar.h"
    "${ENGINE_SOURCE_DIR}/public/tier1/cvar.h"
    "${ENGINE_SOURCE_DIR}/public/tier1/iconcommand.h"
    "${ENGINE_SOURCE_DIR}/public/tier1/iconvar.h"
    "${ENGINE_SOURCE_DIR}/public/tier1/icvar.h"
    "${ENGINE_SOURCE_DIR}/public/tier1/interface.h"
    "${ENGINE_SOURCE_DIR}/public/tier1/lzss.h"
    "${ENGINE_SOURCE_DIR}/public/tier1/net_compress.h"
    "${ENGINE_SOURCE_DIR}/public/tier1/mempool.h"
    "${ENGINE_SOURCE_DIR}/public/tier1/netadr.h"
    "${ENGINE_SOURCE_DIR}/public/tier1/refcount.h"
    "${ENGINE_SOURCE_DIR}/public/tier1/utlbuffer.h"
    "${ENGINE_SOURCE_DIR}/public/tier1/utllinkedlist.h"
    "${ENGINE_SOURCE_DIR}/public/tier1/utlmemory.h"
    "${ENGINE_SOURCE_DIR}/public/tier1/utlrbtree.h"
    "${ENGINE_SOURCE_DIR}/public/tier1/utlstring.h"
    "${ENGINE_SOURCE_DIR}/public/tier1/utlvector.h"
    "${ENGINE_SOURCE_DIR}/public/vstdlib/ikeyvaluessystem.h"
)

end_sources()

# Shared game heap blocks may be mimalloc-owned (gameheap_ownership.cpp).
target_link_libraries( ${PROJECT_NAME} PUBLIC "libmimalloc" "libzstd" )
