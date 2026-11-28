//=============================================================================//
//
// Purpose: Server connectionless query-rate policy.
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/sv_ipratelimit.h"
#include "security/guard.h"
#include "security/datagram_policy.h"
#include "inetchannel.h"

static constexpr const char* SEC_GUARD_QUERY_LIMIT_ACK = "query_limit_ack";
static constexpr const char* SEC_COUNT_ACK_EXEMPTED = "query_limit_ack_exempted";
static constexpr const char* SEC_COUNT_ACK_DROPPED = "query_limit_ack_dropped";
static constexpr const char* SEC_GUARD_QUERY_LIMIT_KEY = "query_limit_key";
static constexpr const char* SEC_COUNT_QUERY_LIMITED = "query_limit_refused";

DECLARE_HOOK(SV_CheckConnectionLessRateLimits, "engine.dll + 0x14CA80 : 48 89 5C 24 18 48 89 6C 24 20 41 56 48 83 EC 40 48 89 74 24 50",
	[](auto& hook, void* pUnused, const netadr_t* pFrom) -> bool
{
	const auto rateLimitWithAddressKey = [&hook, pUnused, pFrom]() -> bool
	{
		netadr_t from;
		if (Sec_GuardDisabled(SEC_GUARD_QUERY_LIMIT_KEY) || !pFrom || !Sec_NormalizeRateLimitKey(*pFrom, from))
			return hook.Original(pUnused, pFrom);
		return hook.Original(pUnused, &from);
	};

	if (g_bConnectionlessClientAck)
	{
		if (!Sec_GuardDisabled(SEC_GUARD_QUERY_LIMIT_ACK))
		{
			Sec_Count(SEC_COUNT_ACK_EXEMPTED);
			return true;
		}
		const bool bAllowed = rateLimitWithAddressKey();
		if (!bAllowed)
			Sec_Count(SEC_COUNT_ACK_DROPPED);
		return bAllowed;
	}
	const bool bAllowed = rateLimitWithAddressKey();
	if (!bAllowed)
		Sec_Count(SEC_COUNT_QUERY_LIMITED);
	return bAllowed;
});
