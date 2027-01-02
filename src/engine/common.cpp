//=============================================================================//
//
// Purpose: Native disconnect reporting and account-hold recovery.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/cmd.h"
#include "tier1/cvar.h"
#include "engine/common.h"
#include "engine/baseclientstate.h"
#include "engine/baseserver.h"
#include "engine/client/cl_main.h"
#include "engine/client/cl_accounthold_logic.h"
#include "engine/fastdl.h"
#include "game/shared/dlc_ownership.h"
#include "game/shared/dlc_ownership_logic.h"
#include "networksystem/p2p/p2p_connect.h"
#include "security/guard.h"
#include "tier1/strtools.h"
#include <mutex>

/*
============
va

does a varargs printf into a temp buffer, so I don't need to have
varargs versions of all text functions.
============
*/
char *va( const char *format, ... )
{
	va_list		argptr;
	static char	string[8][512];
	static int	curstring = 0;
	
	curstring = ( curstring + 1 ) % 8;

	va_start (argptr, format);
	Q_vsnprintf( string[curstring], sizeof( string[curstring] ), format, argptr );
	va_end (argptr);

	return string[curstring];  
}

/*
============
vstr

prints a vector into a temporary string
bufffer.
============
*/
const char *vstr(Vector& v)
{
	static int idx = 0;
	static char string[16][1024];

	idx++;
	idx &= 15;

	Q_snprintf(string[idx], sizeof( string[idx] ), "%.2f %.2f %.2f", v[0], v[1], v[2]);
	return string[idx];  
}

static constexpr size_t DISCONNECT_REASON_SIZE = 1024;
static constexpr size_t DISCONNECT_DIAG_LINE_SIZE = 2048;
static constexpr size_t CONNECT_TARGET_SIZE = 160;
static constexpr const char* DISCONNECT_LOG_FILE = "r1delta_com_disconnect.log";

// Guard name (-sec_disable, sec_stats): remote text used as a format.
constexpr const char* SEC_GUARD_DISCONNECT_FORMAT = "disconnect_reason_format";

// Created by CL_AccountHold_Init on the client only.
static ConVar* s_pAccountHoldFix = nullptr;
static ConCommand* s_pAccountStatus = nullptr;

// Accessed from the main thread and P2P connect route setup.
static std::mutex s_AccountHoldMutex;
static CAccountHoldEpisode s_AccountHold;
static char s_szLastConnectTarget[CONNECT_TARGET_SIZE] = {};

static bool CL_AccountHold_IsEnabled()
{
	return s_pAccountHoldFix && s_pAccountHoldFix->GetInt() != 0;
}

const char* CL_AccountHold_GetLastConnectTarget(void)
{
	return s_szLastConnectTarget;
}

//-----------------------------------------------------------------------------
// Purpose: appends a timestamped line to r1delta_com_disconnect.log
//-----------------------------------------------------------------------------
static void CL_AppendDisconnectDiagnostic(const char* const pszText)
{
	if (!pszText || !*pszText)
		return;

	const HANDLE hFile = CreateFileA(
		DISCONNECT_LOG_FILE,
		FILE_APPEND_DATA,
		FILE_SHARE_READ | FILE_SHARE_WRITE,
		nullptr,
		OPEN_ALWAYS,
		FILE_ATTRIBUTE_NORMAL,
		nullptr);

	if (hFile == INVALID_HANDLE_VALUE)
		return;

	SYSTEMTIME st{};
	GetLocalTime(&st);

	char szLine[DISCONNECT_DIAG_LINE_SIZE];
	const int nLen = _snprintf_s(
		szLine,
		sizeof(szLine),
		_TRUNCATE,
		"%04u-%02u-%02u %02u:%02u:%02u.%03u %s",
		st.wYear, st.wMonth, st.wDay,
		st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
		pszText);

	if (nLen > 0)
	{
		DWORD nWritten = 0;
		WriteFile(hFile, szLine, static_cast<DWORD>(nLen), &nWritten, nullptr);
	}

	CloseHandle(hFile);
}

