//=============================================================================//
//
// Purpose: Player precaching.
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/staticclasssystem.h"
#include "game/server/hl2/hl2_player.h"
#include "public/networkstringtabledefs.h"



constexpr int STRINGTABLE_NO_USER_DATA_LENGTH = -1;

// First person arm models and the pilot body models the game's scripts and
// loadouts use. The class records below only cover what the set files name;
// these must be available before a player's model is first set.
static const char* const s_PlayerModels[] =
{
	"models/weapons/arms/atlaspov.mdl",
	"models/weapons/arms/atlaspov_cockpit2.mdl",
	"models/weapons/arms/human_pov_cockpit.mdl",
	"models/weapons/arms/ogrepov.mdl",
	"models/weapons/arms/ogrepov_cockpit.mdl",
	"models/weapons/arms/petepov_workspace.mdl",
	"models/weapons/arms/pov_imc_pilot_male_br.mdl",
	"models/weapons/arms/pov_imc_pilot_male_cq.mdl",
	"models/weapons/arms/pov_imc_pilot_male_dm.mdl",
	"models/weapons/arms/pov_imc_spectre.mdl",
	"models/weapons/arms/pov_male_anims.mdl",
	"models/weapons/arms/pov_mcor_pilot_male_br.mdl",
	"models/weapons/arms/pov_mcor_pilot_male_cq.mdl",
	"models/weapons/arms/pov_mcor_pilot_male_dm.mdl",
	"models/weapons/arms/pov_mcor_spectre_assault.mdl",
	"models/weapons/arms/pov_pete_core.mdl",
	"models/weapons/arms/pov_pilot_female_br.mdl",
	"models/weapons/arms/pov_pilot_female_cq.mdl",
	"models/weapons/arms/pov_pilot_female_dm.mdl",
	"models/weapons/arms/stryderpov.mdl",
	"models/weapons/arms/stryderpov_cockpit.mdl",

	"models/Humans/mcor_pilot/male_br/mcor_pilot_male_br.mdl",
	"models/Humans/imc_pilot/male_br/imc_pilot_male_br.mdl",
	"models/Humans/mcor_pilot/male_cq/mcor_pilot_male_cq.mdl",
	"models/humans/imc_pilot/male_cq/imc_pilot_male_cq.mdl",
	"models/Humans/mcor_pilot/male_dm/mcor_pilot_male_dm.mdl",
	"models/humans/imc_pilot/male_dm/imc_pilot_male_dm.mdl",
	"models/humans/pilot/female_br/pilot_female_br.mdl",
	"models/humans/pilot/female_cq/pilot_female_cq.mdl",
	"models/humans/pilot/female_dm/pilot_female_dm.mdl",
};

//-----------------------------------------------------------------------------
// Purpose: precaches a class model if the set file named one
//-----------------------------------------------------------------------------
static void PrecacheClassModel(const EngineStdString_t& model)
{
	if (!model.IsEmpty())
		CBaseEntity::PrecacheModel(model.String());
}

//-----------------------------------------------------------------------------
// Purpose: replaces the game's function, which precaches the body, arms and
//          cockpit model of every player class. This one also precaches the
//          militia variants and the fixed model list above.
//-----------------------------------------------------------------------------
void CHL2_Player::Precache(CHL2_Player* const thisptr)
{
	if (!*g_pbPrecacheAllowed)
		return;

	thisptr->CBasePlayer::Precache();

	INetworkStringTable* const pEffectDispatch = static_cast<INetworkStringTable*>(*g_ppStringTableEffectDispatch);

	for (const char* const pszEffect : { "waterripple", "watersplash" })
	{
		pEffectDispatch->AddString(true, pszEffect, STRINGTABLE_NO_USER_DATA_LENGTH, nullptr);
	}

	for (const char* const pszModel : s_PlayerModels)
		CBaseEntity::PrecacheModel(pszModel);

	IStaticClassSystem* const pClassSystem = *g_ppServerStaticClassSystem;

	for (size_t i = 0; i < STATIC_CLASS_RECORD_COUNT; i++)
	{
		CStaticClassRecord* const pRecord = pClassSystem->GetClassRecord(static_cast<int>(i));
		const DeltaClassModels_t& deltaModels = StaticClassSystem_GetDeltaModels(i);

		PrecacheClassModel(pRecord->m_BodyModel.m_Name);
		PrecacheClassModel(deltaModels.m_BodyModelMilitia.m_Name);
		PrecacheClassModel(pRecord->m_ArmsModel.m_Name);
		PrecacheClassModel(deltaModels.m_ArmsModelMilitia.m_Name);
		PrecacheClassModel(pRecord->m_CockpitModel);
	}
}

ON_DLL_LOAD("server_local.dll", VHL2_Player, [](CModule&)
{
	g_pbPrecacheAllowed = g_ServerDll.Offset(0xC318A6).RCast<const bool*>();
	g_ppStringTableEffectDispatch = g_ServerDll.Offset(0xC310C8).RCast<void**>();
	g_ppServerStaticClassSystem = g_ServerDll.Offset(0xC31000).RCast<IStaticClassSystem**>();
	LogVarAdr("g_pbPrecacheAllowed", g_pbPrecacheAllowed);
	LogVarAdr("g_ppStringTableEffectDispatch", g_ppStringTableEffectDispatch);
	LogVarAdr("g_ppServerStaticClassSystem", g_ppServerStaticClassSystem);
});

DECLARE_HOOK(VHL2_PlayerPrecache, "server_local.dll + 0x41E070 : 48 83 EC 38 80 3D 2B 38 81 00 00 0F 84 FE 00 00 00", &CHL2_Player__Precache, static_cast<void(*)(CHL2_Player*)>(&CHL2_Player::Precache));
