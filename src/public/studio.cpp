//=============================================================================//
// Purpose: Native client studio sequence/activity access.
//=============================================================================//
#include "core/stdafx.h"
#include "studio.h"

static int(*CStudioHdr__GetSequenceActivity)(CStudioHdr*, int);
static int(*CStudioHdr__SelectWeightedSequence)(CStudioHdr*, int, uint8, const CUtlSymbol*, int);

int CStudioHdr::GetSequenceActivity(int iSequence)
{
	return CStudioHdr__GetSequenceActivity(this, iSequence);
}

int CStudioHdr::SelectWeightedSequence(int activity, uint8 useModifiers, const CUtlSymbol* pActivityModifiers, int iModifierCount)
{
	return CStudioHdr__SelectWeightedSequence(this, activity, useModifiers, pActivityModifiers, iModifierCount);
}

ON_DLL_LOAD_CLIENT("client.dll", VClientStudioActivityBindings, [](CModule& module)
{
	Module_CheckedRVA(module, 0x9C5F0, "48 89 5C 24 10 56 48 83 EC 20 8B F2 48 8B D9 48 85 C9").GetPtr(CStudioHdr__GetSequenceActivity);
	Module_CheckedRVA(module, 0x9B980, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57").GetPtr(CStudioHdr__SelectWeightedSequence);
	LogFunAdr("CStudioHdr::GetSequenceActivity", CStudioHdr__GetSequenceActivity);
	LogFunAdr("CStudioHdr::SelectWeightedSequence", CStudioHdr__SelectWeightedSequence);
});
