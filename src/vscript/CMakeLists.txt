cmake_minimum_required( VERSION 3.16 )
add_module( "lib" "vscript" "vpc" ${FOLDER_CONTEXT} TRUE TRUE )

start_sources()

add_sources( SOURCE_GROUP "Private"
    "vscript.cpp"
    "vscript.h"
    "vscript_autorun.cpp"
    "vscript_cmds.cpp"
    "vscript_hooks.cpp"
    "vscript_hooks.h"
    "vscript_hooks_logic.h"
    "scriptmanager.cpp"
    "scriptmanager.h"
)

add_sources( SOURCE_GROUP "Squirrel/vsquirrel"
    "languages/squirrel/vsquirrel/vsquirrel.cpp"
    "languages/squirrel/vsquirrel/vsquirrel.h"
)

add_sources( SOURCE_GROUP "Squirrel_RE/squirrel"
    "languages/squirrel_re/squirrel/sqapi.cpp"
    "languages/squirrel_re/squirrel/sqclass.cpp"
    "languages/squirrel_re/squirrel/sqclass.h"
    "languages/squirrel_re/squirrel/sqobject.cpp"
    "languages/squirrel_re/squirrel/sqstate.cpp"
    "languages/squirrel_re/squirrel/sqvm.cpp"
)

add_sources( SOURCE_GROUP "Squirrel_RE/sqstdlib"
    "languages/squirrel_re/sqstdlib/sqstdaux.cpp"
)

add_sources( SOURCE_GROUP "Squirrel_RE/include"
    "languages/squirrel_re/include/sqarray.h"
    "languages/squirrel_re/include/sqclosure.h"
    "languages/squirrel_re/include/sqfuncproto.h"
    "languages/squirrel_re/include/sqobject.h"
    "languages/squirrel_re/include/sqstate.h"
    "languages/squirrel_re/include/sqstdaux.h"
    "languages/squirrel_re/include/sqstring.h"
    "languages/squirrel_re/include/sqtable.h"
    "languages/squirrel_re/include/squirrel.h"
    "languages/squirrel_re/include/squserdata.h"
    "languages/squirrel_re/include/squtils.h"
    "languages/squirrel_re/include/sqvm.h"
)

add_sources( SOURCE_GROUP "Public"
    "${ENGINE_SOURCE_DIR}/public/vscript/ivscript.h"
)

end_sources()

target_include_directories( ${PROJECT_NAME} PRIVATE "${ENGINE_SOURCE_DIR}/vscript/languages/squirrel_re/include/" )

add_subdirectory( "${CMAKE_SOURCE_DIR}/tests/vscript" "${CMAKE_BINARY_DIR}/tests/vscript" )
