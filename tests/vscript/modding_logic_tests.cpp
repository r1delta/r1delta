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

int main()
{
	TestPlaylistLogic();
	TestHookLogic();

	if (s_nFailures)
	{
		std::cerr << s_nFailures << " of " << s_nChecks << " modding logic test(s) failed\n";
		return 1;
	}

	std::cout << "All " << s_nChecks << " modding logic tests passed\n";
	return 0;
}
