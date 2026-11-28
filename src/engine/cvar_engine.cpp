//=============================================================================//
//
// Purpose: Guards that keep command text out of archived convar values.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/convar.h"
#include "tier1/cvar.h"
#include "security/command_policy.h"
#include "security/guard.h"
#include "engine/cvar_engine.h"
#include "tier1/utlbuffer.h"

static constexpr const char* SEC_CON_LOGFILE_PATH = "con_logfile_path";

//-----------------------------------------------------------------------------
// Purpose: restricts con_logfile to plain .log filenames (prevents writing
//          cfg/autoexec.cfg or traversing directories)
//-----------------------------------------------------------------------------
DECLARE_HOOK(ConLogfile_Changed,
	"engine.dll + 0xC6C90 : 40 53 48 83 EC 20 48 8B 01 FF 50 20 48 8B 0D A5 49 23 02 48 8D 1D 1E 7A",
	[](auto& hook, IConVar* pVar, const char* pOldValue, float flOldValue, ChangeUserData_t pUserData) -> void
{
	static thread_local bool s_bResetting = false;
	if (!s_bResetting && !Sec_GuardDisabled(SEC_CON_LOGFILE_PATH))
	{
		ConVar* const pConVar = g_pCVar ? g_pCVar->FindVar("con_logfile") : nullptr;
		const char* const pszVal = pConVar ? pConVar->GetString() : nullptr;
		if (pszVal && pszVal[0] && !SecFile_IsSafeExtensionFileName(pszVal, ".log"))
		{
			Sec_Refused(SEC_CON_LOGFILE_PATH, "con_logfile '%.64s' refused (plain .log filename required)", pszVal);
			s_bResetting = true;
			pConVar->SetValue("");
			s_bResetting = false;
			return;
		}
	}

	hook.Original(pVar, pOldValue, flOldValue, pUserData);
});

static constexpr const char* SEC_CONFIG_WRITE = "config_write_value";
static constexpr const char* SEC_REPLICATED = "replicated_value";
static constexpr const char* SEC_AUTH_TOKEN = "auth_token_value";

static constexpr const char* AUTH_TOKEN_CONVAR = "delta_persistent_master_auth_token";

//-----------------------------------------------------------------------------
// Purpose: true when a replicated value from the server may be applied
//-----------------------------------------------------------------------------
bool SecConVar_AcceptReplicated(const char* const pszName, const char* const pszValue)
{
	if (Sec_GuardDisabled(SEC_REPLICATED) || SecConVar_IsSafeValue(pszValue))
		return true;

	Sec_Refused(SEC_REPLICATED, "%s = '%.64s'", pszName, pszValue);
	return false;
}

//-----------------------------------------------------------------------------
// Purpose: change callback of the master auth token: an unsafe value is
//          replaced by the previous one
//-----------------------------------------------------------------------------
static void SecConVar_AuthTokenChanged(IConVar* pIConVar, const char* pszOldValue, float /*flOldValue*/, ChangeUserData_t /*pUserData*/)
{
	ConVar* const pConVar = static_cast<ConVar*>(pIConVar);

	if (Sec_GuardDisabled(SEC_AUTH_TOKEN) || SecConVar_IsSafeValue(pConVar->GetString()))
		return;

	Sec_Refused(SEC_AUTH_TOKEN, "%s value with '\"', ';' or a line break", AUTH_TOKEN_CONVAR);
	pConVar->SetValue(SecConVar_IsSafeValue(pszOldValue) ? pszOldValue : pConVar->GetDefault());
}

//-----------------------------------------------------------------------------
// Purpose: installs the token guard when its convar registers
//-----------------------------------------------------------------------------
void SecConVar_OnRegistered(ConCommandBase* const pCommandBase)
{
	if (pCommandBase->IsCommand() || strcmp(pCommandBase->GetName(), AUTH_TOKEN_CONVAR) != 0)
		return;

	ConVar* const pConVar = static_cast<ConVar*>(pCommandBase);

	if (!pConVar->HasChangeCallback(&SecConVar_AuthTokenChanged, nullptr))
		pConVar->InstallChangeCallback(&SecConVar_AuthTokenChanged, nullptr, false);
}

//-----------------------------------------------------------------------------
// Purpose: resets every convar the writer would write with an unsafe value,
//          then writes the config
//-----------------------------------------------------------------------------
DECLARE_HOOK(Host_WriteConfigConVars, "engine.dll + 0x16E8A0 : 44 89 44 24 18 48 89 54 24 10 48 89 4C 24 08 55 53 56 57",
	[](auto& hook, void* const pUnused, CUtlBuffer* const pBuffer, const unsigned int nFlag) -> void
{
	if (!Sec_GuardDisabled(SEC_CONFIG_WRITE))
	{
		ICvar::Iterator iter(g_pCVar);
		for (iter.SetFirst(); iter.IsValid(); iter.Next())
		{
			ConCommandBase* const pBase = const_cast<ConCommandBase*>(iter.Get());

			if (pBase->IsCommand() || !pBase->IsFlagSet(static_cast<int>(nFlag)))
				continue;

			ConVar* const pConVar = static_cast<ConVar*>(pBase);

			if (SecConVar_IsSafeValue(pConVar->GetString()))
				continue;

			Sec_Refused(SEC_CONFIG_WRITE, "%s = '%.64s' reset to its default", pConVar->GetName(), pConVar->GetString());
			pConVar->SetValue(SecConVar_IsSafeValue(pConVar->GetDefault()) ? pConVar->GetDefault() : "");
		}
	}

	hook.Original(pUnused, pBuffer, nFlag);
});
