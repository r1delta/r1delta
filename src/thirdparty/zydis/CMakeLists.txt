cmake_minimum_required( VERSION 3.16 )
add_module( "lib" "libzydis" "" ${FOLDER_CONTEXT} TRUE TRUE )

# Zydis 4.1.1 (https://github.com/zyantific/zydis, MIT, zydis/LICENSE) and its
# dependency Zycore 1.5.1 at the commit the Zydis 4.1.1 tag pins
# (https://github.com/zyantific/zycore-c, MIT, zycore/LICENSE), both unmodified
# from the GitHub source archives of the tag and of the commit. Retained vendor
# sources; this directory is not built after removal of the standalone hook
# checker. No game module links this library.

start_sources()

add_sources( SOURCE_GROUP "Zydis/Include"
	"zydis/include/Zydis/Decoder.h"
	"zydis/include/Zydis/DecoderTypes.h"
	"zydis/include/Zydis/Defines.h"
	"zydis/include/Zydis/Disassembler.h"
	"zydis/include/Zydis/Encoder.h"
	"zydis/include/Zydis/Formatter.h"
	"zydis/include/Zydis/FormatterBuffer.h"
	"zydis/include/Zydis/Generated/EnumISAExt.h"
	"zydis/include/Zydis/Generated/EnumISASet.h"
	"zydis/include/Zydis/Generated/EnumInstructionCategory.h"
	"zydis/include/Zydis/Generated/EnumMnemonic.h"
	"zydis/include/Zydis/Generated/EnumRegister.h"
	"zydis/include/Zydis/Internal/DecoderData.h"
	"zydis/include/Zydis/Internal/EncoderData.h"
	"zydis/include/Zydis/Internal/FormatterATT.h"
	"zydis/include/Zydis/Internal/FormatterBase.h"
	"zydis/include/Zydis/Internal/FormatterIntel.h"
	"zydis/include/Zydis/Internal/SharedData.h"
	"zydis/include/Zydis/Internal/String.h"
	"zydis/include/Zydis/MetaInfo.h"
	"zydis/include/Zydis/Mnemonic.h"
	"zydis/include/Zydis/Register.h"
	"zydis/include/Zydis/Segment.h"
	"zydis/include/Zydis/SharedTypes.h"
	"zydis/include/Zydis/ShortString.h"
	"zydis/include/Zydis/Status.h"
	"zydis/include/Zydis/Utils.h"
	"zydis/include/Zydis/Zydis.h"
)

add_sources( SOURCE_GROUP "Zydis/Source"
	"zydis/src/Decoder.c"
	"zydis/src/DecoderData.c"
	"zydis/src/Disassembler.c"
	"zydis/src/Encoder.c"
	"zydis/src/EncoderData.c"
	"zydis/src/Formatter.c"
	"zydis/src/FormatterATT.c"
	"zydis/src/FormatterBase.c"
	"zydis/src/FormatterBuffer.c"
	"zydis/src/FormatterIntel.c"
	"zydis/src/Generated/AccessedFlags.inc"
	"zydis/src/Generated/DecoderTables.inc"
	"zydis/src/Generated/EncoderTables.inc"
	"zydis/src/Generated/EnumISAExt.inc"
	"zydis/src/Generated/EnumISASet.inc"
	"zydis/src/Generated/EnumInstructionCategory.inc"
	"zydis/src/Generated/EnumMnemonic.inc"
	"zydis/src/Generated/EnumRegister.inc"
	"zydis/src/Generated/FormatterStrings.inc"
	"zydis/src/Generated/GetRelInfo.inc"
	"zydis/src/Generated/InstructionDefinitions.inc"
	"zydis/src/Generated/InstructionEncodings.inc"
	"zydis/src/Generated/OperandDefinitions.inc"
	"zydis/src/Generated/RegisterClassLookup.inc"
	"zydis/src/Generated/RegisterLookup.inc"
	"zydis/src/MetaInfo.c"
	"zydis/src/Mnemonic.c"
	"zydis/src/Register.c"
	"zydis/src/Segment.c"
	"zydis/src/SharedData.c"
	"zydis/src/String.c"
	"zydis/src/Utils.c"
	"zydis/src/Zydis.c"
)

add_sources( SOURCE_GROUP "Zycore/Include"
	"zycore/include/Zycore/API/Memory.h"
	"zycore/include/Zycore/API/Process.h"
	"zycore/include/Zycore/API/Synchronization.h"
	"zycore/include/Zycore/API/Terminal.h"
	"zycore/include/Zycore/API/Thread.h"
	"zycore/include/Zycore/Allocator.h"
	"zycore/include/Zycore/ArgParse.h"
	"zycore/include/Zycore/Atomic.h"
	"zycore/include/Zycore/Bitset.h"
	"zycore/include/Zycore/Comparison.h"
	"zycore/include/Zycore/Defines.h"
	"zycore/include/Zycore/Format.h"
	"zycore/include/Zycore/Internal/AtomicGNU.h"
	"zycore/include/Zycore/Internal/AtomicMSVC.h"
	"zycore/include/Zycore/LibC.h"
	"zycore/include/Zycore/List.h"
	"zycore/include/Zycore/Object.h"
	"zycore/include/Zycore/Status.h"
	"zycore/include/Zycore/String.h"
	"zycore/include/Zycore/Types.h"
	"zycore/include/Zycore/Vector.h"
	"zycore/include/Zycore/Zycore.h"
)

add_sources( SOURCE_GROUP "Zycore/Source"
	"zycore/src/API/Memory.c"
	"zycore/src/API/Process.c"
	"zycore/src/API/Synchronization.c"
	"zycore/src/API/Terminal.c"
	"zycore/src/API/Thread.c"
	"zycore/src/Allocator.c"
	"zycore/src/ArgParse.c"
	"zycore/src/Bitset.c"
	"zycore/src/Format.c"
	"zycore/src/List.c"
	"zycore/src/String.c"
	"zycore/src/Vector.c"
	"zycore/src/Zycore.c"
)

end_sources()

thirdparty_suppress_warnings()

target_include_directories( ${PROJECT_NAME} PUBLIC
	"${CMAKE_CURRENT_SOURCE_DIR}/zydis/include"
	"${CMAKE_CURRENT_SOURCE_DIR}/zycore/include"
)

# The sources include their own headers with the library-relative path, and
# the Generated/*.inc tables are included by Decoder*.c, Formatter*.c and
# Mnemonic.c.
target_include_directories( ${PROJECT_NAME} PRIVATE
	"${CMAKE_CURRENT_SOURCE_DIR}/zydis/src"
)

target_compile_definitions( ${PROJECT_NAME} PUBLIC
	"ZYCORE_STATIC_BUILD"
	"ZYDIS_STATIC_BUILD"
)
