cmake_minimum_required( VERSION 3.16 )
add_module( "shared_lib" "r1delta" "vpc" ${FOLDER_CONTEXT} TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Core"
    "assert.h"
    "dllmain.cpp"
    "init.cpp"
    "init.h"
    "logger.cpp"
    "logger.h"
    "limitstats.cpp"
    "limitstats.h"
    "shared_pch.h"
    "stdafx.cpp"
    "stdafx.h"
)

target_link_libraries( ${PROJECT_NAME} PRIVATE
    "vpc"
    "tier0"
    "launcher"

    "libdetours"
)

# Libraries that are linked once their directory exists (see src/CMakeLists.txt).
foreach( SDK_LIBRARY
    "tier1"
    "tier2"
    "mathlib"
    "filesystem"
    "appframework"
    "inputsystem"
    "vpklib"
    "materialsystem"
    "networksystem"
    "vphysics"
    "vscript"
    "engine"
    "game"
    "security"
    "mcp"
)
    if( TARGET ${SDK_LIBRARY} )
        target_link_libraries( ${PROJECT_NAME} PRIVATE ${SDK_LIBRARY} )
    endif()
endforeach()

# Hooks, DLL callbacks, convars, concommands and script natives self-register
# from static objects. Registration-only objects have no external reference,
# so the whole feature library must be retained.
foreach( SDK_LIBRARY
    "tier0"
    "tier1"
    "launcher"
    "filesystem"
    "appframework"
    "inputsystem"
    "materialsystem"
    "networksystem"
    "vphysics"
    "vscript"
    "engine"
    "game"
    "security"
    "mcp"
)
    if( TARGET ${SDK_LIBRARY} )
        target_link_options( ${PROJECT_NAME} PRIVATE "/WHOLEARCHIVE:$<TARGET_FILE:${SDK_LIBRARY}>" )
    endif()
endforeach()

end_sources( "${R1D_BINARY_DIR}/r1delta/bin_delta/" )

target_link_options( ${PROJECT_NAME} PRIVATE
    "/STACK:8000000" # Match game executable stack reserve size
)

add_custom_command( TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND "${CMAKE_COMMAND}"
        "-DREPO_DIR=${CMAKE_SOURCE_DIR}"
        "-DOUTPUT_DIR=${R1D_BINARY_DIR}"
        -P "${ENGINE_SOURCE_DIR}/cmake/PostBuild.cmake"
    VERBATIM
)
