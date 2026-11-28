//=============================================================================//
//
// Purpose: Script functions of the client VM.
//
//=============================================================================//
#include "core/stdafx.h"
#include "vscript/vscript.h"
#include "game/client/damagenumbers.h"
#include "game/client/vscript_ui.h"
#include "game/shared/ffa_targeting.h"
#include "game/shared/vscript_shared_util.h"
#include "security/message_policy.h"
#include "security/guard.h"
//-----------------------------------------------------------------------------
// Purpose: AddDamageNumber(float damage, float x, float y, float z,
//          bool isCritical, bool isKillShot, int sourceID)
//-----------------------------------------------------------------------------
static SQInteger ClientScript_AddDamageNumber(HSQUIRRELVM v)
{
	double flNow;

	if (!DamageNumbers_PrepareHit(flNow))
		return 0;

	SQFloat flDamage = 0.0f;
	SQFloat vecPos[3] = {};
	SQBool bCritical = 0;
	SQBool bKillShot = 0;
	SQInteger nSourceID = -1;

	if (SQ_FAILED(sq_getfloat(v, 2, &flDamage)))
		return sq_throwerror(v, "Invalid argument 1: expected float damage");

	if (SQ_FAILED(sq_getfloat(v, 3, &vecPos[0])) ||
		SQ_FAILED(sq_getfloat(v, 4, &vecPos[1])) ||
		SQ_FAILED(sq_getfloat(v, 5, &vecPos[2])))
		return sq_throwerror(v, "Invalid argument 2,3,4: expected vector position");

	if (SQ_FAILED(sq_getbool(v, 6, &bCritical)))
		return sq_throwerror(v, "Invalid argument 5: expected bool isCritical");

	if (SQ_FAILED(sq_getbool(v, 7, &bKillShot)))
		return sq_throwerror(v, "Invalid argument 6: expected bool isKillShot");

	sq_getinteger(v, 8, &nSourceID);

	DamageNumbers_Add(flDamage, vecPos, bCritical != 0, bKillShot != 0, nSourceID, flNow);
	return 0;
}

static void DamageNumbers_RegisterNatives(CSquirrelVM* const s)
{
	DEFINE_CLIENT_SCRIPTFUNC_NAMED(s, AddDamageNumber, "Adds a floating damage number to the HUD.", "void",
		"( float damage, float x, float y, float z, bool isCritical, bool isKillShot, int sourceID )", ".ffffbbi", 8);
}

//-----------------------------------------------------------------------------
// Purpose: turns the client's FFA rules on or off
// Input  : enabled
//-----------------------------------------------------------------------------
static SQInteger ClientScript_R1Delta_SetFFABased(HSQUIRRELVM v)
{
	SQBool bEnabled = SQFalse;

	if (SQ_FAILED(sq_getbool(v, 2, &bEnabled)))
		return sq_throwerror(v, "FFA state must be a boolean");

	FFA_SetClientFfaBased(bEnabled != SQFalse);
	return 0;
}

//-----------------------------------------------------------------------------
// Purpose: a new client VM is a new level: FFA starts off until its scripts
//          turn it on
//-----------------------------------------------------------------------------
static void FfaTargeting_RegisterClientFunctions(CSquirrelVM* const s)
{
	FFA_SetClientFfaBased(false);

	DEFINE_CLIENT_SCRIPTFUNC_NAMED(s, R1Delta_SetFFABased, "Turns the FFA targeting rules of the client on or off", "void", "bool enabled", ".b", 2);
}

constexpr const char* CLIENT_PLAYER_SCRIPT_CLASS = "C_BasePlayer";

// C_BasePlayer fields behind the RecvProps of DT_BasePlayer (RecvTable setup
// at client.dll 0x101200) that carry them.
constexpr ptrdiff_t CLIENT_PLAYER_RANK_OFFSET = 0x2EC4;            // "m_iBonusProgress"
constexpr ptrdiff_t CLIENT_PLAYER_BURN_CARD_INDEX_OFFSET = 0x2D24; // "m_ladderSurfaceProps"

static SQInteger Client_ReadPlayerInt(HSQUIRRELVM v, const ptrdiff_t nOffset)
{
	const uint8* const pPlayer = static_cast<const uint8*>(Script_GetNativeInstance(v, 1, CLIENT_PLAYER_SCRIPT_CLASS));

	if (!pPlayer)
		return sq_throwerror(v, "player is null");

	sq_pushinteger(v, *reinterpret_cast<const int*>(pPlayer + nOffset));
	return 1;
}

//-----------------------------------------------------------------------------
// Purpose: C_BasePlayer.GetRank(): the rank the server set with SetRank
//-----------------------------------------------------------------------------
static SQInteger C_BasePlayer_GetRank(HSQUIRRELVM v)
{
	return Client_ReadPlayerInt(v, CLIENT_PLAYER_RANK_OFFSET);
}

//-----------------------------------------------------------------------------
// Purpose: C_BasePlayer.GetActiveBurnCardIndex(): the raw networked index;
//          content wraps it and subtracts one, as for the server native
//-----------------------------------------------------------------------------
static SQInteger C_BasePlayer_GetActiveBurnCardIndex(HSQUIRRELVM v)
{
	return Client_ReadPlayerInt(v, CLIENT_PLAYER_BURN_CARD_INDEX_OFFSET);
}

