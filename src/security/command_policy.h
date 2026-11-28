//=============================================================================//
//
// Purpose: SDK command-text, convar and remote-console admission policy; engine-free.
//
//=============================================================================//
#pragma once

#include "tier0/platform.h"
#include <string>
#include <vector>

//
// Purpose: Model of the engine's console text splitter and first-token
//          parser, so a filter decides on exactly the commands the engine
//          will run. Engine-free (the unit tests compile it).
//
// CCommandBuffer::AddText (engine.dll+0x286330) splits text into commands:
// '"' toggles quoting (no escapes), ';' ends a command outside quotes, '\n'
// ends one everywhere (also inside quotes and comments), '//' outside quotes
// starts a comment that runs to the end of the command. A command whose
// first token is empty is dropped. The first token is read by
// CUtlBuffer::ParseToken (engine.dll+0x27A980) in text mode with the break
// set "{}()':": whitespace (9..13, 32) and '//' line comments are skipped,
// a quoted token honours '\' escapes, a break character is a token of its
// own, a word ends at a break character, '"' or a byte <= 32.
// docs/HARDENING.md, row 7.
//

// One command of a text: bytes [m_nOffset, m_nOffset + m_nLength).
struct SecCmdSpan_t
{
	size_t m_nOffset;
	size_t m_nLength;
};

// Splits 'pszText' into the commands AddText would queue (comments removed,
// empty commands kept out).
void SecCmd_Split(const char* pszText, std::vector<SecCmdSpan_t>& commands);

// First token of a command as ParseToken reads it; false when there is none.
bool SecCmd_FirstToken(const char* pszCommand, size_t nLength, std::string& svToken);

// True when the first token of every command in the text equals one of the
// names (whole token, case-insensitive like the command lookup).
bool SecCmd_AllCommandsAllowed(const char* pszText, const char* const* ppszAllowed, size_t nAllowed);

//
// Purpose: Which entries of a connecting client's convar list
//          (CBaseClient::Connect, engine.dll+0x13DA70, written into the
//          client's userinfo by 0x13F200) the server keeps. Dropped:
//          'networkid_force', which GetNetworkID (0x140D50) turns into the
//          client's network id, and names of convars the server knows
//          without FCVAR_USERINFO. Kept: userinfo convars (the SDK's
//          'delta_version' and 'delta_server_auth_token' among them), the
//          SDK's wire entries ('_r1dp*', '_r1snd*') and names the server
//          does not know: client.dll's userinfo convars ('cl_predict',
//          'cl_updaterate', 'name', ...) are not registered on a dedicated
//          server, and the engine reads them from userinfo. Guard
//          'connect_convars'. Engine-free (the unit tests compile it).
//          docs/HARDENING.md row 16.
//

// True when the entry stays in the list. 'bKnown': a convar of that name is
// registered on the server; 'bUserInfo': it has FCVAR_USERINFO.
bool SecConnect_KeepConVar(const char* pszName, bool bKnown, bool bUserInfo);

//
// Purpose: The rule for convar values that end up in console text: the
//          config writer (engine.dll+0x16E8A0) writes archived values as
//          '%s "%s"\n' and the file runs through the command splitter at
//          the next start, so a value with '"', ';', CR or LF would add
//          commands there. Engine-free (the unit tests compile it).
//          docs/HARDENING.md, row 8.
//

// True when the value cannot leave its quotes or end its line in a config
// file: no '"', ';', CR or LF.
bool SecConVar_IsSafeValue(const char* pszValue);

//
// Purpose: Decisions of the RCON request guards (sv_rcon.cpp). Engine-free
//          (the unit tests compile it). docs/HARDENING.md row 4,
//          inventory 8.2, intake R20.
//
// - 'rcon_unauth_types': requests 6 (TAKE_SCREENSHOT), 7 (SEND_CONSOLE_LOG)
//   and 8 (SEND_REMOTEBUG) are dropped unless the listener is
//   authenticated; the engine's switch (engine.dll+0x15A0D0) does not test
//   authentication for 6 and 7.
// - 'rcon_auth_per_packet': one AUTH request per packet; the rest of a
//   packet after a second AUTH is dropped (a 1 KB packet carried about 100
//   password guesses).
// - Constant-time password compare.
//

// Source RCON request types.
constexpr int RCON_REQUEST_VALUE = 0;
constexpr int RCON_SET_VALUE = 1;
constexpr int RCON_EXEC_COMMAND = 2;
constexpr int RCON_AUTH = 3;
constexpr int RCON_TAKE_SCREENSHOT = 6;
constexpr int RCON_SEND_CONSOLE_LOG = 7;
constexpr int RCON_SEND_REMOTEBUG = 8;

// Request header: request id and type, two little endian ints.
constexpr int RCON_REQUEST_HEADER_SIZE = 8;

// One request of a packet: bytes [m_nOffset, m_nEnd).
struct RConRequest_t
{
	int m_nOffset;
	int m_nEnd;
	int m_nId;
	int m_nType;
};

// Splits a packet the way the engine's parser reads it: types 0-3 carry two
// NUL-terminated strings, 6-8 none; the engine stops at any other type or a
// string the data ends in, and so does the split.
void SecRCon_SplitRequests(const char* pData, int nDataLen, std::vector<RConRequest_t>& requests);

