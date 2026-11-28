//=============================================================================//
//
// Purpose: Start-up of the networking systems.
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/common.h"
#include "engine/client/cl_main.h"
#include "networksystem/masterserver_internal.h"
#include "networksystem/scripterror_report.h"
#include "networksystem/networksystem.h"

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD_RELIESON("engine.dll", VNetworkSystemPatches, VHostLevelLoadPatches, [](CModule&)
{
	// Runs once when engine.dll is mapped; nothing to undo on detach.

	MasterServer_Init();
	CL_PlatformUserId_Init();
	CL_IsAdult_Init();
	CL_AccountHold_Init();
	ScriptErrorTelemetry_Init();
});