//-----------------------------------------------------------------------------
// Purpose: logs connect target and P2P route summary when a disconnect occurs
//          before the server ever answered (signon 0 or 1)
//-----------------------------------------------------------------------------
static void CL_AppendUnansweredConnectDiagnostic(const int nEventKind, const int nSignonState)
{
	std::string svRoute = p2p::ClientDescribe();
	for (size_t nAt = 0; (nAt = svRoute.find('\n', nAt)) != std::string::npos;)
		svRoute.replace(nAt, 1, " | ");

	char szBuffer[DISCONNECT_DIAG_LINE_SIZE];
	_snprintf_s(
		szBuffer,
		sizeof(szBuffer),
		_TRUNCATE,
		"R1Delta: COM_ExplainDisconnection detail event=%d localSignon=%d connectTarget=\"%s\" p2pRoute=\"%s\"\n",
		nEventKind,
		nSignonState,
		s_szLastConnectTarget[0] ? s_szLastConnectTarget : "none yet",
		svRoute.c_str());

	OutputDebugStringA(szBuffer);
	CL_AppendDisconnectDiagnostic(szBuffer);
}

//-----------------------------------------------------------------------------
// Purpose: rejoins as a derived id when our own recent timeout left the
//          server holding our account id
//-----------------------------------------------------------------------------
static void CL_RecoverFromHeldAccount(const char* const pszReason)
{
	if (!CL_AccountHold_IsEnabled())
		return;

	if (CL_IsPlatformUserIdProcessUnique())
	{
		Msg(eDLL_T::CLIENT, "R1Delta: the server holds this account (%s), but -multiple/-allowmultiple gives every process its own id; nothing to recover.\n",
			pszReason ? pszReason : "");
		return;
	}

	ConVar* const pPlatformUserId = g_pCVar ? g_pCVar->FindVar("platform_user_id") : nullptr;
	const char* const pszCurrent = pPlatformUserId ? pPlatformUserId->GetString() : nullptr;

	CAccountHoldEpisode::EVerdict eVerdict;
	std::string svDerived;
	{
		std::lock_guard<std::mutex> lock(s_AccountHoldMutex);
		eVerdict = s_AccountHold.OnHeldRefusal(pszCurrent, GetTickCount64());
		if (eVerdict == CAccountHoldEpisode::EVerdict::Recover)
			svDerived = s_AccountHold.DerivedId();
	}

	switch (eVerdict)
	{
	case CAccountHoldEpisode::EVerdict::Recover:
		Msg(eDLL_T::CLIENT, "R1Delta: server still holds account \"%s\" after our previous connection dropped (%s); retrying as \"%s\".\n",
			pszCurrent ? pszCurrent : "", pszReason ? pszReason : "", svDerived.c_str());
		pPlatformUserId->SetValue(svDerived.c_str());
		Cbuf_AddDeferredText(ECommandTarget_t::CBUF_FIRST_PLAYER, "retry\n");
		break;

	case CAccountHoldEpisode::EVerdict::NoEarlierConnection:
		Msg(eDLL_T::CLIENT, "R1Delta: the server says account \"%s\" is already on it (%s), but no accepted connection of this game timed out recently, "
			"so the account id is left unchanged. The account may be in use elsewhere, or the server has not released an earlier session yet.\n",
			pszCurrent ? pszCurrent : "", pszReason ? pszReason : "");
		break;

	case CAccountHoldEpisode::EVerdict::Exhausted:
		Msg(eDLL_T::CLIENT, "R1Delta: account id is still held by the server (%s); not retrying again yet.\n",
			pszReason ? pszReason : "");
		break;

	case CAccountHoldEpisode::EVerdict::NotNumeric:
		Warning(eDLL_T::CLIENT, "R1Delta: account hold recovery skipped: platform_user_id is \"%s\", not a numeric id.\n",
			pszCurrent ? pszCurrent : "<null>");
		break;
	}
}

//-----------------------------------------------------------------------------
// Purpose: called right before a connect packet is built; remembers the target
//          and restores the original platform_user_id when an episode ends
//-----------------------------------------------------------------------------
void CL_AccountHold_NoteVoluntaryDisconnect()
{
	if (IsDedicated() || !g_pClientState)
		return;

	const int nSignonState = static_cast<int>(g_pClientState->GetSignonState());
	std::lock_guard<std::mutex> lock(s_AccountHoldMutex);
	if (nSignonState >= CAccountHoldEpisode::SIGNON_CONNECTED || s_AccountHold.ConnectPacketSent())
		s_AccountHold.NoteLostConnection(GetTickCount64());
}

void CL_AccountHold_SetServerIdentity(const char* const pszServerKey)
{
	if (IsDedicated())
		return;

	std::lock_guard<std::mutex> lock(s_AccountHoldMutex);
	s_AccountHold.SetServerIdentity(pszServerKey);
}