//-----------------------------------------------------------------------------
// Purpose: adds the methods to the client VM's C_BasePlayer class before
//          the client scripts extend it
//-----------------------------------------------------------------------------
static void PlayerProgression_RegisterClientFunctions(CSquirrelVM* const s)
{
	HSQUIRRELVM v = s->GetVM();

	if (!Script_AddClassMethod(v, CLIENT_PLAYER_SCRIPT_CLASS, "GetRank", &C_BasePlayer_GetRank, "x", 1) ||
		!Script_AddClassMethod(v, CLIENT_PLAYER_SCRIPT_CLASS, "GetActiveBurnCardIndex", &C_BasePlayer_GetActiveBurnCardIndex, "x", 1))
	{
		Error(eDLL_T::CLIENT, SDK_FATAL_EXIT_CODE, "The client VM has no class %s to add player progression methods to\n", CLIENT_PLAYER_SCRIPT_CLASS);
	}
}

//-----------------------------------------------------------------------------
// Purpose: training progress queries and mutators for the CLIENT VM
//-----------------------------------------------------------------------------
static SQInteger ClientScript_GetTrainingHasEverBeenStarted(HSQUIRRELVM v)
{
	if (!Script_GetNativeInstance(v, 2, CLIENT_PLAYER_SCRIPT_CLASS))
		return sq_throwerror(v, "Invalid parameter - player expected.");

	sq_pushbool(v, Training_GetHasEverBeenStarted() ? SQTrue : SQFalse);
	return 1;
}

static SQInteger ClientScript_SetTrainingHasEverBeenStarted(HSQUIRRELVM /*v*/)
{
	Training_SetHasEverBeenStarted();
	return 0;
}

static SQInteger ClientScript_GetTrainingHasEverFinished(HSQUIRRELVM v)
{
	sq_pushbool(v, Training_GetHasEverFinished() ? SQTrue : SQFalse);
	return 1;
}

static SQInteger ClientScript_SetTrainingHasEverFinished(HSQUIRRELVM /*v*/)
{
	Training_SetHasEverFinished();
	return 0;
}

static SQInteger ClientScript_GetPlayerTrainingResumeChoice(HSQUIRRELVM v)
{
	if (!Script_GetNativeInstance(v, 2, CLIENT_PLAYER_SCRIPT_CLASS))
		return sq_throwerror(v, "Invalid parameter - player expected.");

	sq_pushinteger(v, Training_GetResumeChoice());
	return 1;
}

static SQInteger ClientScript_SetPlayerTrainingResumeChoice(HSQUIRRELVM v)
{
	SQInteger nResumeChoice = -1;

	if (SQ_FAILED(sq_getinteger(v, 2, &nResumeChoice)))
		return sq_throwerror(v, "resumeChoice must be an integer");

	Training_SetResumeChoice(static_cast<int>(nResumeChoice));
	return 0;
}

static void TrainingScript_RegisterClientFunctions(CSquirrelVM* const s)
{
	DEFINE_CLIENT_SCRIPTFUNC_NAMED(s, GetTrainingHasEverBeenStarted, "Returns true if the convar has been set.", "bool", "entity player", ".x", 2);
	DEFINE_CLIENT_SCRIPTFUNC_NAMED(s, SetTrainingHasEverBeenStarted, "Sets the convar true.", "void", "", ".", 1);
	DEFINE_CLIENT_SCRIPTFUNC_NAMED(s, GetTrainingHasEverFinished, "Returns true if the convar has been set.", "bool", "", ".", 1);
	DEFINE_CLIENT_SCRIPTFUNC_NAMED(s, SetTrainingHasEverFinished, "Sets the convar true.", "void", "", ".", 1);
	DEFINE_CLIENT_SCRIPTFUNC_NAMED(s, GetPlayerTrainingResumeChoice, "Get the specified player's 'training_resumeChoice' convar setting.", "int", "entity player", ".x", 2);
	DEFINE_CLIENT_SCRIPTFUNC_NAMED(s, SetPlayerTrainingResumeChoice, "Set the local player's 'training_resumeChoice' convar setting.", "void", "int resumeChoice", ".i", 2);
}

ON_DLL_LOAD_CLIENT("client.dll", VDamageNumbersScriptPatches, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::CLIENT, &DamageNumbers_RegisterNatives);
});

ON_DLL_LOAD_CLIENT("client.dll", VFfaTargetingClientScriptPatches, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::CLIENT, &FfaTargeting_RegisterClientFunctions);
});

ON_DLL_LOAD_CLIENT("client.dll", VPlayerProgressionClientPatches, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::CLIENT, &PlayerProgression_RegisterClientFunctions);
});

ON_DLL_LOAD_CLIENT("client.dll", VTrainingClientScriptPatches, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::CLIENT, &TrainingScript_RegisterClientFunctions);
});

static constexpr const char* SEC_GETENTBYINDEX = "getentbyindex";
DECLARE_HOOK(ScriptGetEntByIndex, "client.dll + 0x1B3960 : 48 83 EC 28 83 F9 FE 7F 1C B8 FE 0F 00 00",
	[](auto& hook, int nIndex) -> void*
{
	if (nIndex != -1 && !SecEnt_IsListIndex(nIndex) && !Sec_GuardDisabled(SEC_GETENTBYINDEX))
	{
		Sec_Refused(SEC_GETENTBYINDEX, "entity index %d outside the entity list", nIndex);
		return nullptr;
	}
	return hook.Original(nIndex);
});
