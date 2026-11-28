#include "core/stdafx.h"
#include "game/server/team.h"

static float(*CTeam__GetAverageSample)(CTeam* thisptr);
static void(*CTeam__AppendPlayerRecords)(CTeam* thisptr, uint8* pRecord);
float CTeam::GetAverageSample()
{
	return CTeam__GetAverageSample(this);
}

void CTeam::AppendPlayerRecords(uint8* pRecord)
{
	CTeam__AppendPlayerRecords(this, pRecord);
}

ON_DLL_LOAD("server_local.dll", VServerTeamBindings, [](CModule&)
{
		// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
		Module_CheckedRVA(g_ServerDll, 0x21C780, "4C 8B 89 18 0B 00 00 48 8B D1 4D 85 C9 75 04").GetPtr(CTeam__GetAverageSample);
		// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
		Module_CheckedRVA(g_ServerDll, 0x21C800, "40 55 57 41 54 41 57 48 83 EC 38 48 8B FA 4C 8B F9 FF 15 F1 CA 56 00").GetPtr(CTeam__AppendPlayerRecords);
		LogFunAdr("CTeam::GetAverageSample", CTeam__GetAverageSample);
		LogFunAdr("CTeam::AppendPlayerRecords", CTeam__AppendPlayerRecords);
});