void CL_AccountHold_OnConnectPacket(const netadr_t& target)
{
	if (!IsDedicated())
	{
		target.ToString(s_szLastConnectTarget, sizeof(s_szLastConnectTarget));

		bool bEpisodeEnded = false;
		std::string svDerived;
		std::string svOriginal;
		{
			std::lock_guard<std::mutex> lock(s_AccountHoldMutex);
			bEpisodeEnded = s_AccountHold.BeginConnectAttempt(&target, GetTickCount64());
			if (bEpisodeEnded)
			{
				svDerived = s_AccountHold.DerivedId();
				svOriginal = s_AccountHold.OriginalId();
			}
		}

		if (bEpisodeEnded)
		{
			ConVar* const pPlatformUserId = g_pCVar ? g_pCVar->FindVar("platform_user_id") : nullptr;
			const char* const pszCurrent = pPlatformUserId ? pPlatformUserId->GetString() : nullptr;

			if (pPlatformUserId && pszCurrent && svDerived == pszCurrent)
			{
				pPlatformUserId->SetValue(svOriginal.c_str());
				Msg(eDLL_T::CLIENT, "R1Delta: account hold episode over, platform_user_id is back to \"%s\".\n",
					svOriginal.c_str());
			}
			else
			{
				Msg(eDLL_T::CLIENT, "R1Delta: account hold episode over; platform_user_id was changed meanwhile (\"%s\"), left as it is.\n",
					pszCurrent ? pszCurrent : "");
			}
		}
	}
}

//-----------------------------------------------------------------------------
// Purpose: true when the caller passed text from outside as the format
//          (S2C_CONNREJECT reason, 'disconnect' arguments)
//-----------------------------------------------------------------------------
static bool COM_IsConnRejectCaller(const void* const pReturnAddress)
{
	return pReturnAddress == g_pExplainDisconnection_ConnRejectCall.Offset(CALL_REL32_SIZE).RCast<const void*>();
}

static bool COM_IsRemoteTextCaller(const void* const pReturnAddress)
{
	return COM_IsConnRejectCaller(pReturnAddress)
		|| pReturnAddress == g_pExplainDisconnection_DisconnectCmdCall.Offset(CALL_REL32_SIZE).RCast<const void*>();
}

//-----------------------------------------------------------------------------
// Purpose: sees every disconnect and refusal reason the client reports
//-----------------------------------------------------------------------------
// Native variadic ABI: MSVC cannot convert a variadic lambda to a function pointer.
static void(*v_COM_ExplainDisconnection)(bool bPrint, const char* pszFormat, ...);
void COM_ExplainDisconnection(bool bPrint, const char* pszFormat, ...)
{
	const void* const pRetAddr = _ReturnAddress();
	char szReason[DISCONNECT_REASON_SIZE];
	const char* const pszText = pszFormat ? pszFormat : "";

	if (COM_IsRemoteTextCaller(pRetAddr) && !Sec_GuardDisabled(SEC_GUARD_DISCONNECT_FORMAT))
	{
		if (strchr(pszText, '%'))
			Sec_Refused(SEC_GUARD_DISCONNECT_FORMAT, "disconnect reason with format directives shown as text: \"%.64s\"", pszText);

		strncpy_s(szReason, pszText, _TRUNCATE);
	}
	else
	{
		va_list args;
		va_start(args, pszFormat);
		vsnprintf(szReason, sizeof(szReason), pszText, args);
		va_end(args);
	}

	if (!IsDedicated())
	{
		const int nSignonState = static_cast<int>(g_pClientState->GetSignonState());

		char szDiag[DISCONNECT_DIAG_LINE_SIZE];
		_snprintf_s(
			szDiag,
			sizeof(szDiag),
			_TRUNCATE,
			"R1Delta: COM_ExplainDisconnection event=%d ret=%p localSignon=%d reason=\"%s\" format=\"%s\"\n",
			bPrint,
			pRetAddr,
			nSignonState,
			szReason,
			pszFormat ? pszFormat : "<null>");
		OutputDebugStringA(szDiag);
		CL_AppendDisconnectDiagnostic(szDiag);

		if (nSignonState >= 0 && nSignonState <= 1)
			CL_AppendUnansweredConnectDiagnostic(bPrint, nSignonState);

		if (CL_ReasonIsTimeout(szReason))
		{
			std::lock_guard<std::mutex> lock(s_AccountHoldMutex);
			s_AccountHold.NoteTimeout(nSignonState, GetTickCount64());
		}

		if (!COM_IsConnRejectCaller(pRetAddr) && CL_ReasonIsUserDisconnect(szReason))
			CL_AccountHold_NoteVoluntaryDisconnect();

		if (CL_ReasonIsHeldAccount(szReason))
			CL_RecoverFromHeldAccount(szReason);

		if (COM_IsConnRejectCaller(pRetAddr))
		{
			{
				std::lock_guard<std::mutex> lock(s_AccountHoldMutex);
				s_AccountHold.NoteConnectRejected();
			}
			bool bDownloading = false;
			std::string svExplanation;

			if (FastDL_ClientOnConnReject(szReason, bDownloading, svExplanation))
			{
				// The download dialog (cl_fastdl_dialog.cpp) shows what holds
				// the connect up; the raw directive is not for the player.
				if (bDownloading)
					return;

				strncpy_s(szReason, svExplanation.c_str(), _TRUNCATE);
			}
		}
	}

	v_COM_ExplainDisconnection(bPrint, "%s", szReason);
}

