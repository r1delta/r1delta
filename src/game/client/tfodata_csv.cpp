//=============================================================================//
//
// Purpose: The client's TFO data tables.
//
//=============================================================================//
#include "core/stdafx.h"

//-----------------------------------------------------------------------------
// Purpose: the TFO data tables ship only in the TFO .pkg fileset, which this
//          game does not mount. Leaving the reader closed makes the caller
//          see a table with no rows.
//-----------------------------------------------------------------------------
// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
// The receiver stays opaque: no Source or target class declaration proves this
// reader's class or ties it to the differently shaped material reader.
DECLARE_HOOK(ClientTFODataCsvReader_Open, "client.dll + 0x689840 : 48 89 5C 24 10 48 89 6C 24 18 57 48 83 EC 30 49 8B D8",
	[](auto&, void* /*thisptr*/, void* /*pFileSystem*/, const char* /*pszPath*/) -> unsigned char
{
	return false;
});
