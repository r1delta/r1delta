//=============================================================================//
//
// Purpose: Native user-command decoding boundary, shared game ownership.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/bitbuf.h"
#include "security/guard.h"
#include "security/message_policy.h"
class CUserCmd;
static constexpr const char* SEC_USERCMD_CLAMP = "usercmd_clamp";

DECLARE_HOOK(ReadUsercmd, "server_local.dll + 0x2576F0 : 48 89 5C 24 18 48 89 54 24 10 55 56 57 41 54 41 55 41 56 41 57",
	[](auto& hook, bf_read* pBuffer, CUserCmd* pMove, const CUserCmd* pFrom) -> int
{
	const int nSeed = hook.Original(pBuffer, pMove, pFrom);
	if (!Sec_GuardDisabled(SEC_USERCMD_CLAMP))
	{
		uint8* const pCommandBytes = reinterpret_cast<uint8*>(pMove);
		const int nChanged = SecUsercmd_Clamp(pCommandBytes);
		if (nChanged)
		{
			int nCommandNumber;
			memcpy(&nCommandNumber, pCommandBytes, sizeof(nCommandNumber));
			Sec_Refused(SEC_USERCMD_CLAMP, "usercmd %d: %d malformed fields clamped", nCommandNumber, nChanged);
		}
	}
	return nSeed;
});
