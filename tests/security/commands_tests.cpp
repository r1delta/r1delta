//===========================================================================//
//
// Purpose: Tests of the command, convar, RCON, connect-vector, UPnP and
//          script-native guard decisions (docs/HARDENING.md rows 4, 7, 8,
//          15, 16, 17; intake R3, R16, G3/R13/N5).
//
// The splitter expectations are derived by hand from the decompiled engine
// rules: CCommandBuffer::AddText engine.dll+0x286330 and
// CUtlBuffer::ParseToken engine.dll+0x27A980 (sec_cmdtext.h).
//
//===========================================================================//
#include "tier0/platform.h"
#include "core/stdafx.h"
#include <cmath>
#include <limits>
#include "security_tests.h"
#include "security/message_policy.h"
#include "security/command_policy.h"
#include "security/datagram_policy.h"

// The SDK filter before this change (PData_IsValidServerCommand), kept here
// to record the stock decision on the same inputs.
static bool LegacyServerFilter(const char* const pszCommand)
{
	bool bInString = false;
	const size_t nLength = strlen(pszCommand);

	for (size_t i = 0; i < nLength; i++)
	{
		if (i + 1 < nLength && pszCommand[i] == '\\' && pszCommand[i + 1] == '"')
		{
			i++;
			continue;
		}
		if (pszCommand[i] == '"')
			bInString = !bInString;
		if ((pszCommand[i] == ';' || pszCommand[i] == '\n') && !bInString)
			return false;
	}

	return strncmp(pszCommand, "__", 2) == 0;
}

static std::vector<std::string> SplitTexts(const char* pszText)
{
	std::vector<SecCmdSpan_t> spans;
	SecCmd_Split(pszText, spans);
	std::vector<std::string> texts;
	for (const SecCmdSpan_t& span : spans)
		texts.emplace_back(pszText + span.m_nOffset, span.m_nLength);
	return texts;
}

static std::string FirstToken(const char* pszCommand)
{
	std::string svToken;
	SecCmd_FirstToken(pszCommand, strlen(pszCommand), svToken);
	return svToken;
}

static void CmdText_Tests()
{
	// Intake N6 cases: newline inside quotes, backslash before a quote.
	const char* const pszNewline = "__ \"x\nsv_voicecodec x\"";
	const std::vector<std::string> newline = SplitTexts(pszNewline);
	Check(newline.size() == 2 && newline[0] == "__ \"x" && newline[1] == "sv_voicecodec x\"", "cmdtext: newline splits inside quotes");
	Check(LegacyServerFilter(pszNewline), "cmdtext: legacy filter accepted the newline case (before)");
	Check(!SecServerCmd_IsTextAllowed(pszNewline), "cmdtext: newline case refused");

	const char* const pszEscape = "__ \"\\\" ; echo pwned";
	const std::vector<std::string> escape = SplitTexts(pszEscape);
	Check(escape.size() == 2 && escape[0] == "__ \"\\\" " && escape[1] == " echo pwned", "cmdtext: no escapes in the splitter");
	Check(LegacyServerFilter(pszEscape), "cmdtext: legacy filter accepted the escape case (before)");
	Check(!SecServerCmd_IsTextAllowed(pszEscape), "cmdtext: escape case refused");

	// Whole first token, not a prefix.
	Check(LegacyServerFilter("__x"), "cmdtext: legacy filter accepted a prefix (before)");
	Check(!SecServerCmd_IsTextAllowed("__x"), "cmdtext: prefix refused");
	Check(SecServerCmd_IsTextAllowed("__ key value"), "cmdtext: persistent write allowed");
	Check(SecServerCmd_IsTextAllowed("\"__\" key value"), "cmdtext: quoted command name allowed");
	Check(SecServerCmd_IsTextAllowed("+remote_view"), "cmdtext: +remote_view allowed");
	Check(SecServerCmd_IsTextAllowed("r1d_sndscript 1 2"), "cmdtext: parity reply allowed");
	Check(SecServerCmd_IsTextAllowed("r1d_insignia set 0 abc"), "cmdtext: insignia relay allowed");
	Check(SecServerCmd_IsTextAllowed("__ a 1; __ b 2"), "cmdtext: two allowed commands");
	Check(!SecServerCmd_IsTextAllowed("__ a 1; echo x"), "cmdtext: second command checked");
	Check(!SecServerCmd_IsTextAllowed("retry"), "cmdtext: server-sent retry refused");
	Check(!SecServerCmd_IsTextAllowed("retry\n"), "cmdtext: server-sent retry with newline refused");
	Check(!SecServerCmd_IsTextAllowed("__ a 1; retry"), "cmdtext: chained retry refused");
	Check(SecServerCmd_IsTextAllowed("__:echo"), "cmdtext: ':' breaks the token; the engine runs '__' with ':' 'echo' as arguments");

	// Comments: '//' outside quotes ends the command, '\n' still splits.
	const std::vector<std::string> comment = SplitTexts("__ a // ; echo x\necho y");
	Check(comment.size() == 2 && comment[0] == "__ a " && comment[1] == "echo y", "cmdtext: comment runs to the newline");
	Check(SplitTexts("__ \"a // b\"").size() == 1 && SplitTexts("__ \"a // b\"")[0] == "__ \"a // b\"", "cmdtext: no comment inside quotes");
	Check(SplitTexts(";;\n").empty(), "cmdtext: empty commands dropped");
	Check(SplitTexts("\"\"; x").size() == 1, "cmdtext: empty quoted first token dropped");

	// First token rules of ParseToken.
	Check(FirstToken("  echo hi") == "echo", "token: whitespace skipped");
	Check(FirstToken("(x") == "(", "token: break character alone");
	Check(FirstToken("ab'c") == "ab", "token: word ends at break");
	Check(FirstToken("\"a\\\"b\" c") == "a\"b", "token: escape inside a quoted token");
	Check(FirstToken("x\"y") == "x", "token: word ends at quote");
}

