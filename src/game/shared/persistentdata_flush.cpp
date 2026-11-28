//=============================================================================//
//
// Purpose: Persistent data flush points and schema reload.
//
// The store saves 1 s after the last change (persistentdata_client.cpp) and at
// shutdown; these points save it earlier, before anything that can end the
// session or the process without a clean shutdown:
//  - the engine writing profile.cfg (the owner marker convar is set first,
//    so the profile says the store is the persistent data's owner);
//  - the callbacks of 'quit', 'exit' and 'disconnect', before they run.
// After an addon search path update the schema is parsed again and the
// client's store is mirrored into its convars once more.
//
// Client only, except the schema reload, which a dedicated server needs too.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier1/convar.h"
#include "tier1/cvar.h"
#include "engine/filesystem_engine.h"
#include "game/shared/persistentdata.h"
#include "game/shared/persistentdata_client.h"
#include "game/shared/persistentdata_store.h"

//-----------------------------------------------------------------------------
// Purpose: marks profile.cfg as written by a build whose persistent data lives
//          in the store (the archived convar is saved into the profile)
//-----------------------------------------------------------------------------
void PData_ClientPrepareProfileWrite()
{
	if (!PData_ClientEnsureLoaded())
		return;

	ConVar* const pOwner = g_pCVar->FindVar(PersistentDataStore::ProfileOwnerConVar);

	if (pOwner)
		pOwner->SetValue("1");
}

//-----------------------------------------------------------------------------
// Purpose: runs after every addon search path update
//-----------------------------------------------------------------------------
static void PData_OnAddonsChanged()
{
	if (!PDef_Reload())
		return;

	if (!IsDedicated())
		PData_ClientOnSchemaReloaded();
}

ON_DLL_LOAD("engine.dll", VPersistentDataFlushCallbacks, [](CModule&)
{
	FileSystem_AddAddonsChangedCallback(&PData_OnAddonsChanged);
});
