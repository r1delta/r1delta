# -----------------------------------------------------------------------------
# Debug info. 'Z7' embeds the symbols in every object file and the linker
# writes the one PDB, so compiles never wait on the PDB server that '/Zi'
# routes every cl.exe of a target through. 'Zi' is the old behaviour
# (-DR1D_DEBUG_INFO=Zi).
# -----------------------------------------------------------------------------
set( R1D_DEBUG_INFO "Z7" CACHE STRING "Compile-time debug info format: Z7 or Zi" )
set_property( CACHE R1D_DEBUG_INFO PROPERTY STRINGS "Z7" "Zi" )
if( R1D_DEBUG_INFO STREQUAL "Z7" )
    set( R1D_DEBUG_INFO_FLAGS $<$<CXX_COMPILER_ID:MSVC>:/Z7> )
    set( R1D_DEBUG_LINK_FLAG "/DEBUG:FULL" ) # FASTLINK would leave the symbols in the objects
else()
    set( R1D_DEBUG_INFO_FLAGS $<$<CXX_COMPILER_ID:MSVC>:/Zf> $<$<CXX_COMPILER_ID:MSVC>:/Zi> )
    set( R1D_DEBUG_LINK_FLAG "/DEBUG" )
endif()

# -----------------------------------------------------------------------------
# Unity builds (see add_module). The batch size trades total compile time
# against the time one edited file takes to rebuild: the whole batch is rebuilt.
# -----------------------------------------------------------------------------
option( R1D_UNITY_BUILD "Compile the SDK modules in unity batches" ON )
set( R1D_UNITY_BATCH_SIZE "8" CACHE STRING "Source files per unity batch" )
# Modules compiled without unity batching.
set( R1D_NON_UNITY_MODULES "" CACHE STRING "Modules compiled without unity batching" )
# Source files (regular expressions on the absolute path) compiled on their own
# even in a unity module. These are files that others are editing right now
# (a rebuild after an edit costs only the file) or that clash with another
# file's file-local names; see docs/BUILD.md. The vendored libraries are not
# modified: their clashing files are left out instead.
set( R1D_NON_UNITY_SOURCE_PATTERNS
    "/materialsystem/(r2look|rtl)_[^/]*[.]cpp$"
    "/thirdparty/opus/celt/celt_encoder[.]c$" # redefines opus_custom_encoder_get_size
    "/thirdparty/opus/silk/NLSF2A[.]c$" # redefines the macro QA
    "/thirdparty/zstd/dictBuilder/(fastcover|zdict)[.]c$" # include dictBuilder/cover.h, which has no include guard
)