static void Rcon_Tests()
{
	// AUTH(id 1,"pw","") + SEND_CONSOLE_LOG(id 2) + AUTH(id 3,"x","")
	std::vector<char> packet;
	const auto put = [&packet](int nId, int nType, const char* a, const char* b, bool bStrings)
	{
		const char* p = reinterpret_cast<const char*>(&nId);
		packet.insert(packet.end(), p, p + 4);
		p = reinterpret_cast<const char*>(&nType);
		packet.insert(packet.end(), p, p + 4);
		if (bStrings)
		{
			packet.insert(packet.end(), a, a + strlen(a) + 1);
			packet.insert(packet.end(), b, b + strlen(b) + 1);
		}
	};
	put(1, RCON_AUTH, "pw", "", true);
	put(2, RCON_SEND_CONSOLE_LOG, nullptr, nullptr, false);
	put(3, RCON_AUTH, "x", "", true);
	put(4, RCON_EXEC_COMMAND, "status", "", true);

	std::vector<RConRequest_t> requests;
	SecRCon_SplitRequests(packet.data(), static_cast<int>(packet.size()), requests);
	Check(requests.size() == 4 && requests[1].m_nType == RCON_SEND_CONSOLE_LOG && requests[2].m_nOffset == requests[1].m_nEnd,
		"rcon: split like the engine");

	// Before (guards off): 6-8 forwarded unauthenticated, every AUTH answered.
	Check(SecRCon_Classify(RCON_SEND_CONSOLE_LOG, false, false, false, false) == ERConAction::FORWARD, "rcon: stock forwards log request");
	Check(SecRCon_Classify(RCON_AUTH, false, true, false, false) == ERConAction::AUTHENTICATE, "rcon: stock answers every AUTH");
	// After.
	for (int nType : { RCON_TAKE_SCREENSHOT, RCON_SEND_CONSOLE_LOG, RCON_SEND_REMOTEBUG })
	{
		Check(SecRCon_Classify(nType, false, false, true, true) == ERConAction::DROP, "rcon: unauthenticated 6-8 dropped");
		Check(SecRCon_Classify(nType, true, false, true, true) == ERConAction::FORWARD, "rcon: authenticated 6-8 forwarded");
	}
	Check(SecRCon_Classify(RCON_AUTH, false, false, true, true) == ERConAction::AUTHENTICATE, "rcon: first AUTH answered");
	Check(SecRCon_Classify(RCON_AUTH, false, true, true, true) == ERConAction::DROP_REST, "rcon: second AUTH ends the packet");
	Check(SecRCon_Classify(RCON_EXEC_COMMAND, false, false, true, true) == ERConAction::FORWARD, "rcon: exec left to the engine's test");

	Check(SecRCon_PasswordMatches("secret", "secret"), "rcon: password match");
	Check(!SecRCon_PasswordMatches("secreT", "secret"), "rcon: password differs");
	Check(!SecRCon_PasswordMatches("secret1", "secret"), "rcon: longer password");
	Check(!SecRCon_PasswordMatches("", "secret"), "rcon: empty password");
}

