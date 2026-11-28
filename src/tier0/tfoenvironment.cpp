//=============================================================================//
//
// Purpose: Configures the game's environment object for an executable that
//          is not the game's own.
//
//=============================================================================//
#include "tier0/tfoenvironment.h"

// Slot metadata is used only at the native vptr-patching boundary below.
constexpr size_t TFOENV_VTABLE_SIZE = 27;
constexpr size_t TFOENV_VTABLE_GETBINDIRW = 3;
constexpr size_t TFOENV_VTABLE_GETDATADIRW = 4;
constexpr size_t TFOENV_VTABLE_GETBINDIRA = 5;
constexpr size_t TFOENV_VTABLE_GETDATADIRA = 6;
constexpr size_t TFOENV_VTABLE_SETPASSPORT = 17;

// The launcher starts the client only when the environment holds a passport;
// the game's own executable gets it from the Nexon launcher.
static const char* const TFOENV_PASSPORT = "r1delta";


static void* s_EnvironmentVTable[TFOENV_VTABLE_SIZE];

static TFOEnvironmentDirs_t s_Dirs;
static TFOWideString_t s_BinDirW;
static TFOWideString_t s_DataDirW;
static string s_svBinDirA;
static string s_svBaseDirA;

//-----------------------------------------------------------------------------
// Purpose: converts a path to the ANSI code page, which is what the game's
//          narrow path getters hold; fatal for a path it cannot represent
//-----------------------------------------------------------------------------
static string TFOEnvironment_ToAnsi(const wstring& svWide)
{
	BOOL bUsedDefaultChar = FALSE;
	const int nLen = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, svWide.c_str(), static_cast<int>(svWide.length()),
		NULL, 0, NULL, &bUsedDefaultChar);

	if (nLen <= 0 || bUsedDefaultChar)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE,
			"The path \"%ls\" has characters outside the system code page, which the game cannot load from\n", svWide.c_str());
	}

	string svAnsi(nLen, '\0');
	WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, svWide.c_str(), static_cast<int>(svWide.length()),
		svAnsi.data(), nLen, NULL, NULL);

	return svAnsi;
}

//-----------------------------------------------------------------------------
// Purpose: makes a string object that points at a string owned by 's_Dirs'
//-----------------------------------------------------------------------------
static TFOWideString_t TFOEnvironment_MakeWideString(const wstring& svSource)
{
	TFOWideString_t result;

	result.m_pPtr = svSource.c_str();
	result.m_nSize = svSource.length();
	// At or above the inline buffer size, so the reader takes the pointer.
	result.m_nCapacity = Max(svSource.length(), sizeof(result.m_Buf) / sizeof(wchar_t));

	return result;
}

static const TFOWideString_t* TFOEnvironment_GetBinDirW(const ITFOEnvironment*) { return &s_BinDirW; }
static const TFOWideString_t* TFOEnvironment_GetDataDirW(const ITFOEnvironment*) { return &s_DataDirW; }
static const char* TFOEnvironment_GetBinDirA(const ITFOEnvironment*) { return s_svBinDirA.c_str(); }
static const char* TFOEnvironment_GetDataDirA(const ITFOEnvironment*) { return s_svBaseDirA.c_str(); }

//-----------------------------------------------------------------------------
// Purpose: overrides the directories of the game's environment object and
//          sets its passport
// Input  : &dirs - 
//-----------------------------------------------------------------------------
void TFOEnvironment_Init(const TFOEnvironmentDirs_t& dirs)
{
	s_Dirs = dirs;
	s_BinDirW = TFOEnvironment_MakeWideString(s_Dirs.m_svBinDir);
	s_DataDirW = TFOEnvironment_MakeWideString(s_Dirs.m_svDataDir);
	s_svBinDirA = TFOEnvironment_ToAnsi(s_Dirs.m_svBinDir);
	s_svBaseDirA = TFOEnvironment_ToAnsi(s_Dirs.m_svBaseDir);

	ITFOEnvironment* (*const v_GetTFOEnvironment)() =
		g_Tier0Dll.GetExportedSymbol("GetTFOEnvironment").RCast<ITFOEnvironment* (*)()>();

	if (!v_GetTFOEnvironment)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "%s does not export 'GetTFOEnvironment'\n", g_Tier0Dll.GetModuleName().c_str());
	}

	// The first call constructs the object from the process command line.
	// TFOEnvironment::Init is never called: it derives the directories from
	// the path of the process executable.
	ITFOEnvironment* const pEnvironment = v_GetTFOEnvironment();
	void** const ppObjectVTable = reinterpret_cast<void**>(pEnvironment);

	// TFOEnvironment vftable, and the getters replaced below.
	const CMemory pVTable = g_Tier0Dll.Offset(0x4E4F0);
	void** const ppVTable = pVTable.RCast<void**>();

	const void* const pGetBinDirW = Module_CheckedRVA(g_Tier0Dll, 0x3060, "48 8D 41 10 C3");
	const void* const pGetDataDirW = Module_CheckedRVA(g_Tier0Dll, 0x3070, "48 8D 41 30 C3");
	const void* const pGetBinDirA = Module_CheckedRVA(g_Tier0Dll, 0x3080, "48 83 79 68 10 48 8D 41 50 72 03 48 8B 00 C3");
	const void* const pGetDataDirA = Module_CheckedRVA(g_Tier0Dll, 0x3090, "48 8D 41 70 48 83 78 18 10 72 03 48 8B 00 C3");
	const void* const pSetPassport = Module_CheckedRVA(g_Tier0Dll, 0x1DD0, "80 3A 00 75 0F 45 33 C0 48 81 C1 90 00 00 00 E9");

	if (*ppObjectVTable != ppVTable ||
		ppVTable[TFOENV_VTABLE_GETBINDIRW] != pGetBinDirW ||
		ppVTable[TFOENV_VTABLE_GETDATADIRW] != pGetDataDirW ||
		ppVTable[TFOENV_VTABLE_GETBINDIRA] != pGetBinDirA ||
		ppVTable[TFOENV_VTABLE_GETDATADIRA] != pGetDataDirA ||
		ppVTable[TFOENV_VTABLE_SETPASSPORT] != pSetPassport)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "The environment object of %s is not the supported build\n",
			g_Tier0Dll.GetModuleName().c_str());
	}

	pEnvironment->SetPassport(TFOENV_PASSPORT);

	// The game's modules read the fields directly while the object carries
	// its original vtable pointer and make the virtual call otherwise, so a
	// swapped pointer makes the replaced getters effective for every reader.
	// This is a copy of the native table for the existing vptr detour, not a
	// disconnected interface declaration. Untouched entries remain native.
	memcpy(s_EnvironmentVTable, ppVTable, sizeof(s_EnvironmentVTable));
	s_EnvironmentVTable[TFOENV_VTABLE_GETBINDIRW] = &TFOEnvironment_GetBinDirW;
	s_EnvironmentVTable[TFOENV_VTABLE_GETDATADIRW] = &TFOEnvironment_GetDataDirW;
	s_EnvironmentVTable[TFOENV_VTABLE_GETBINDIRA] = &TFOEnvironment_GetBinDirA;
	s_EnvironmentVTable[TFOENV_VTABLE_GETDATADIRA] = &TFOEnvironment_GetDataDirA;

	*ppObjectVTable = s_EnvironmentVTable;
}