enum class ERConAction
{
	FORWARD,        // hand to the engine
	AUTHENTICATE,   // answered by the SDK
	DROP,           // skip this request
	DROP_REST,      // skip this request and the rest of the packet
};

// What to do with a request given the listener's state and whether the
// packet already carried an AUTH. 'bEnforce*' are false when the guard is
// disabled.
ERConAction SecRCon_Classify(int nType, bool bAuthenticated, bool bAuthSeen, bool bEnforceUnauthTypes, bool bEnforceAuthPerPacket);

// Password compare whose time depends only on the lengths.
bool SecRCon_PasswordMatches(const char* pszGiven, const char* pszExpected);

//
// Purpose: Engine-free policy for CGameClient::ExecuteStringCommand: remote
//          console command allow-list and per-client token bucket. The native
//          guard lives in engine/server/sv_client.cpp. Unit tests compile this
//          policy without the engine. docs/HARDENING.md, row 15.
//
// The allow-list is what stock clients send that resolves to an engine or
// FCVAR_GAMEDLL command: 'resetidletimer' (client.dll+0x8C3AA8),
// 'setpause nomsg' / 'unpause nomsg' (client.dll+0x8C1BF0, +0x8C1ED8),
// 'pause' (bound in cfg/config_default_pc.cfg) and the 'status' / 'ping'
// queries the engine forwards from the console. CORE script commands
// (ClientCommand(...) strings, AddClientCommandCallback names) match no
// console command and reach the game DLL unaffected.
//

// Sustained string commands per second a client may send, and the burst.
constexpr double STRINGCMD_RATE_PER_SECOND = 32.0;
constexpr double STRINGCMD_BURST = 64.0;

// True when a remote client may run this console command on the server.
bool SecStringCmd_IsCommandAllowed(const char* pszName);

// Token bucket of one client.
struct SecTokenBucket_t
{
	double m_flTokens;
	double m_flLastTime;
	bool m_bStarted;
};

// Takes one token at time 'flNow' (seconds); false when the bucket is empty.
bool SecTokenBucket_Take(SecTokenBucket_t& bucket, double flNow, double flRate, double flBurst);

//
// Purpose: Client side guards on the commands a server sends
//          (NET_StringCmd, CBaseClientState::InternalProcessStringCmd
//          engine.dll+0x61650): the SDK's allow-list, checked on the commands
//          the engine's splitter will actually produce (security/command_policy.h), and
//          the engine's server-command restriction, under which only
//          commands flagged FCVAR_SERVER_CAN_EXECUTE run.
//
// The restriction is the client state's byte at +0x10B78
// (m_bRestrictServerCommands): InternalProcessStringCmd wraps the text in
// the execution markers that make Cmd_ExecuteCommand (0x1638D0) refuse
// commands without FCVAR_SERVER_CAN_EXECUTE. CEngineClient slot 197
// (0x6CB40) only stores a global that nothing reads in this build, so the
// byte itself is set. docs/HARDENING.md, row 7.
//


// True when a server may make this client run the text: every command the
// splitter produces names a command of the SDK's allow-list. Guard
// 'server_cmd_filter'; disabled, every text passes to the engine.
bool SecServerCmd_IsAllowed(const char* pszText);


// Commands servers legitimately send and that need FCVAR_SERVER_CAN_EXECUTE
// once the restriction is on (the SDK's own already carry it).
bool SecServerCmd_NeedsServerCanExecute(const char* pszName);

// Pure server command allow-list decision, without testing switches or diagnostics.
bool SecServerCmd_IsTextAllowed(const char* pszText);

//
// Purpose: Validators for connect targets, file-writing commands/convars,
//          config exec arguments and untrusted JSON nesting depth. Engine-free.
//

// True when a 'delta_connect' target cannot inject console commands or
// whitespace into 'connect <target>\n' (printable [A-Za-z0-9.:_\[\]-], 1..256).
bool SecConnect_IsSafeTarget(const char* pszTarget);

// True when 'pszName' is a plain filename (no path separators, drive letters,
// '..' or control characters) ending in 'pszRequiredExt' (case-insensitive),
// e.g. ".log" for con_logfile or ".txt" for net_writeStatsFile.
bool SecFile_IsSafeExtensionFileName(const char* pszName, const char* pszRequiredExt);

// True when 'pszName' is a plain safe basename ([A-Za-z0-9_.-], 1..64, no '..'
// or leading/trailing dots) for debug dumps and viewanim_save.
bool SecFile_IsSafePlainBaseName(const char* pszName);

// True when 'pszName' is a valid close-caption language tag ([A-Za-z0-9_-]{0,32}).
bool SecFile_IsSafeLangName(const char* pszName);

// True when an 'exec' path ID argument is allowed (rejects 'T' drive bypass
// and path traversal/separators).
bool SecExec_IsAllowedPathId(const char* pszPathId);

// True when an 'exec' config file argument contains no '..', ':' or '\\' and
// does not start with a separator.
bool SecExec_IsSafeConfigName(const char* pszFileName);

// True when raw JSON text never exceeds 'nMaxDepth' nested objects/arrays
// (O(1) stack pre-scan before nlohmann::json::parse).
bool SecJson_CheckNestingDepth(const char* pszText, size_t nLength, int nMaxDepth);