static void StringCmd_Tests()
{
	for (const char* psz : { "status", "ping", "pause", "setpause", "unpause", "resetidletimer", "STATUS" })
		Check(SecStringCmd_IsCommandAllowed(psz), "stringcmd: stock client command allowed");
	for (const char* psz : { "script_reload_code", "script_reload_entity_code", "ss_disconnect", "spawnDummyTitan", "mp_earn_taunt",
		"aisettings_reparse", "delta_edict_report", "script", "rpt_password", "request_replay_demo", "server_single_frame" })
		Check(!SecStringCmd_IsCommandAllowed(psz), "stringcmd: server command refused");

	SecTokenBucket_t bucket{};
	int nTaken = 0;
	for (int i = 0; i < 1000; i++)
		nTaken += SecTokenBucket_Take(bucket, 10.0, STRINGCMD_RATE_PER_SECOND, STRINGCMD_BURST);
	Check(nTaken == static_cast<int>(STRINGCMD_BURST), "stringcmd: burst then refused");
	Check(SecTokenBucket_Take(bucket, 10.5, STRINGCMD_RATE_PER_SECOND, STRINGCMD_BURST), "stringcmd: refills over time");
}

static void ConVar_Tests()
{
	Check(SecConVar_IsSafeValue("1.5"), "cvar: plain value");
	Check(SecConVar_IsSafeValue("\\\\host\\share"), "cvar: backslashes stay (no command text)");
	Check(!SecConVar_IsSafeValue("5\";sv_voicecodec \"\\\\h\\s\\x\";voice_enable \"1"), "cvar: inventory A1 value refused");
	Check(!SecConVar_IsSafeValue("a\nb") && !SecConVar_IsSafeValue("a\rb") && !SecConVar_IsSafeValue("a;b"), "cvar: line breaks and ';'");

	Check(!SecConnect_KeepConVar("networkid_force", false, false), "connect: networkid_force dropped (unknown on the server)");
	Check(!SecConnect_KeepConVar("NetworkID_Force", true, true), "connect: networkid_force dropped, case-insensitive");
	Check(SecConnect_KeepConVar("delta_version", true, true), "connect: userinfo convar kept");
	Check(SecConnect_KeepConVar("cl_updaterate", false, false), "connect: client convar unknown to a dedicated server kept");
	Check(SecConnect_KeepConVar("_r1dp1", true, false) && SecConnect_KeepConVar("_r1snd3", true, false), "connect: SDK wire entries kept");
	Check(!SecConnect_KeepConVar("sv_cheats", true, false), "connect: known non-userinfo convar dropped");
}

static void Usercmd_Tests()
{
	uint8 cmd[USERCMD_READ_SIZE] = {};
	const float flNaN = std::numeric_limits<float>::quiet_NaN();
	const float flInf = std::numeric_limits<float>::infinity();
	const float flAngle = 45.0f;
	memcpy(cmd + 0x0C, &flNaN, 4);
	memcpy(cmd + 0x28, &flInf, 4);
	memcpy(cmd + 0x10, &flAngle, 4);
	const int32 nHuge = 0x7FFFFFFF, nNeg = -5, nOk = 3;
	memcpy(cmd + USERCMD_TARGET_COUNT_0, &nHuge, 4);
	memcpy(cmd + USERCMD_TARGET_COUNT_1, &nNeg, 4);
	Check(SecUsercmd_Clamp(cmd) == 4, "usercmd: four fields clamped");

	float fl;
	int32 n;
	memcpy(&fl, cmd + 0x0C, 4);
	Check(fl == 0.0f, "usercmd: NaN angle zeroed");
	memcpy(&fl, cmd + 0x10, 4);
	Check(fl == flAngle, "usercmd: finite angle kept");
	memcpy(&n, cmd + USERCMD_TARGET_COUNT_0, 4);
	Check(n == USERCMD_TARGET_MAX, "usercmd: count clamped to 8");
	memcpy(&n, cmd + USERCMD_TARGET_COUNT_1, 4);
	Check(n == 0, "usercmd: negative count clamped to 0");
	memcpy(cmd + USERCMD_TARGET_COUNT_0, &nOk, 4);
	Check(SecUsercmd_Clamp(cmd) == 0, "usercmd: valid command unchanged");

	// Command frame time (+0xA0) must be finite and non-negative.
	const float flNegFrameTime = -0.016f;
	const float flOkFrameTime = 0.016666f;
	memcpy(cmd + USERCMD_CLAMP_FRAMETIME_OFFSET, &flNaN, 4);
	Check(SecUsercmd_Clamp(cmd) == 1, "usercmd: NaN frame time clamped");
	memcpy(&fl, cmd + USERCMD_CLAMP_FRAMETIME_OFFSET, 4);
	Check(fl == 0.0f, "usercmd: NaN frame time zeroed");

	memcpy(cmd + USERCMD_CLAMP_FRAMETIME_OFFSET, &flInf, 4);
	Check(SecUsercmd_Clamp(cmd) == 1, "usercmd: Inf frame time clamped");

	memcpy(cmd + USERCMD_CLAMP_FRAMETIME_OFFSET, &flNegFrameTime, 4);
	Check(SecUsercmd_Clamp(cmd) == 1, "usercmd: negative frame time clamped");
	memcpy(&fl, cmd + USERCMD_CLAMP_FRAMETIME_OFFSET, 4);
	Check(fl == 0.0f, "usercmd: negative frame time zeroed");

	memcpy(cmd + USERCMD_CLAMP_FRAMETIME_OFFSET, &flOkFrameTime, 4);
	Check(SecUsercmd_Clamp(cmd) == 0, "usercmd: valid positive frame time kept");
	memcpy(&fl, cmd + USERCMD_CLAMP_FRAMETIME_OFFSET, 4);
	Check(fl == flOkFrameTime, "usercmd: valid positive frame time unchanged");
}