static void CL_AccountStatus_f(const CCommand& /*args*/)
{
	const ConVar* const pPlatformUserId = g_pCVar ? g_pCVar->FindVar("platform_user_id") : nullptr;
	const char* const pszCurrent = pPlatformUserId ? pPlatformUserId->GetString() : nullptr;

	int nAttempts = 0;
	uint64 nLastAttemptMs = 0;
	bool bActive = false;
	std::string svOriginal;
	std::string svServerKey;
	{
		std::lock_guard<std::mutex> lock(s_AccountHoldMutex);
		nAttempts = s_AccountHold.Attempts();
		nLastAttemptMs = s_AccountHold.LastAttemptMs();
		bActive = s_AccountHold.Active();
		svOriginal = s_AccountHold.OriginalId();
		svServerKey = s_AccountHold.ServerKey();
	}

	Msg(eDLL_T::CLIENT, "R1Delta account hold: enabled=%d hook=1 attempts=%d lastAttemptMs=%llu derived=%d platform_user_id=%s original=%s server=%s\n",
		CL_AccountHold_IsEnabled() ? 1 : 0,
		nAttempts,
		nLastAttemptMs,
		bActive ? 1 : 0,
		pszCurrent ? pszCurrent : "<null>",
		bActive ? svOriginal.c_str() : "-",
		svServerKey.empty() ? "-" : svServerKey.c_str());
}

void CL_AccountHold_Init(void)
{
	if (IsDedicated())
		return;

	s_pAccountHoldFix = new ConVar("delta_account_hold_fix", "1", FCVAR_ARCHIVE,
		"When the server refuses a join because it still holds our account id after a P2P timeout, rejoin with a derived id and retry (0 disables)");
	s_pAccountStatus = new ConCommand("delta_account_status", &CL_AccountStatus_f, "Account-hold recovery state", FCVAR_NONE);
}

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("engine.dll", VClientAccountHoldBindings, [](CModule&)
{
	g_pExplainDisconnection_ConnRejectCall = Module_CheckedRVA(g_EngineDll, 0x061137, "E8 B4 BA 10 00 E8 FF 65 FF FF 84 C0");
	g_pExplainDisconnection_DisconnectCmdCall = Module_CheckedRVA(g_EngineDll, 0x187121, "E8 CA 5A FE FF 33 D2 B1 01 48 83 C4 28");

});

DECLARE_HOOK(VClientAccountHold_v_COM_ExplainDisconnection, "engine.dll + 0x16CBF0 : 48 8B C4 48 89 50 10 4C 89 40 18 4C 89 48 20 53 55 57 48 81 EC 40 04 00", &v_COM_ExplainDisconnection, static_cast<decltype(v_COM_ExplainDisconnection)>(COM_ExplainDisconnection));

// The native CheckDLC only has flags for groups 1-3. The SDK checks groups
// 4-5 at connect and map transition boundaries instead.
DECLARE_HOOK(MapToDlcGroup,
	"engine.dll + 0x58910 : 48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 48 8B F9 48 8D 35 ?? ?? ?? ??",
	[](auto& hook, const char* pszMap) -> int
{
	const int nGroup = Dlc_GroupForMap(pszMap);
	if (nGroup > DLC_STOCK_GROUP_COUNT &&
		reinterpret_cast<uintp>(hook.ReturnAddress()) == g_EngineDll.GetModuleBase() + 0x140A02)
	{
		return 0;
	}
	return nGroup;
});