# -----------------------------------------------------------------------------
# Setup each build configuration
# -----------------------------------------------------------------------------
macro( apply_project_settings )
    # CMake's own Debug flags carry /Zi.
    if( R1D_DEBUG_INFO STREQUAL "Z7" )
        foreach( R1D_LANG C CXX )
            string( REPLACE "/Zi" "/Z7" CMAKE_${R1D_LANG}_FLAGS_DEBUG "${CMAKE_${R1D_LANG}_FLAGS_DEBUG}" )
        endforeach()
    endif()

    # Set common settings for all configurations
    add_compile_options(
        $<$<CXX_COMPILER_ID:MSVC>:/permissive->
        $<$<CXX_COMPILER_ID:MSVC>:/MP>
        ${R1D_DEBUG_INFO_FLAGS}
        $<$<CXX_COMPILER_ID:MSVC>:/W4>
        $<$<CXX_COMPILER_ID:MSVC>:/GR>
    )

    # Suppress certain compiler warnings
    # ( !don't suppress warnings here that are specific to a project! )
    add_compile_options(
        $<$<CXX_COMPILER_ID:MSVC>:/wd4996> # 'The POSIX name for this item is deprecated'
        $<$<CXX_COMPILER_ID:MSVC>:/wd4127> # 'Consider using 'if constexpr' statement instead'
    )

    # Some thirdparty code have Warnings as Errors disabled; this option won't override those.
    option( OPTION_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON )

    set( OPTION_LTCG_MODE "OFF" CACHE STRING "Enables link-time code generation (significantly increases compile times)" )
    set_property( CACHE OPTION_LTCG_MODE PROPERTY STRINGS
    "OFF"
    "ON"  # Only on projects that specified LTCG
    "ALL" # All projects, whether or not LTCG was specified
    )

    option( OPTION_CERTAIN "This build is certain; debug statements (such as DevMsg(...)) will NOT be compiled" OFF )
    option( OPTION_RETAIL "This build is retail; enable this among with 'OPTION_CERTAIN' to form a release build" OFF )

    # Set common defines
    add_compile_definitions(
        "_CRT_SECURE_NO_WARNINGS"

        # Target is 64bits only.
        "PLATFORM_64BITS"
    )

    if( ${OPTION_CERTAIN} )
    add_compile_definitions(
        "_CERT"
    )
    endif()

    if( ${OPTION_RETAIL} )
    add_compile_definitions(
        "_RETAIL"
    )
    endif()

    # Set settings for Debug configuration
    add_compile_options(
        $<$<AND:$<CXX_COMPILER_ID:MSVC>,$<CONFIG:Debug>>:/MTd>
    )

    # Set settings for Profile configuration
    add_compile_options(
        $<$<AND:$<CXX_COMPILER_ID:MSVC>,$<CONFIG:Profile>>:/Ox>
        $<$<AND:$<CXX_COMPILER_ID:MSVC>,$<CONFIG:Profile>>:/GF>
        $<$<AND:$<CXX_COMPILER_ID:MSVC>,$<CONFIG:Profile>>:/MT>
    )
    set( CMAKE_EXE_LINKER_FLAGS_PROFILE "${CMAKE_EXE_LINKER_FLAGS_PROFILE} /PROFILE" )

    # Set settings for Release configuration
    add_compile_options(
        $<$<AND:$<CXX_COMPILER_ID:MSVC>,$<CONFIG:Release>>:/GF>
        $<$<AND:$<CXX_COMPILER_ID:MSVC>,$<CONFIG:Release>>:/MT>
        $<$<AND:$<CXX_COMPILER_ID:MSVC>,$<CONFIG:Release>>:/EHsc>
    )

    if( ${OPTION_LTCG_MODE} STREQUAL "ALL" )
        set( CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON )
        set( CMAKE_INTERPROCEDURAL_OPTIMIZATION_PROFILE ON )
    endif()

    # One line: Ninja passes the string through verbatim, and a newline inside
    # it glues the options together.
    set( CMAKE_EXE_LINKER_FLAGS_RELEASE
        "${CMAKE_EXE_LINKER_FLAGS_RELEASE} /OPT:REF /OPT:ICF /RELEASE ${R1D_DEBUG_LINK_FLAG}"
    )

    # Commonly used directories across libraries
    include_directories(
        "${ENGINE_SOURCE_DIR}/"
        "${ENGINE_SOURCE_DIR}/public/"
        "${THIRDPARTY_SOURCE_DIR}/"
    )
endmacro()

# -----------------------------------------------------------------------------
# Setup build output directories for target
# -----------------------------------------------------------------------------
macro( set_target_output_dirs TARGET RUNTIME_DIR )
    # Libraries stay in each private CMake build tree, so separate builds never
    # link each other's objects.
    set_target_properties( ${TARGET} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${RUNTIME_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${RUNTIME_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${RUNTIME_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_PROFILE "${RUNTIME_DIR}"
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib/${TARGET}"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib/${TARGET}"
    )

    # Set output directories for each configuration
    foreach( CONFIG_TYPE ${CMAKE_CONFIGURATION_TYPES} )
        set_target_properties( ${TARGET} PROPERTIES
            "RUNTIME_OUTPUT_DIRECTORY_${CONFIG_TYPE}" "${RUNTIME_DIR}"
            "ARCHIVE_OUTPUT_DIRECTORY_${CONFIG_TYPE}" "${CMAKE_BINARY_DIR}/lib/${TARGET}/${CONFIG_TYPE}"
            "LIBRARY_OUTPUT_DIRECTORY_${CONFIG_TYPE}" "${CMAKE_BINARY_DIR}/lib/${TARGET}/${CONFIG_TYPE}"
            "LINK_FLAGS_${CONFIG_TYPE}" "/PDB:${PDB_FULL_PATH}"
        )
    endforeach()

    # Set PDB properties for release builds ( should be created )
    # CMake only copies the PCH's PDB for REUSE_FROM targets when it sees /Zi in these flags.
    if( NOT R1D_DEBUG_INFO STREQUAL "Z7" )
        set( CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} /Zi" )
    endif()
    set( PDB_OUTPUT_DIRECTORY "RUNTIME_OUTPUT_DIRECTORY_${CONFIG_TYPE}" )

    # Set linker properties
    set( CMAKE_SHARED_LINKER_FLAGS_RELEASE "${CMAKE_SHARED_LINKER_FLAGS_RELEASE} ${R1D_DEBUG_LINK_FLAG} /OPT:REF /OPT:ICF" )
    set( CMAKE_SHARED_LINKER_FLAGS_PROFILE "${CMAKE_SHARED_LINKER_FLAGS_PROFILE} ${R1D_DEBUG_LINK_FLAG} /PROFILE" )
endmacro()
