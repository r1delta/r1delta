//=============================================================================//
//
// Purpose: Processor information the game's tier0 module reports.
//
//=============================================================================//
#include "tier0/cpu.h"

// The game's tier0 hands out 31 thread ids and raises a fatal error for the
// 32nd thread created through it. The game sizes its thread pools from the
// logical processor count: min(N, 20) I/O threads, up to 5 workers, up to 3
// compute threads, and 3 fixed threads. At N >= 20 that is all 31 ids. Sixteen
// leaves four ids for threads created later (UI helpers, mods).
constexpr uint8 CPU_MAX_LOGICAL_PROCESSORS = 16;

//-----------------------------------------------------------------------------
// Purpose: clamps the cached logical processor count of the game's tier0
//-----------------------------------------------------------------------------
void CPU_LimitLogicalProcessors()
{
	CPUInformation* (*const v_GetCPUInformation)() =
		g_Tier0Dll.GetExportedSymbol("GetCPUInformation").RCast<CPUInformation* (*)()>();

	if (!v_GetCPUInformation)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "%s does not export 'GetCPUInformation'\n", g_Tier0Dll.GetModuleName().c_str());
	}

	// The structure is filled on the first call and cached in tier0's data,
	// so a write here is what every later caller reads.
	CPUInformation* const pInfo = v_GetCPUInformation();

	if (pInfo->m_Size != sizeof(CPUInformation))
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "The processor information of %s has size %d, expected %zu\n",
			g_Tier0Dll.GetModuleName().c_str(), pInfo->m_Size, sizeof(CPUInformation));
	}

	if (pInfo->m_nLogicalProcessors > CPU_MAX_LOGICAL_PROCESSORS)
	{
		DevMsg(eDLL_T::COMMON, "Limiting the logical processor count seen by the game from %u to %u\n",
			pInfo->m_nLogicalProcessors, CPU_MAX_LOGICAL_PROCESSORS);

		pInfo->m_nLogicalProcessors = CPU_MAX_LOGICAL_PROCESSORS;
	}
}
