//===========================================================================//
//
// Purpose: Standalone tests of the engine-free rules behind the modding
//          backlog items: playlist_setVar validation/completion rules and the
//          Squirrel mod hook ordering/dedup rules.
//
//          Only header-only logic is included, so this compiles without the
//          hooking runtime or game modules.
//
//===========================================================================//
#include "engine/playlists_command_logic.h"
#include "vscript/vscript_hooks_logic.h"
#include "game/shared/dynamic_weapons_manifest.h"

#include <cstring>
#include <iostream>
#include <string>

static int s_nFailures = 0;
static int s_nChecks = 0;

static void Check(const bool bCondition, const char* const pszName)
{
	++s_nChecks;

	if (!bCondition)
	{
		++s_nFailures;
		std::cerr << "FAILED: " << pszName << '\n';
	}
}

static void TestPlaylistLogic()
{
	const char* pszError = nullptr;

	Check(!PlaylistCmd::ValidateName(nullptr, &pszError), "null name rejected");
	Check(!PlaylistCmd::ValidateName("", &pszError), "empty name rejected");

	std::string sv127(PlaylistCmd::NAME_LIMIT - 1, 'a');
	std::string sv128(PlaylistCmd::NAME_LIMIT, 'a');
	Check(PlaylistCmd::ValidateName(sv127.c_str(), &pszError), "127-byte name accepted");
	Check(!PlaylistCmd::ValidateName(sv128.c_str(), &pszError), "128-byte name rejected");
	Check(!PlaylistCmd::ValidateName("bad\nname", &pszError), "control character in name rejected");
	Check(PlaylistCmd::ValidateName("max players", &pszError), "name with space accepted");

	std::string sv63(PlaylistCmd::VALUE_LIMIT - 1, '1');
	std::string sv64(PlaylistCmd::VALUE_LIMIT, '1');
	Check(PlaylistCmd::ValidateValue(sv63.c_str(), &pszError), "63-byte value accepted");
	Check(!PlaylistCmd::ValidateValue(sv64.c_str(), &pszError), "64-byte value rejected");
	Check(PlaylistCmd::ValidateValue(nullptr, &pszError), "null value accepted");
	Check(!PlaylistCmd::ValidateValue("bad\tvalue", &pszError), "control character in value rejected");

	Check(PlaylistCmd::MapInitOnlyReason("max players") != nullptr, "max players is map-init only");
	Check(PlaylistCmd::MapInitOnlyReason("MAX_PLAYERS") != nullptr, "max_players is map-init only (case-insensitive)");
	Check(PlaylistCmd::MapInitOnlyReason("cmdlineMapLoad") != nullptr, "cmdlineMapLoad is map-init only");
	Check(PlaylistCmd::MapInitOnlyReason("riff_ai_lethality") != nullptr, "cached riff setting is map-init only");
	Check(PlaylistCmd::MapInitOnlyReason("damage_crawl") != nullptr, "client mapspawn setting is map-init only");
	Check(PlaylistCmd::MapInitOnlyReason("titan_build_time") == nullptr, "live gameplay var accepted");
	Check(PlaylistCmd::MapInitOnlyReason("TDM_timelimit") == nullptr, "live score/time limit accepted");
	Check(PlaylistCmd::MapInitOnlyReason("enemy_outline") == nullptr, "unknown/live var accepted");

	Check(PlaylistCmd::EqualsNoCase("Max Players", "max players"), "case-insensitive equality");
	Check(!PlaylistCmd::EqualsNoCase("max players", "max_players"), "spelling is significant");
	Check(PlaylistCmd::MatchesPrefix("TDM_timelimit", "tdm_"), "prefix match is case-insensitive");
	Check(!PlaylistCmd::MatchesPrefix("enemy_outline", "max"), "prefix mismatch");

	char szItem[PlaylistCmd::ITEM_LENGTH];
	Check(PlaylistCmd::FormatCompletion("max players", szItem, sizeof(szItem))
		&& std::strcmp(szItem, "playlist_setVar \"max players\"") == 0,
		"completion quotes keys with spaces");
	Check(PlaylistCmd::FormatCompletion("TDM_timelimit", szItem, sizeof(szItem))
		&& std::strcmp(szItem, "playlist_setVar TDM_timelimit") == 0,
		"completion leaves simple keys unquoted");
	Check(!PlaylistCmd::FormatCompletion("bad\"key", szItem, sizeof(szItem)), "unrepresentable quote key skipped");

	Check(PlaylistCmd::KeyLess("AT_timelimit", "TDM_timelimit"), "completion sort is case-insensitive");
	Check(PlaylistCmd::KeyLess("max players", "max_players"), "completion sort deterministic");
}