static void Bounds_Tests()
{
	Check(SecSq_ClassHasRoom(0, 0) && SecSq_ClassHasRoom(SQCLASS_MEMBER_MAX_COUNT - 1, 5), "sqclass: room below the limit");
	Check(!SecSq_ClassHasRoom(SQCLASS_MEMBER_MAX_COUNT, 0) && !SecSq_ClassHasRoom(0, SQCLASS_MEMBER_MAX_COUNT), "sqclass: full class refused");

	Check(SecEnt_IsListIndex(0) && SecEnt_IsListIndex(4095) && SecEnt_IsListIndex(CLIENT_NUM_ENT_ENTRIES - 1), "entity: list indexes");
	Check(!SecEnt_IsListIndex(100000) && !SecEnt_IsListIndex(CLIENT_NUM_ENT_ENTRIES), "entity: past the list");
	Check(SecEnt_IsListIndex(-2) && SecEnt_IsListIndex(CLIENT_ONLY_INDEX_BASE - (CLIENT_NUM_ENT_ENTRIES - 1)), "entity: client-only indexes");
	Check(!SecEnt_IsListIndex(CLIENT_ONLY_INDEX_BASE - CLIENT_NUM_ENT_ENTRIES) && !SecEnt_IsListIndex(INT_MIN), "entity: far negative");
}

static void Upnp_Tests()
{
	uint32 nIp;
	Check(SecUpnp_ParseIpv4("192.168.1.1", nIp) && nIp == 0xC0A80101, "upnp: parse literal");
	Check(!SecUpnp_ParseIpv4("router.local", nIp) && !SecUpnp_ParseIpv4("192.168.01.1", nIp) && !SecUpnp_ParseIpv4("1.2.3", nIp)
		&& !SecUpnp_ParseIpv4("1.2.3.4.5", nIp) && !SecUpnp_ParseIpv4("256.1.1.1", nIp), "upnp: reject non-literals");

	const uint32 nGateway = 0xC0A80101;
	Check(SecUpnp_AcceptReply(nGateway, nGateway, "192.168.1.1"), "upnp: gateway reply accepted");
	Check(!SecUpnp_AcceptReply(0xC0A80150, nGateway, "192.168.1.80"), "upnp: other LAN host refused");
	Check(!SecUpnp_AcceptReply(nGateway, nGateway, "127.0.0.1"), "upnp: gateway pointing elsewhere refused");
	Check(!SecUpnp_AcceptReply(nGateway, 0, "192.168.1.1"), "upnp: no gateway, nothing accepted");
}

