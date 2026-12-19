//=============================================================================//
//
// Purpose: DLC map ownership: detection from disk, the userinfo convars, the
//          server's rotation mask, the connect and map change checks and
//          delta_dlc_players. Native engine owners perform the connect,
//          server-info, host-frame and map-transition gates.
//          Behaviour and addresses: docs/re/server_features.md.
//
// Origin: R1Delta shared/dlc_ownership.cpp (final state).
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "launcher/launcher.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "engine/modelloader.h"
#include "engine/common.h"
#include "engine/server/sv_server.h"
#include "filesystem/titanfall2_install.h"
#include "materialsystem/cmaterialsystem.h"
#include "game/shared/dlc_ownership.h"
#include "game/shared/dlc_ownership_logic.h"

constexpr char SERVER_GROUPS_CONVAR[] = "serverDLCMapGroups";

// A repaired install is noticed when a map is refused, but not more often than this.
constexpr uint64 DLC_REPAIR_RECHECK_MS = 1000;

// serverDLCMapGroups is looked at this often on the host frame.
constexpr uint64 DLC_FRAME_INTERVAL_MS = 250;

// Userinfo of a stock-engine client: dlc1..3_enabled exist, 4 and 5 are the SDK's.
static ConVar dlc4_enabled("dlc4_enabled", "0", FCVAR_USERINFO | FCVAR_RELEASE,
	"Whether this machine owns DLC map group 4. Recomputed from the installed files at startup and before connecting.");
static ConVar dlc5_enabled("dlc5_enabled", "0", FCVAR_USERINFO | FCVAR_RELEASE,
	"Whether this machine owns DLC map group 5 (Titanfall 2 maps). Recomputed from the installed files at startup and before connecting.");

static ConVar dlc1_override("dlc1_override", "1", FCVAR_GAMEDLL | FCVAR_RELEASE,
	"Server hoster: treat every player as owning DLC group 1 for map rotation. Players without it are kicked when a map of the group starts.");
static ConVar dlc2_override("dlc2_override", "1", FCVAR_GAMEDLL | FCVAR_RELEASE,
	"Server hoster: treat every player as owning DLC group 2 for map rotation. Players without it are kicked when a map of the group starts.");
static ConVar dlc3_override("dlc3_override", "1", FCVAR_GAMEDLL | FCVAR_RELEASE,
	"Server hoster: treat every player as owning DLC group 3 for map rotation. Players without it are kicked when a map of the group starts.");
static ConVar dlc4_override("dlc4_override", "0", FCVAR_GAMEDLL | FCVAR_RELEASE,
	"Server hoster: treat every player as owning DLC group 4 for map rotation. Players without it are kicked when a map of the group starts.");
static ConVar dlc5_override("dlc5_override", "0", FCVAR_GAMEDLL | FCVAR_RELEASE,
	"Server hoster: treat every player as owning DLC group 5 for map rotation. Players without it are kicked when a map of the group starts.");

static ConVar delta_dlc_deny("delta_dlc_deny", "", FCVAR_RELEASE,
	"Test aid: groups this machine reports as not owned, e.g. \"3\" or \"3 5\" (ownership is recomputed when it changes).");

// Why the Titanfall 2 maps are unavailable here; empty when they are available.
// CORE's map picker (ui/menu_map_select.nut) reads this name.
static ConVar r1delta_titanfall2_status("r1delta_titanfall2_status", "", FCVAR_DONTRECORD,
	"Why the Titanfall 2 maps are not available on this machine (empty when they are). Set by the game, shown in the map picker.");

static ConVar* s_pEnabled[DLC_GROUP_COUNT + 1] = {};
static ConVar* s_pOverride[DLC_GROUP_COUNT + 1] = {};
static ConVar* s_pServerGroups = nullptr;

static std::atomic<uint32> s_nLocalMask{ DLC_BASE_BIT };
static std::atomic<uint64> s_nLastRefreshMs{ 0 };
static std::atomic<bool> s_bRefreshed{ false };
static std::atomic<uint32> s_nPublishedRotation{ 0xFFFFFFFFu };