static void TestHookLogic()
{
	bool bPost = false;
	Check(ScriptHooksLogic::ParsePhase("pre", bPost) && !bPost, "pre phase parsed");
	Check(ScriptHooksLogic::ParsePhase("POST", bPost) && bPost, "post phase parsed (case-insensitive)");
	Check(ScriptHooksLogic::ParsePhase("before", bPost) && !bPost, "before alias parsed");
	Check(ScriptHooksLogic::ParsePhase("after", bPost) && bPost, "after alias parsed");
	Check(!ScriptHooksLogic::ParsePhase("middle", bPost), "unknown phase rejected");
	Check(!ScriptHooksLogic::ParsePhase(nullptr, bPost), "null phase rejected");

	ScriptHooksLogic::HookOrder a{ 10, "modB", 1 };
	ScriptHooksLogic::HookOrder b{ 5, "modZ", 9 };
	ScriptHooksLogic::HookOrder c{ 10, "modA", 3 };
	ScriptHooksLogic::HookOrder d{ 10, "modA", 4 };
	ScriptHooksLogic::HookOrder e{ 10, "MODA", 1 };

	Check(ScriptHooksLogic::HookOrderLess(b, a), "lower priority runs first");
	Check(ScriptHooksLogic::HookOrderLess(c, a), "mod id breaks priority ties");
	Check(ScriptHooksLogic::HookOrderLess(c, d), "registration order is last tie-breaker");
	Check(!ScriptHooksLogic::HookOrderLess(d, c), "ordering is strict");
	Check(ScriptHooksLogic::HookOrderLess(e, c), "mod id case tie falls back deterministically to exact bytes");

	ScriptHooksLogic::HookKey k1{ "CodeCallback_OnPlayerSpawn", "modA", 0x1111, 0x100, true };
	ScriptHooksLogic::HookKey k2{ "CodeCallback_OnPlayerSpawn", "modA", 0x1111, 0x100, true };
	ScriptHooksLogic::HookKey k3{ "CodeCallback_OnPlayerSpawn", "modB", 0x1111, 0x100, true };
	ScriptHooksLogic::HookKey k4{ "CodeCallback_OnPlayerSpawn", "modA", 0x1111, 0x100, false };
	ScriptHooksLogic::HookKey k5{ "CodeCallback_OnPlayerSpawn", "modA", 0x2222, 0x100, true };

	Check(ScriptHooksLogic::SameHookKey(k1, k2), "same callback/mod/phase is a duplicate");
	Check(!ScriptHooksLogic::SameHookKey(k1, k3), "different mod id is allowed");
	Check(!ScriptHooksLogic::SameHookKey(k1, k4), "pre and post are distinct");
	Check(!ScriptHooksLogic::SameHookKey(k1, k5), "different callback is allowed");
}

