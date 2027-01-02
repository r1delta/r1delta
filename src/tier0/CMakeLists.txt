cmake_minimum_required( VERSION 3.16 )
add_module( "lib" "tier0" "vpc" ${FOLDER_CONTEXT} TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Debug"
    "callstack_text.cpp"
    "dbg.cpp"
    "dbg_native.cpp"
    "assert_dialog.cpp"
    "etwprof.cpp"
)

add_sources( SOURCE_GROUP "Debug/Crash"
    "crash_report_context.cpp"
    "crash_report_memory_capture.cpp"
    "crash_report_minidump.cpp"
    "crashhandler.cpp"
    "crashhandler_engine_error.cpp"
    "crashhandler_heap.cpp"
    "crashhandler_modules.cpp"
    "crashhandler_report.cpp"
    "crashhandler_report.h"
    "crashhandler_sysinfo.cpp"
)

add_sources( SOURCE_GROUP "Windows"
    "${ENGINE_SOURCE_DIR}/windows/console.cpp"
    "${ENGINE_SOURCE_DIR}/windows/console.h"
    "${ENGINE_SOURCE_DIR}/windows/system.cpp"
    "${ENGINE_SOURCE_DIR}/windows/system.h"
    "${ENGINE_SOURCE_DIR}/windows/background_dialogs.cpp"
    "${ENGINE_SOURCE_DIR}/windows/background_hooks.cpp"
    "${ENGINE_SOURCE_DIR}/windows/background_hooks.h"
    "${ENGINE_SOURCE_DIR}/windows/background_mode.cpp"
    "${ENGINE_SOURCE_DIR}/windows/background_mode.h"
    "${ENGINE_SOURCE_DIR}/windows/background_window.cpp"
    "${ENGINE_SOURCE_DIR}/windows/background_window.h"
    "${ENGINE_SOURCE_DIR}/windows/userdir.cpp"
    "${ENGINE_SOURCE_DIR}/windows/userdir.h"
)

add_sources( SOURCE_GROUP "CPU"
    "cpu.cpp"
)

add_sources( SOURCE_GROUP "Runtime"
    "mimalloc_redirect.cpp"
    "callbacks.cpp"
    "hooks.cpp"
    "commandline.cpp"
    "logging.cpp"
    "memaddr.cpp"
    "memstd.cpp"
    "module.cpp"
    "module_statics.cpp"
    "tfoenvironment.cpp"
    "tier0_iface.cpp"
    "utility.cpp"
)

file( GLOB TIER0_PUBLIC_HEADERS
    "${ENGINE_SOURCE_DIR}/public/tier0/*"
)
add_sources( SOURCE_GROUP "Public"
    "${TIER0_PUBLIC_HEADERS}"
)

end_sources()

# The crash handler compresses the minidump it embeds in the report.
target_link_libraries( ${PROJECT_NAME} PRIVATE
    "libmimalloc"
    "libzstd"
    "Rpcrt4"
)

find_program( TIER0_MESSAGE_COMPILER NAMES mc.exe REQUIRED )
set( TIER0_ETW_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/etw" )
file( MAKE_DIRECTORY "${TIER0_ETW_GENERATED_DIR}" )
add_custom_command(
    OUTPUT
        "${TIER0_ETW_GENERATED_DIR}/ValveETWProviderEvents.h"
        "${TIER0_ETW_GENERATED_DIR}/ValveETWProviderEvents.rc"
    COMMAND "${TIER0_MESSAGE_COMPILER}" -um
        "${CMAKE_CURRENT_SOURCE_DIR}/valveetwprovider.man"
        -z ValveETWProviderEvents
        -h "${TIER0_ETW_GENERATED_DIR}"
        -r "${TIER0_ETW_GENERATED_DIR}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/valveetwprovider.man"
    VERBATIM
)
target_sources( ${PROJECT_NAME} PRIVATE
    "${TIER0_ETW_GENERATED_DIR}/ValveETWProviderEvents.h"
)
target_include_directories( ${PROJECT_NAME} PUBLIC
    "${TIER0_ETW_GENERATED_DIR}"
)

# The crash sounds are resources of the module that links this library; a
# static library cannot carry resources itself.
target_sources( ${PROJECT_NAME} INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/crashhandler.rc"
    "${CMAKE_CURRENT_SOURCE_DIR}/assert_dialog.rc"
)

add_subdirectory( "${CMAKE_SOURCE_DIR}/tests/tier0" "${CMAKE_BINARY_DIR}/tests/tier0" )