//-----------------------------------------------------------------------------
// Purpose: size of the file itself, -1 when it does not exist. An open handle
//          reports the real size: the directory entry of a large hard linked
//          file (the 12.5 GB delta_common pack) can read 0.
//-----------------------------------------------------------------------------
static int64 Dlc_StatSize(const std::filesystem::path& path)
{
	HANDLE hFile = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

	if (hFile == INVALID_HANDLE_VALUE)
		return -1;

	LARGE_INTEGER size{};
	const BOOL bSize = GetFileSizeEx(hFile, &size);
	BY_HANDLE_FILE_INFORMATION info{};
	const bool bDirectory = GetFileInformationByHandle(hFile, &info) && (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
	CloseHandle(hFile);

	return bSize && !bDirectory ? static_cast<int64>(size.QuadPart) : -1;
}

static int64 Dlc_StatContentFile(const std::string& svRelativePath)
{
	return Dlc_StatSize(std::filesystem::path(Launcher_GetContentDir()) / svRelativePath);
}

static bool Dlc_IsGroup5Map(const char* pszMap)
{
	return CModelLoader::IsTitanfall2Map(pszMap);
}

static uint32 Dlc_OverrideMask()
{
	uint32 nMask = 0;

	for (int nGroup = 1; nGroup <= DLC_GROUP_COUNT; nGroup++)
	{
		const ConVar* const pVar = s_pOverride[nGroup];

		if (pVar && pVar->GetInt() > 0)
			nMask |= DlcLogic_GroupBit(nGroup);
	}

	return nMask;
}

static bool Dlc_ServerActive()
{
	return g_pServer && g_pServer->GetState() >= ss_active;
}

static const char* Dlc_CurrentServerMap()
{
	if (!Dlc_ServerActive())
		return nullptr;

	const char* const map = g_pServer->GetMapName();
	return map && map[0] ? map : nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: the connected human players of the running server
//-----------------------------------------------------------------------------
struct DlcPlayer_t
{
	int m_nSlot;
	IClient* m_pClient;
	uint32 m_nMask;
};

static int Dlc_EnumeratePlayers(DlcPlayer_t* pOut, const int nCapacity)
{
	int nCount = 0;

	if (!Dlc_ServerActive())
		return 0;

	const int nSlots = Min(SV_GetClientCount(), MAX_CLIENTS_SDK);

	for (int i = 0; i < nSlots && nCount < nCapacity; i++)
	{
		IClient* const pClient = SV_GetClient(i);

		if (!pClient || !pClient->IsConnected() || pClient->IsFakeClient())
			continue;

		const uint32 nMask = DlcLogic_MaskFromUserInfo([pClient](const char* pszName)
		{
			return pClient->GetUserSetting(pszName);
		});

		pOut[nCount++] = { i, pClient, nMask };
	}

	return nCount;
}

//-----------------------------------------------------------------------------
// Purpose: this machine's ownership from the files on disk
//-----------------------------------------------------------------------------
void Dlc_RefreshLocalPresence(const char* pszWhy)
{
	std::string svRoot;
	std::string svProblem;
	const bool bGroup5 = R2Install_GetStatus(svRoot, svProblem);

	DlcPresence_t presence;

	if (IsDedicated())
	{
		// The dedicated server loads its maps through its own engine and content (it refuses a map it
		// cannot load), so groups 1-4 are its own; group 5 is the Titanfall 2 install the provider reads.
		for (int nGroup = 1; nGroup <= DLC_PACK_GROUP_COUNT; nGroup++)
			presence.m_bHave[nGroup] = true;

		presence.m_bHave[DLC_GROUP_TITANFALL2] = bGroup5;
	}
	else
	{
		presence = DlcLogic_DetectPresence(Dlc_StatContentFile, false, bGroup5);
	}

	const uint32 nDeny = DlcLogic_MaskFromGroupList(delta_dlc_deny.GetString());

	for (int nGroup = 1; nGroup <= DLC_GROUP_COUNT; nGroup++)
	{
		if (nDeny & DlcLogic_GroupBit(nGroup))
			presence.m_bHave[nGroup] = false;
	}

	s_nLocalMask = presence.Mask();
	s_nLastRefreshMs = GetTickCount64();
	s_bRefreshed = true;

	for (int nGroup = 1; nGroup <= DLC_GROUP_COUNT; nGroup++)
	{
		if (s_pEnabled[nGroup])
			s_pEnabled[nGroup]->SetValue(presence.m_bHave[nGroup] ? "1" : "0");
	}

	r1delta_titanfall2_status.SetValue(bGroup5 ? "" : svProblem.c_str());

	Msg(eDLL_T::COMMON, "R1Delta DLC: ownership (%s) dlc1=%d dlc2=%d dlc3=%d dlc4=%d dlc5=%d mask=0x%X%s%s\n",
		pszWhy ? pszWhy : "refresh", presence.m_bHave[1], presence.m_bHave[2], presence.m_bHave[3],
		presence.m_bHave[4], presence.m_bHave[5], presence.Mask(),
		bGroup5 ? "" : " (dlc5: ", bGroup5 ? "" : (svProblem + ")").c_str());
}

uint32 Dlc_LocalMask()
{
	if (!s_bRefreshed)
		Dlc_RefreshLocalPresence("first use");

	return s_nLocalMask;
}

int Dlc_GroupForMap(const char* pszMap)
{
	return DlcLogic_GroupForMap(pszMap ? pszMap : "", Dlc_IsGroup5Map);
}

//-----------------------------------------------------------------------------
// Purpose: whether this machine may load the map; the reason when it may not
//-----------------------------------------------------------------------------
bool Dlc_LocalMayLoadMap(const char* pszMap, std::string& svReason)
{
	const int nGroup = Dlc_GroupForMap(pszMap);

	if (nGroup == 0)
		return true;

	uint32 nMask = Dlc_LocalMask();

	if (DlcLogic_LacksGroup(nMask, nGroup) && GetTickCount64() - s_nLastRefreshMs > DLC_REPAIR_RECHECK_MS)
	{
		// The player may have repaired the install since the last look; do not make them restart for it.
		Dlc_RefreshLocalPresence("map load");
		nMask = s_nLocalMask;
	}

	const std::string svMap(DlcLogic_NormalizeMapName(pszMap));

	if (DlcLogic_LacksGroup(nMask, nGroup))
	{
		svReason = DlcLogic_MissingGroupMessage(nGroup);

		if (nGroup == DLC_GROUP_TITANFALL2)
		{
			// The player's own machine: say what is wrong with it, not only that the DLC is missing.
			std::string svRoot;
			std::string svProblem;
			R2Install_GetStatus(svRoot, svProblem);
			svReason = "The map " + svMap + " is a Titanfall 2 map and needs a Titanfall 2 install on this PC. "
				+ (svProblem.empty() ? std::string("Verify that Titanfall 2 is installed correctly, then restart the game.") : svProblem);
		}

		return false;
	}

	if (nGroup != DLC_GROUP_TITANFALL2)
		return true;

	// Group 5 is owned for any valid Titanfall 2 install, but a player may have removed single maps (their
	// VPKs and rpaks): the loader would then wait on files that are not there.
	std::string svMissing;

	if (!R2Install_IsMapInstalled(svMap, svMissing))
	{
		svReason = "The Titanfall 2 map " + svMap + " is not installed (missing " + svMissing
			+ "). Verify that Titanfall 2 is installed correctly (Steam: Verify integrity of game files, EA app: Repair).";
		return false;
	}

	// The converted maps are drawn from the install's texture packs: a provider that could not open them
	// would load the map with every world surface in the error texture. Packs that were unreadable while
	// indexing only lose their own textures, so the map still loads (the provider has warned).
	std::string svTextures;

	if (!IsDedicated() && CMaterialSystem::GetR2Failure(svTextures))
	{
		svReason = "The Titanfall 2 map " + svMap + " cannot be drawn on this PC. " + svTextures;
		return false;
	}

	return true;
}

bool Dlc_CheckLocalMapLoad(const char* pszMap)
{
	std::string svReason;

	if (Dlc_LocalMayLoadMap(pszMap, svReason))
		return true;

	Warning(eDLL_T::COMMON, "R1Delta DLC: not loading %s: %s\n", pszMap, svReason.c_str());

	if (!IsDedicated())
		COM_ExplainDisconnection(true, "%s\n", svReason.c_str());

	return false;
}

uint32 Dlc_MaskFromConnectConVars(const CUtlVector<NET_SetConVar::cvar_t>* pConVars)
{
	return DlcLogic_MaskFromUserInfo([pConVars](const char* pszName) -> const char*
	{
		if (!pConVars)
			return nullptr;

		for (int i = 0; i < pConVars->Count(); i++)
		{
			const NET_SetConVar::cvar_t& var = (*pConVars)[i];

			if (_strnicmp(var.name, pszName, sizeof(var.name)) == 0)
				return var.value;
		}

		return nullptr;
	});
}

bool Dlc_CheckConnect(const uint32 nClientMask, char* pszReject, const int nRejectLength)
{
	const char* const pszMap = Dlc_CurrentServerMap();
	const int nGroup = pszMap ? Dlc_GroupForMap(pszMap) : 0;

	if (!DlcLogic_LacksGroup(nClientMask, nGroup))
		return true;

	const std::string svText = DlcLogic_MissingGroupMessage(nGroup);

	snprintf(pszReject, nRejectLength, "%s", svText.c_str());
	Msg(eDLL_T::COMMON, "R1Delta DLC: rejected a client without dlc%d on %s: %s\n", nGroup, pszMap, svText.c_str());
	return false;
}

uint32 Dlc_RotationMask()
{
	DlcPlayer_t players[MAX_CLIENTS_SDK];
	const int nCount = Dlc_EnumeratePlayers(players, MAX_CLIENTS_SDK);
	uint32 masks[MAX_CLIENTS_SDK];

	for (int i = 0; i < nCount; i++)
		masks[i] = players[i].m_nMask;

	const uint32 nMask = DlcLogic_RotationMask(Dlc_LocalMask(), Dlc_OverrideMask(), masks, nCount);

	// Compared with the live value, not a cached one: a cfg (the stock autoexec sets 15) or a console
	// command may have overwritten it.
	if (s_pServerGroups && Dlc_ServerActive() && s_pServerGroups->GetInt() != static_cast<int>(nMask))
	{
		s_pServerGroups->SetValue(static_cast<int>(nMask));

		if (s_nPublishedRotation.exchange(nMask) != nMask)
			Msg(eDLL_T::COMMON, "R1Delta DLC: rotation groups now %u (%d player(s))\n", nMask, nCount);
	}

	return nMask;
}

void Dlc_ServerFrame()
{
	static uint64 s_nLastMs = 0;
	const uint64 nNow = GetTickCount64();

	if (nNow - s_nLastMs < DLC_FRAME_INTERVAL_MS)
		return;

	s_nLastMs = nNow;

	if (Dlc_ServerActive())
		Dlc_RotationMask();
}

void Dlc_OnServerMapStart(const char* pszMap)
{
	const int nGroup = Dlc_GroupForMap(pszMap);

	if (nGroup != 0)
	{
		// A host that cannot serve the map cannot change to it either: nobody is kicked for a change that fails.
		std::string svMissing;
		const std::string svMap(DlcLogic_NormalizeMapName(pszMap));
		const bool bHostCanServe = !DlcLogic_LacksGroup(Dlc_LocalMask(), nGroup)
			&& (nGroup != DLC_GROUP_TITANFALL2 || R2Install_IsMapInstalled(svMap, svMissing));

		if (!bHostCanServe)
		{
			Warning(eDLL_T::COMMON, "R1Delta DLC: this %s cannot host %s (dlc%d%s%s), it cannot load\n",
				IsDedicated() ? "dedicated server" : "game", pszMap, nGroup,
				svMissing.empty() ? "" : ", missing ", svMissing.c_str());
		}
		else
		{
			DlcPlayer_t players[MAX_CLIENTS_SDK];
			const int nCount = Dlc_EnumeratePlayers(players, MAX_CLIENTS_SDK);

			for (int i = 0; i < nCount; i++)
			{
				if (!DlcLogic_LacksGroup(players[i].m_nMask, nGroup))
					continue;

				Msg(eDLL_T::COMMON, "R1Delta DLC: kicking slot %d, no dlc%d for %s\n", players[i].m_nSlot, nGroup, pszMap);
				players[i].m_pClient->Disconnect(SV_CLIENT_DISCONNECT_REASON_ADMIN, "%s", DlcLogic_MissingGroupMessage(nGroup).c_str());
			}
		}
	}

	Dlc_RotationMask();
}

//-----------------------------------------------------------------------------
// Purpose: delta_dlc_players: one line per connected player with the groups
//          they own, so a host can see who lacks dlc5 (the slot is the entity
//          index - 1, as in 'status')
//-----------------------------------------------------------------------------
static void Dlc_Players_f(const CCommand& /*args*/)
{
	DlcPlayer_t players[MAX_CLIENTS_SDK];
	const int nCount = Dlc_EnumeratePlayers(players, MAX_CLIENTS_SDK);

	Msg(eDLL_T::NONE, "delta_dlc_players: %d connected player(s), slot = entity index - 1; host mask 0x%X, rotation 0x%X\n",
		nCount, Dlc_LocalMask(), Dlc_RotationMask());

	for (int i = 0; i < nCount; i++)
	{
		std::string svOwned;
		std::string svMissing;

		for (int nGroup = 1; nGroup <= DLC_GROUP_COUNT; nGroup++)
			(DlcLogic_LacksGroup(players[i].m_nMask, nGroup) ? svMissing : svOwned) += std::to_string(nGroup) + ' ';

		Msg(eDLL_T::NONE, "  slot %d  %s  mask 0x%X  owns: %s missing: %s\n", players[i].m_nSlot,
			players[i].m_pClient->GetClientName(), players[i].m_nMask,
			svOwned.empty() ? "-" : svOwned.c_str(), svMissing.empty() ? "-" : svMissing.c_str());
	}
}

static ConCommand delta_dlc_players("delta_dlc_players", Dlc_Players_f,
	"Server: lists each connected player's slot and which DLC map groups they own (slot = entity index - 1)", FCVAR_RELEASE);

static void Dlc_Deny_Changed(IConVar* /*pVar*/, const char* /*pszOldValue*/, float /*flOldValue*/, ChangeUserData_t /*pUserData*/)
{
	if (s_bRefreshed)
		Dlc_RefreshLocalPresence("delta_dlc_deny");
}

//-----------------------------------------------------------------------------
// Purpose: finds the stock convars and publishes this machine's ownership
//-----------------------------------------------------------------------------
void Dlc_OnHostInit()
{
	for (int nGroup = 1; nGroup <= DLC_GROUP_COUNT; nGroup++)
	{
		s_pEnabled[nGroup] = g_pCVar->FindVar(DlcLogic_EnabledConVarName(nGroup));
		s_pOverride[nGroup] = g_pCVar->FindVar(DlcLogic_OverrideConVarName(nGroup));

		if (!s_pEnabled[nGroup] || !s_pOverride[nGroup])
			Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "DLC convar for group %d not found\n", nGroup);
	}

	s_pServerGroups = g_pCVar->FindVar(SERVER_GROUPS_CONVAR);

	if (!s_pServerGroups)
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Engine convar %s not found\n", SERVER_GROUPS_CONVAR);

	Dlc_RefreshLocalPresence("startup");
	delta_dlc_deny.InstallChangeCallback(&Dlc_Deny_Changed, nullptr, false);
}
