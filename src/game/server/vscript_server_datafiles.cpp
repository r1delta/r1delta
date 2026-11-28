//=============================================================================//
//
// Purpose: Server natives that keep script data in named files of the user
//          directory, so it survives a map change and a game restart
//
// Server script has no file access. These natives read and write whole text
// files of one directory, '<user directory>\Respawn\R1Delta\script_data'
// ('-r1delta_userdir' or Saved Games), named '<name>.txt'. A name is 1 to 64
// letters, digits, '_', '-' or '.', not starting with '.', so a script can
// never reach another directory. Used by the HL2 addon's buggy ghost replay
// to keep its recorded takes.
//
//=============================================================================//
#include "core/stdafx.h"
#include "vscript/vscript.h"
#include "windows/userdir.h"

#include <algorithm>
#include <filesystem>
#include <fstream>

constexpr size_t SCRIPTDATA_MAX_NAME_LENGTH = 64;
constexpr uint64 SCRIPTDATA_MAX_FILE_SIZE = 16u * 1024u * 1024u;
constexpr wchar_t SCRIPTDATA_EXTENSION[] = L".txt";

static bool ScriptData_IsValidName(const char* const pszName)
{
	const size_t nLength = strlen(pszName);

	if (nLength == 0 || nLength > SCRIPTDATA_MAX_NAME_LENGTH || pszName[0] == '.')
		return false;

	return std::all_of(pszName, pszName + nLength, [](const char c)
		{
			return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
		});
}

static bool ScriptData_GetDirectory(std::filesystem::path& directory)
{
	const std::filesystem::path& userDir = UserDir_GetRoot();

	if (userDir.empty())
		return false;

	directory = userDir / L"Respawn" / L"R1Delta" / L"script_data";
	return true;
}

// Name argument at stack index 2 to its file; false after sq_throwerror.
static SQInteger ScriptData_GetPath(HSQUIRRELVM v, std::filesystem::path& path)
{
	const SQChar* pszName = nullptr;

	if (SQ_FAILED(sq_getstring(v, 2, &pszName)) || !ScriptData_IsValidName(pszName))
		return sq_throwerror(v, "name must be 1 to 64 letters, digits, '_', '-' or '.', not starting with '.'");

	std::filesystem::path directory;

	if (!ScriptData_GetDirectory(directory))
		return sq_throwerror(v, "the user directory is unknown");

	path = directory / (std::filesystem::path(pszName).wstring() + SCRIPTDATA_EXTENSION);
	return 0;
}

//-----------------------------------------------------------------------------
// Purpose: replaces the data file of a name with the text
// Input  : string name, string text
//-----------------------------------------------------------------------------
static SQInteger ServerScript_ScriptDataWrite(HSQUIRRELVM v)
{
	std::filesystem::path path;

	if (SQ_FAILED(ScriptData_GetPath(v, path)))
		return SQ_ERROR;

	const SQChar* pszText = nullptr;

	if (SQ_FAILED(sq_getstring(v, 3, &pszText)))
		return sq_throwerror(v, "text must be a string");

	const SQInteger nSize = sq_getsize(v, 3);

	if (nSize < 0 || static_cast<uint64>(nSize) > SCRIPTDATA_MAX_FILE_SIZE)
		return sq_throwerror(v, "text is larger than 16 MiB");

	std::error_code error;
	std::filesystem::create_directories(path.parent_path(), error);

	if (error)
		return sq_throwerror(v, "can't create the script_data directory");

	// A complete temporary file replaces the old one, so a failed write
	// never leaves half a file under the name.
	std::filesystem::path temporary = path;
	temporary += L".tmp";

	{
		std::ofstream file(temporary, std::ios::binary | std::ios::trunc);

		if (!file || !file.write(pszText, static_cast<std::streamsize>(nSize)) || !file.flush())
		{
			file.close();
			std::filesystem::remove(temporary, error);
			return sq_throwerror(v, "can't write the data file");
		}
	}

	if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		std::filesystem::remove(temporary, error);
		return sq_throwerror(v, "can't replace the data file");
	}

	return 0;
}

//-----------------------------------------------------------------------------
// Purpose: returns the text of a name's data file, or null when it has none
// Input  : string name
//-----------------------------------------------------------------------------
static SQInteger ServerScript_ScriptDataRead(HSQUIRRELVM v)
{
	std::filesystem::path path;

	if (SQ_FAILED(ScriptData_GetPath(v, path)))
		return SQ_ERROR;

	std::error_code error;

	if (!std::filesystem::is_regular_file(path, error))
	{
		sq_pushnull(v);
		return 1;
	}

	const uint64 nSize = std::filesystem::file_size(path, error);

	if (error || nSize > SCRIPTDATA_MAX_FILE_SIZE)
		return sq_throwerror(v, "the data file is unreadable or larger than 16 MiB");

	std::ifstream file(path, std::ios::binary);
	std::string svText(static_cast<size_t>(nSize), '\0');

	if (!file || (nSize && !file.read(svText.data(), static_cast<std::streamsize>(nSize))))
		return sq_throwerror(v, "can't read the data file");

	sq_pushstring(v, svText.c_str(), static_cast<SQInteger>(svText.size()));
	return 1;
}

//-----------------------------------------------------------------------------
// Purpose: deletes a name's data file; true when there was one
// Input  : string name
//-----------------------------------------------------------------------------
static SQInteger ServerScript_ScriptDataDelete(HSQUIRRELVM v)
{
	std::filesystem::path path;

	if (SQ_FAILED(ScriptData_GetPath(v, path)))
		return SQ_ERROR;

	std::error_code error;
	const bool bRemoved = std::filesystem::remove(path, error);

	if (error)
		return sq_throwerror(v, "can't delete the data file");

	sq_pushbool(v, bRemoved ? SQTrue : SQFalse);
	return 1;
}

//-----------------------------------------------------------------------------
// Purpose: returns the names that have a data file, sorted
//-----------------------------------------------------------------------------
static SQInteger ServerScript_ScriptDataList(HSQUIRRELVM v)
{
	std::filesystem::path directory;

	if (!ScriptData_GetDirectory(directory))
		return sq_throwerror(v, "the user directory is unknown");

	std::vector<std::string> vecNames;
	std::error_code error;

	for (std::filesystem::directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
	{
		const std::filesystem::path& file = it->path();

		if (!it->is_regular_file(error) || file.extension() != SCRIPTDATA_EXTENSION)
			continue;

		const std::string svName = file.stem().string();

		if (ScriptData_IsValidName(svName.c_str()))
			vecNames.push_back(svName);
	}

	std::sort(vecNames.begin(), vecNames.end());
	sq_newarray(v, 0);

	for (const std::string& svName : vecNames)
	{
		sq_pushstring(v, svName.c_str(), static_cast<SQInteger>(svName.size()));
		sq_arrayappend(v, -2);
	}

	return 1;
}

static void ScriptData_RegisterServerFunctions(CSquirrelVM* const s)
{
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, ScriptDataWrite, "Replaces the text of a named script data file in the user directory", "void", "string name, string text", ".ss", 3);
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, ScriptDataRead, "Returns the text of a named script data file, or null", "string", "string name", ".s", 2);
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, ScriptDataDelete, "Deletes a named script data file; true when it existed", "bool", "string name", ".s", 2);
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, ScriptDataList, "Returns the names of the script data files, sorted", "array", "", ".", 1);
}

ON_DLL_LOAD("launcher.dll", ScriptDataFilesRegistration, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::SERVER, &ScriptData_RegisterServerFunctions);
});
