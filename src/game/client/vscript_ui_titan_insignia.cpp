//=============================================================================//
// Purpose: UI script bindings for custom Titan insignia selection.
//=============================================================================//
#include "core/stdafx.h"
#include "vscript/vscript.h"
#include "game/shared/titan_insignia.h"

static void TitanInsignia_PushFile(HSQUIRRELVM v, const TitanInsigniaFile_t& file)
{
	sq_newtable(v);
	const char* keys[] = { "file", "image", "error" };
	const std::string* values[] = { &file.file, &file.image, &file.error };
	for (int i = 0; i < 3; ++i)
	{
		sq_pushstring(v, keys[i], -1);
		sq_pushstring(v, values[i]->c_str(), static_cast<SQInteger>(values[i]->size()));
		sq_newslot(v, -3, SQFalse);
	}
}

static SQInteger UIScript_GetTitanInsigniaFiles(HSQUIRRELVM v)
{
	sq_newarray(v, 0);
	for (const TitanInsigniaFile_t& file : TitanInsignia_GetFiles())
	{
		TitanInsignia_PushFile(v, file);
		sq_arrayappend(v, -2);
	}
	return 1;
}

static SQInteger UIScript_GetTitanInsignia(HSQUIRRELVM v)
{
	TitanInsignia_PushFile(v, TitanInsignia_GetSelection());
	return 1;
}

static SQInteger UIScript_SetTitanInsignia(HSQUIRRELVM v)
{
	const SQChar* name = nullptr;
	if (SQ_FAILED(sq_getstring(v, 2, &name)) || !name)
		return sq_throwerror(v, "Expected a file name string");
	std::string error;
	if (!TitanInsignia_SetSelection(name, error))
		return sq_throwerror(v, "Not a supported image file name in r1/insignias");
	sq_pushstring(v, error.c_str(), static_cast<SQInteger>(error.size()));
	return 1;
}

static SQInteger UIScript_OpenTitanInsigniaFolder(HSQUIRRELVM v)
{
	if (!TitanInsignia_OpenFolder())
		return sq_throwerror(v, "Cannot create r1/insignias");
	return 0;
}

static void TitanInsignia_RegisterUIFunctions(CSquirrelVM* const s)
{
	DEFINE_UI_SCRIPTFUNC_NAMED(s, GetTitanInsigniaFiles,
		"The images in r1/insignias as tables { file, image, error }; image is a menu image name, error is set for files that cannot be used",
		"array", "", ".", 1);
	DEFINE_UI_SCRIPTFUNC_NAMED(s, GetTitanInsignia,
		"The selected custom Titan insignia as { file, image, error }; file is empty for none, image is a menu image name while it is usable",
		"table", "", ".", 1);
	DEFINE_UI_SCRIPTFUNC_NAMED(s, SetTitanInsignia,
		"Selects an image in r1/insignias as your custom Titan insignia (empty: none); returns why it cannot be used, or an empty string",
		"string", "string file", ".s", 2);
	DEFINE_UI_SCRIPTFUNC_NAMED(s, OpenTitanInsigniaFolder,
		"Opens r1/insignias in Explorer, creating it when missing", "void", "", ".", 1);
}

ON_DLL_LOAD_CLIENT("launcher.dll", TitanInsigniaUIRegistration, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::UI, &TitanInsignia_RegisterUIFunctions);
});
