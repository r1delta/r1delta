//=============================================================================//
//
// Purpose: ImpactEffectTableNames record loads use a fixed native array.
//
// ImpactEffectTableNames rebuilds 11156-byte records in a 128-record array,
// but the stock server creates 256 entries. Out-of-range indices are ignored
// by the stringtable_callback guard. The engine guard caps table maxima at
// the stock server's values: security/message_policy.h,
// docs/re/untrusted_input_inventory.md 2.4.
//
//=============================================================================//
#include "core/stdafx.h"
#include "security/guard.h"
static constexpr const char* SEC_GUARD_STRINGTABLE_CALLBACK = "stringtable_callback";

// Impact effect table records (11156 bytes each, name at client+0x14880B8 +
// 11156 * index; the reparse loop client+0x1C1C90 walks 128).
constexpr int IMPACT_EFFECT_TABLES_MAX = 128;
//-----------------------------------------------------------------------------
// Purpose: impact effect table record load: ignored past the 128 records
//-----------------------------------------------------------------------------
// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(ImpactEffectTable_Load, "client.dll + 0x1C1C20 : 40 53 48 63 D9 4C 8B DA 48 69 C3 94 2B 00 00 48 8D 0D",
	[](auto& hook, int nIndex, const char* pszName) -> void*
{
	if ((nIndex < 0 || nIndex >= IMPACT_EFFECT_TABLES_MAX) && !Sec_GuardDisabled(SEC_GUARD_STRINGTABLE_CALLBACK))
	{
		Sec_Refused(SEC_GUARD_STRINGTABLE_CALLBACK, "impact effect table %d ('%s') outside the %d records", nIndex, pszName ? pszName : "", IMPACT_EFFECT_TABLES_MAX);
		return nullptr;
	}

	return hook.Original(nIndex, pszName);
});