static void PathAndTarget_Tests()
{
	// delta_connect target injection checks.
	Check(SecConnect_IsSafeTarget("127.0.0.1:37015"), "connect_target: IPv4:port allowed");
	Check(SecConnect_IsSafeTarget("[3ffe::1]:37015"), "connect_target: IPv6:port allowed");
	Check(SecConnect_IsSafeTarget("play.r1delta.net:37015"), "connect_target: hostname allowed");
	Check(!SecConnect_IsSafeTarget(""), "connect_target: empty refused");
	Check(!SecConnect_IsSafeTarget("127.0.0.1;quit"), "connect_target: semicolon command injection refused");
	Check(!SecConnect_IsSafeTarget("127.0.0.1\nquit"), "connect_target: newline injection refused");
	Check(!SecConnect_IsSafeTarget("127.0.0.1 \"quit\""), "connect_target: whitespace/quote injection refused");
	Check(!SecConnect_IsSafeTarget("127.0.0.1//comment"), "connect_target: slash refused");

	// con_logfile (.log) and net_writeStatsFile (.txt) filename guards.
	Check(SecFile_IsSafeExtensionFileName("console.log", ".log"), "file_ext: plain .log allowed");
	Check(SecFile_IsSafeExtensionFileName("net_stats.txt", ".txt"), "file_ext: plain .txt allowed");
	Check(!SecFile_IsSafeExtensionFileName("cfg/autoexec.cfg", ".log"), "file_ext: subdirectory + .cfg refused");
	Check(!SecFile_IsSafeExtensionFileName("cfg\\autoexec.log", ".log"), "file_ext: backslash refused");
	Check(!SecFile_IsSafeExtensionFileName("..\\evil.log", ".log"), "file_ext: traversal refused");
	Check(!SecFile_IsSafeExtensionFileName("C:evil.log", ".log"), "file_ext: drive letter refused");
	Check(!SecFile_IsSafeExtensionFileName(".log", ".log"), "file_ext: bare extension refused");
	Check(!SecFile_IsSafeExtensionFileName("a..b.log", ".log"), "file_ext: double dot refused");
	Check(!SecFile_IsSafeExtensionFileName("evil.cfg", ".txt"), "file_ext: wrong extension refused");

	// Plain basename (r2port_ao_dump / viewanim_save).
	Check(SecFile_IsSafePlainBaseName("depth_dump.r2d"), "basename: plain filename allowed");
	Check(!SecFile_IsSafePlainBaseName("..\\x.r2d") && !SecFile_IsSafePlainBaseName("sub/x.r2d")
		&& !SecFile_IsSafePlainBaseName("C:\\evil.bin") && !SecFile_IsSafePlainBaseName(".hidden"), "basename: traversal/absolute refused");

	// cc_lang validator.
	Check(SecFile_IsSafeLangName("") && SecFile_IsSafeLangName("english") && SecFile_IsSafeLangName("pt-BR_1"), "cc_lang: safe tags allowed");
	Check(!SecFile_IsSafeLangName("../cfg/autoexec") && !SecFile_IsSafeLangName("en\\us") && !SecFile_IsSafeLangName("a.b"), "cc_lang: traversal/dots refused");

	// exec path ID & config name validators.
	Check(SecExec_IsAllowedPathId("*") && SecExec_IsAllowedPathId("GAME") && SecExec_IsAllowedPathId("MOD"), "exec: normal path IDs allowed");
	Check(!SecExec_IsAllowedPathId("T") && !SecExec_IsAllowedPathId("t"), "exec: T drive bypass refused");
	Check(!SecExec_IsAllowedPathId("../GAME") && !SecExec_IsAllowedPathId("C:"), "exec: traversal/drive path ID refused");
	Check(SecExec_IsSafeConfigName("autoexec_delta.cfg") && SecExec_IsSafeConfigName("client/user.cfg"), "exec: relative cfg paths allowed");
	Check(!SecExec_IsSafeConfigName("../evil.cfg") && !SecExec_IsSafeConfigName("C:/evil.cfg") && !SecExec_IsSafeConfigName("\\\\host\\share\\a.cfg"), "exec: traversal/UNC refused");

	// JSON nesting depth pre-scan.
	Check(SecJson_CheckNestingDepth("[{\"a\":[1,2,3]}]", 15, 16), "json_depth: shallow payload allowed");
	Check(SecJson_CheckNestingDepth("{\"s\":\"[[[[[[[[[[[[[[[[[[[[[\"}", 29, 2), "json_depth: brackets inside string ignored");
	Check(SecJson_CheckNestingDepth("{\"s\":\"\\\"[[[[[[[\"}", 17, 2), "json_depth: escaped quote inside string handled");
	std::string svDeep(20, '[');
	svDeep.append(20, ']');
	Check(!SecJson_CheckNestingDepth(svDeep.data(), svDeep.size(), 16), "json_depth: deep nesting refused");
}

void Commands_RunTests()
{
	CmdText_Tests();
	Rcon_Tests();
	StringCmd_Tests();
	ConVar_Tests();
	Usercmd_Tests();
	Bounds_Tests();
	Upnp_Tests();
	PathAndTarget_Tests();
}