static void TestWeaponRejectRecoveryLogic()
{
	using namespace DynamicWeaponsManifest;

	const char* const pszNew =
		"Weapon roster mismatch: server=5:34624381bf2a3726 client=6:deadbeef00000000. "
		"Install the same mods / weapon_manifest.txt as the server.";
	const char* const pszLegacy =
		"Weapon manifest mismatch: your weapon_manifest.txt differs from the server "
		"(server 5:34624381bf2a3726, you 6:deadbeef00000000)";

	RejectTokens newTokens;
	RejectTokens legacyTokens;
	Check(ParseRejectReason(pszNew, newTokens), "new weapon roster mismatch format parsed");
	Check(ParseRejectReason(pszLegacy, legacyTokens), "legacy v5.1.3 weapon manifest mismatch format parsed");
	Check(newTokens.serverToken == "5:34624381bf2a3726" && newTokens.clientToken == "6:deadbeef00000000",
		"new format extracts exact server and client tokens");
	Check(legacyTokens.serverToken == newTokens.serverToken && legacyTokens.clientToken == newTokens.clientToken,
		"legacy and new formats parse to identical tokens");

	RejectTokens noneNew;
	RejectTokens noneLegacy;
	Check(ParseRejectReason("Weapon roster mismatch: server=none client=5:34624381bf2a3726.", noneNew)
		&& noneNew.serverToken == "none" && noneNew.clientToken == "5:34624381bf2a3726",
		"new format handles server=none");
	Check(ParseRejectReason("Weapon manifest mismatch: server has no custom weapons (server none, you 5:34624381bf2a3726)", noneLegacy)
		&& noneLegacy.serverToken == noneNew.serverToken && noneLegacy.clientToken == noneNew.clientToken,
		"legacy format handles (server none, you ...)");

	RejectTokens invalidClient;
	Check(ParseRejectReason("Weapon roster mismatch: server=5:34624381bf2a3726 client=invalid.", invalidClient)
		&& invalidClient.serverToken == "5:34624381bf2a3726" && invalidClient.clientToken == "invalid",
		"client=invalid is accepted so broken client addon can be disabled");

	RejectTokens bad;
	Check(!ParseRejectReason(nullptr, bad), "null reject reason rejected");
	Check(!ParseRejectReason("Server is full", bad), "unrelated reject reason rejected");
	Check(!ParseRejectReason("Weapon roster mismatch: server=invalid client=5:34624381bf2a3726.", bad),
		"server=invalid rejected");
	Check(!ParseRejectReason("Weapon manifest mismatch: (server invalid, you 5:34624381bf2a3726)", bad),
		"legacy server invalid rejected");
	Check(!ParseRejectReason("Weapon manifest mismatch: server missing tokens", bad),
		"manifest mismatch without tokens rejected");

	const std::vector<std::string> candidates = {
		"6:deadbeef00000000", // top priority incompatible mod
		"5:34624381bf2a3726", // compatible lower-priority mod
		"4:1111111111111111", // older lower-priority mod
	};
	const std::string baseToken = "none";

	size_t nDisableNew = 0;
	size_t nDisableLegacy = 0;
	Check(PlanMinimalDisableCount(candidates, baseToken, newTokens.serverToken, nDisableNew) && nDisableNew == 1,
		"new format plans disabling only top incompatible mod");
	Check(PlanMinimalDisableCount(candidates, baseToken, legacyTokens.serverToken, nDisableLegacy)
		&& nDisableLegacy == nDisableNew,
		"legacy format produces identical minimal disable plan");

	size_t nDisableTwo = 0;
	Check(PlanMinimalDisableCount(candidates, baseToken, "4:1111111111111111", nDisableTwo) && nDisableTwo == 2,
		"plans disabling shortest prefix to reach third candidate");

	size_t nDisableAll = 0;
	Check(PlanMinimalDisableCount(candidates, baseToken, noneLegacy.serverToken, nDisableAll) && nDisableAll == 3,
		"plans disabling all manifest addons to expose base token");

	size_t nDisableBase = 0;
	Check(PlanMinimalDisableCount({ "6:deadbeef00000000" }, "5:34624381bf2a3726", "5:34624381bf2a3726", nDisableBase)
		&& nDisableBase == 1,
		"plans disabling addon to expose non-none base manifest token");

	size_t nNoMatch = 99;
	Check(!PlanMinimalDisableCount(candidates, baseToken, "7:ffffffffffffffff", nNoMatch) && nNoMatch == 0,
		"returns false when no prefix matches server token");
	Check(!PlanMinimalDisableCount({}, baseToken, "none", nNoMatch),
		"returns false when no manifest addons are enabled");
}

int main()
{
	TestPlaylistLogic();
	TestHookLogic();
	TestWeaponRejectRecoveryLogic();

	if (s_nFailures)
	{
		std::cerr << s_nFailures << " of " << s_nChecks << " modding logic test(s) failed\n";
		return 1;
	}

	std::cout << "All " << s_nChecks << " modding logic tests passed\n";
	return 0;
}
