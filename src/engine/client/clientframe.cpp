//=============================================================================//
//
// Purpose: Native server client-frame snapshot ownership and frame copy calls.
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/client/clientframe.h"

void CServerClientFrame::SetSnapshot(CFrameSnapshot* const pSnapshot)
{
	CServerClientFrame__SetSnapshot(this, pSnapshot);
}

void CServerClientFrame::CopyFrame(const CServerClientFrame* const pOther)
{
	CServerClientFrame__CopyFrame(this, pOther);
}

void ClientFrame_BindNativeFunctions(CModule& module)
{
	Module_CheckedRVA(module, 0x144BF0, "48 89 6C 24 18 57 48 83 EC 20 48 8B FA 48 8B E9 48 39 91 18 02 00 00").GetPtr(CServerClientFrame__SetSnapshot);
	Module_CheckedRVA(module, 0x144C80, "48 89 5C 24 08 57 48 83 EC 20 8B 42 08 48 8B FA").GetPtr(CServerClientFrame__CopyFrame);
	LogFunAdr("CServerClientFrame::SetSnapshot", CServerClientFrame__SetSnapshot);
	LogFunAdr("CServerClientFrame::CopyFrame", CServerClientFrame__CopyFrame);
}
