//=============================================================================//
//
// Purpose: client.dll string table callbacks that index fixed arrays by the
//          server-chosen entry index.
//
// MinimapMaterials stores texture ids in 256 slots, while its server-chosen
// table maximum can reach 65535. Out-of-range indices are ignored by the
// stringtable_callback guard.
// The engine guard caps table maxima at the stock server's values:
// security/message_policy.h, docs/re/untrusted_input_inventory.md 2.4.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "tier1/cvar.h"
#include "security/command_policy.h"
#include "security/guard.h"
static constexpr const char* SEC_GUARD_STRINGTABLE_CALLBACK = "stringtable_callback";

// dword_18138B568: minimap texture ids (0x400 bytes, next symbol
// client+0x138B968).
constexpr int MINIMAP_MATERIALS_MAX = 256;


//-----------------------------------------------------------------------------
// Purpose: MinimapMaterials entry changed: ignored past the 256-entry array
//-----------------------------------------------------------------------------
// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(OnMinimapMaterialsChanged, "client.dll + 0x184620 : 40 53 48 83 EC 20 49 8B C9 49 63 D8 E8 ?? ?? ?? ?? 48 8D 15",
	[](auto& hook, void* pObject, void* pTable, int nEntry, const char* pszName, const void* pUserData) -> void
{
	if ((nEntry < 0 || nEntry >= MINIMAP_MATERIALS_MAX) && !Sec_GuardDisabled(SEC_GUARD_STRINGTABLE_CALLBACK))
	{
		Sec_Refused(SEC_GUARD_STRINGTABLE_CALLBACK, "MinimapMaterials entry %d outside the %d-entry array", nEntry, MINIMAP_MATERIALS_MAX);
		return;
	}

	hook.Original(pObject, pTable, nEntry, pszName, pUserData);
});

// Prevent path traversal in resource/closecaption_%s.txt via cc_lang.
DECLARE_HOOK(Client_CCLang_Changed,
	"client.dll + 0x1E9E50 : 48 8B C4 48 81 EC 68 04 00 00 48 83 3D CE 31 A9 00 00 0F 84 0B 01 00 00",
	[](auto& hook, IConVar* pVar, const char* pOldValue, float flOldValue, ChangeUserData_t pUserData) -> void
{
	static thread_local bool s_bResetting = false;
	if (!s_bResetting && !Sec_GuardDisabled("cc_lang_path"))
	{
		ConVar* const pConVar = g_pCVar ? g_pCVar->FindVar("cc_lang") : nullptr;
		const char* const pszVal = pConVar ? pConVar->GetString() : nullptr;
		if (pszVal && !SecFile_IsSafeLangName(pszVal))
		{
			Sec_Refused("cc_lang_path", "cc_lang '%.64s' refused", pszVal);
			s_bResetting = true;
			pConVar->SetValue("");
			s_bResetting = false;
			return;
		}
	}
	hook.Original(pVar, pOldValue, flOldValue, pUserData);
}, [] { return !IsDedicated(); });

// Prevent arbitrary file write / path traversal via viewanim_save <path>.
DECLARE_HOOK(Client_ViewAnimSave_f,
	"client.dll + 0x32BDB0 : 8B 01 83 F8 02 7C 22 48 83 3D 09 7F 94 00 00 74 18 48 8D 15 30 62 4F 00",
	[](auto& hook, const CCommand& args) -> void
{
	if (args.ArgC() >= 2 && !Sec_GuardDisabled("file_write_path") && !SecFile_IsSafePlainBaseName(args.Arg(1)))
	{
		Sec_Refused("file_write_path", "viewanim_save '%.64s' refused (plain filename required)", args.Arg(1));
		return;
	}
	hook.Original(args);
}, [] { return !IsDedicated(); });

