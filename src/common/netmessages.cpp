//====== Copyright © 1996-2005, Valve Corporation, All rights reserved. =======//
//
// Purpose: Native message serialization and processing for the pinned TFO engine.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/memstd.h"
#include "common/netmessages.h"
#include "engine/net_chan.h"
#include "engine/net_ws.h"
#include "engine/server/sv_client.h"
#include "engine/server/sv_server.h"
#include "security/guard.h"
#include "security/message_policy.h"
#include "tier1/convar.h"
#include "core/init.h"
#include "engine/cvar_engine.h"
#include "game/shared/persistentdata.h"
#include "game/shared/persistentdata_client.h"
#include "game/shared/persistentdata_codec.h"
#include "game/shared/persistentdata_netmsg.h"
#include "game/shared/persistentdata_server.h"
#include "game/shared/persistentdata_slots.h"
#include "game/shared/persistentdata_store.h"
#include "game/shared/titan_insignia.h"
#include "game/shared/titan_insignia_wire.h"
#include "game/shared/script_sync_parity.h"
#include "game/shared/sound_script_check.h"
#include "tier1/cvar.h"

static bool (*NET_StringCmd__ReadFromBuffer)(NET_StringCmd*, bf_read*);
static bool (*NET_StringCmd__WriteToBuffer)(NET_StringCmd*, bf_write*);
static const char* (*NET_StringCmd__ToString)(const NET_StringCmd*);
static bool (*SVC_VoiceData__ReadFromBuffer)(SVC_VoiceData*, bf_read*);
static bool (*SVC_VoiceData__WriteToBuffer)(SVC_VoiceData*, bf_write*);
static const char* (*SVC_VoiceData__ToString)(const SVC_VoiceData*);
static bool (*CLC_Move__ReadFromBuffer)(CLC_Move*, bf_read*);
static bool (*CLC_Move__WriteToBuffer)(CLC_Move*, bf_write*);
static bool (*Base_CmdKeyValues__ReadFromBuffer)(Base_CmdKeyValues*, bf_read*);
static bool (*CLC_CmdKeyValues__Process)(CLC_CmdKeyValues*);
static bool (*SVC_Menu__ReadFromBuffer)(SVC_Menu*, bf_read*);
static bool (*SVC_Playlists__ReadFromBuffer)(SVC_Playlists*, bf_read*);
static bool (*CLC_Screenshot__ReadFromBuffer)(CLC_Screenshot*, bf_read*);
static bool (*SVC_RequestScreenshot__Process)(SVC_RequestScreenshot*);
static int (*CNetMessage__GetHeaderBits)(const CNetMessage*);
static int (*SVC_VoiceData__GetFixedBits)(const SVC_VoiceData*);
static bool (*NET_SetConVar__WriteToBuffer)(NET_SetConVar*, bf_write*);
static bool (*NET_SetConVar__ReadFromBuffer)(NET_SetConVar*, bf_read*);
static int (*CUtlVector_NetMessageCvar__AddToTail)(CUtlVector<NET_SetConVar::cvar_t>*, const NET_SetConVar::cvar_t*);

template<>
int CUtlVector<NET_SetConVar::cvar_t>::AddToTail(const NET_SetConVar::cvar_t& src)
{
	return CUtlVector_NetMessageCvar__AddToTail(this, &src);
}

INetMessage::~INetMessage() = default;
CNetMessage::~CNetMessage() = default;

bool CNetMessage::IsReplayRecorded() const
{
	return m_bReplayRecorded;
}

bool CNetMessage::Process()
{
	return false;
}

NET_StringCmd::~NET_StringCmd() = default;

bool NET_StringCmd::Process()
{
	return m_pMessageHandler->ProcessStringCmd(this);
}

bool NET_StringCmd::ReadFromBuffer(bf_read* pBuffer)
{
	return NET_StringCmd__ReadFromBuffer(this, pBuffer);
}

bool NET_StringCmd::WriteToBuffer(bf_write* pBuffer)
{
	return NET_StringCmd__WriteToBuffer(this, pBuffer);
}

int NET_StringCmd::GetType() const
{
	return net_StringCmd;
}

const char* NET_StringCmd::GetName() const
{
	return "net_StringCmd";
}

const char* NET_StringCmd::ToString() const
{
	return NET_StringCmd__ToString(this);
}

size_t NET_StringCmd::GetSize() const
{
	return sizeof(*this);
}

SVC_VoiceData::~SVC_VoiceData() = default;

bool SVC_VoiceData::Process()
{
	return m_pMessageHandler->ProcessVoiceData(this);
}

bool SVC_VoiceData::ReadFromBuffer(bf_read* pBuffer)
{
	return SVC_VoiceData__ReadFromBuffer(this, pBuffer);
}

bool SVC_VoiceData::WriteToBuffer(bf_write* pBuffer)
{
	return SVC_VoiceData__WriteToBuffer(this, pBuffer);
}

int SVC_VoiceData::GetType() const
{
	return svc_VoiceData;
}

const char* SVC_VoiceData::GetName() const
{
	return "svc_VoiceData";
}

const char* SVC_VoiceData::ToString() const
{
	return SVC_VoiceData__ToString(this);
}

size_t SVC_VoiceData::GetSize() const
{
	return sizeof(*this);
}

// Stock header (CLC_Move::WriteToBuffer 0x206F30): 4 bits new commands,
// 3 bits backup commands, 16 bits length.
constexpr int STOCK_NEW_COMMAND_BITS = 4;
constexpr int STOCK_BACKUP_COMMAND_BITS = 3;
constexpr int STOCK_MAX_NEW_COMMANDS = (1 << STOCK_NEW_COMMAND_BITS) - 1;
constexpr int STOCK_MAX_BACKUP_COMMANDS = (1 << STOCK_BACKUP_COMMAND_BITS) - 1;

// Wide header.
constexpr int WIDE_MARKER_BITS = 7;
constexpr int WIDE_NEW_COMMAND_BITS = 6;
constexpr int WIDE_BACKUP_COMMAND_BITS = 4;
constexpr int MOVE_LENGTH_BITS = 16;

// With net_secure 1 the client writes the stock header whenever the counts
// fit it.
constexpr int NET_SECURE_STOCK_HEADER = 1;

//-----------------------------------------------------------------------------
// Purpose: reads a move message with the wide or the stock header
// Input  : *pBuffer - the packet reader, at the message body
// Output : false when the message overran the packet
//-----------------------------------------------------------------------------
bool CLC_Move::ReadFromBuffer(CLC_Move* const pMessage, bf_read* pBuffer)
{
	bf_read reader = *pBuffer;

	if (reader.ReadUBitLong(WIDE_MARKER_BITS) != 0)
		return CLC_Move__ReadFromBuffer(pMessage, pBuffer);

	pMessage->m_nNewCommands = static_cast<int>(reader.ReadUBitLong(WIDE_NEW_COMMAND_BITS));
	pMessage->m_nBackupCommands = static_cast<int>(reader.ReadUBitLong(WIDE_BACKUP_COMMAND_BITS));
	pMessage->m_nLength = 0;
	reader.ReadBits(&pMessage->m_nLength, MOVE_LENGTH_BITS);

	// The message keeps a reader positioned at its payload, the packet
	// reader moves past it.
	*pBuffer = reader;
	pMessage->m_DataIn = reader;
	if (pMessage->m_nLength > 0 && !pBuffer->IsOverflowed())
		pBuffer->Seek(pBuffer->GetNumBitsRead() + pMessage->m_nLength);

	return !pBuffer->m_bOverflow;
}

//-----------------------------------------------------------------------------
// Purpose: whether the stock header was requested (net_secure 1)
//-----------------------------------------------------------------------------
static bool Move_StockHeaderRequested(void)
{
	static const ConVar* const s_pNetSecureVar = g_pCVar->FindVar("net_secure");
	return s_pNetSecureVar && s_pNetSecureVar->GetInt() == NET_SECURE_STOCK_HEADER;
}

//-----------------------------------------------------------------------------
// Purpose: writes a move message with the wide header, or with the stock one
//          when net_secure is 1 and the counts fit it
// Input  : *pBuffer - the packet writer (commands are in m_DataOut)
// Output : false when the packet overflowed
//-----------------------------------------------------------------------------
bool CLC_Move::WriteToBuffer(CLC_Move* const pMessage, bf_write* pBuffer)
{
	const bool bFitsStockHeader =
		pMessage->m_nNewCommands >= 0 && pMessage->m_nNewCommands <= STOCK_MAX_NEW_COMMANDS &&
		pMessage->m_nBackupCommands >= 0 && pMessage->m_nBackupCommands <= STOCK_MAX_BACKUP_COMMANDS;

	if (bFitsStockHeader && Move_StockHeaderRequested())
		return CLC_Move__WriteToBuffer(pMessage, pBuffer);

	pMessage->m_nLength = pMessage->m_DataOut.GetNumBitsWritten();

	pBuffer->WriteUBitLong(0, WIDE_MARKER_BITS);
	pBuffer->WriteUBitLong(static_cast<unsigned int>(pMessage->m_nNewCommands), WIDE_NEW_COMMAND_BITS);
	pBuffer->WriteUBitLong(static_cast<unsigned int>(pMessage->m_nBackupCommands), WIDE_BACKUP_COMMAND_BITS);
	pBuffer->WriteUBitLong(static_cast<unsigned int>(pMessage->m_nLength), MOVE_LENGTH_BITS);

	return pBuffer->WriteBits(pMessage->m_DataOut.GetBasePointer(), pMessage->m_nLength);
}

///////////////////////////////////////////////////////////////////////////////
DECLARE_HOOK(VSendMove_CLC_Move__ReadFromBuffer, "engine.dll + 0x207000 : 48 89 54 24 10 48 89 4C 24 08 56 57 48 81 EC C8 00 00 00 C7 44 24 20 04", &CLC_Move__ReadFromBuffer, static_cast<decltype(CLC_Move__ReadFromBuffer)>(&CLC_Move::ReadFromBuffer));

DECLARE_HOOK(VSendMove_CLC_Move__WriteToBuffer, "engine.dll + 0x206F30 : 48 89 54 24 10 48 89 4C 24 08 48 83 EC 48 48 8B 44 24 50 48 83 C0 70 48", &CLC_Move__WriteToBuffer, static_cast<decltype(CLC_Move__WriteToBuffer)>(&CLC_Move::WriteToBuffer));

static constexpr const char* SEC_GUARD_CMDKEYVALUES = "cmdkeyvalues";
static constexpr const char* SEC_GUARD_SVC_MENU = "svc_menu";

// Base_CmdKeyValues: 32-bit byte count of the binary KeyValues.
constexpr int CMDKEYVALUES_LENGTH_BITS = 32;

// SVC_Menu: 16-bit menu type, 16-bit byte count.
constexpr int SVC_MENU_FIELD_BITS = 16;

// The CLC_CmdKeyValues whose reader just skipped its bytes; its Process
// (next on the same thread) refuses it.
static thread_local const Base_CmdKeyValues* g_pRefusedClientKeyValues = nullptr;

//-----------------------------------------------------------------------------
// Purpose: CLC_CmdKeyValues / SVC_CmdKeyValues reader: the length-prefixed
//          bytes are skipped, never parsed
// Output : false when the length lies outside the message
//-----------------------------------------------------------------------------
bool Base_CmdKeyValues::ReadFromBuffer(Base_CmdKeyValues* const pMessage, bf_read* pBuffer)
{
	if (Sec_GuardDisabled(SEC_GUARD_CMDKEYVALUES))
		return Base_CmdKeyValues__ReadFromBuffer(pMessage, pBuffer);

	const bool bFromClient = pMessage->GetType() == clc_CmdKeyValues;
	const int32 nLength = static_cast<int32>(pBuffer->ReadUBitLong(CMDKEYVALUES_LENGTH_BITS));
	const int64 nPosition = pBuffer->GetNumBitsRead();
	const int64 nBitsLeft = pBuffer->GetNumBitsLeft();

	if (pBuffer->IsOverflowed() || nLength < 0 || nLength > nBitsLeft / SEC_BITS_PER_BYTE)
	{
		pBuffer->SetOverflowFlag();
		Sec_Refused(SEC_GUARD_CMDKEYVALUES, "%s KeyValues length %d outside the message", bFromClient ? "client" : "server", nLength);
		return false;
	}

	if (!pBuffer->Seek(nPosition + static_cast<int64>(nLength) * SEC_BITS_PER_BYTE) || pBuffer->IsOverflowed())
	{
		Sec_Refused(SEC_GUARD_CMDKEYVALUES, "%s KeyValues length %d outside the message", bFromClient ? "client" : "server", nLength);
		return false;
	}

	if (bFromClient)
		g_pRefusedClientKeyValues = pMessage;

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: a client's KeyValues message on the server: refused, the client
//          is disconnected
//-----------------------------------------------------------------------------
bool CLC_CmdKeyValues::Process(CLC_CmdKeyValues* const pMessage)
{
	if (g_pRefusedClientKeyValues != pMessage)
		return CLC_CmdKeyValues__Process(pMessage);

	g_pRefusedClientKeyValues = nullptr;
	Sec_Refused(SEC_GUARD_CMDKEYVALUES, "KeyValues message from a client");
	if (CNetChan* const pChannel = pMessage->GetNetChannel())
		pChannel->AbortMessageProcessing("KeyValues messages are not accepted");
	return false;
}

//-----------------------------------------------------------------------------
// Purpose: SVC_Menu reader: the menu is skipped and refused
// Output : false (the message is dropped)
//-----------------------------------------------------------------------------
bool SVC_Menu::ReadFromBuffer(SVC_Menu* const pMessage, bf_read* pBuffer)
{
	if (Sec_GuardDisabled(SEC_GUARD_SVC_MENU))
		return SVC_Menu__ReadFromBuffer(pMessage, pBuffer);

	uint32 nType = 0;
	uint32 nLength = 0;
	pBuffer->ReadBits(&nType, SVC_MENU_FIELD_BITS);
	pBuffer->ReadBits(&nLength, SVC_MENU_FIELD_BITS);

	if (!pBuffer->IsOverflowed() && nLength <= pBuffer->GetNumBitsLeft() / SEC_BITS_PER_BYTE)
		pBuffer->Seek(pBuffer->GetNumBitsRead() + static_cast<int64>(nLength) * SEC_BITS_PER_BYTE);
	else
		pBuffer->SetOverflowFlag();

	Sec_Refused(SEC_GUARD_SVC_MENU, "server menu (type %u, %u bytes) refused", nType, nLength);
	pBuffer->m_bOverflow = true;
	return false;
}

///////////////////////////////////////////////////////////////////////////////
DECLARE_HOOK(VSecCmdKeyValues_Base_CmdKeyValues__ReadFromBuffer, "engine.dll + 0x20C700 : 48 89 54 24 10 48 89 4C 24 08 55 48 81 EC F0 00 00 00 48 8D 6C 24 30", &Base_CmdKeyValues__ReadFromBuffer, static_cast<decltype(Base_CmdKeyValues__ReadFromBuffer)>(&Base_CmdKeyValues::ReadFromBuffer));

DECLARE_HOOK(VSecCmdKeyValues_CLC_CmdKeyValues__Process, "engine.dll + 0x205A00 : 48 8B D1 48 8B 49 20 48 8B 01 48 FF 60 78", &CLC_CmdKeyValues__Process, static_cast<decltype(CLC_CmdKeyValues__Process)>(&CLC_CmdKeyValues::Process));

DECLARE_HOOK(VSecCmdKeyValues_SVC_Menu__ReadFromBuffer, "engine.dll + 0x223010 : 48 89 54 24 10 48 89 4C 24 08 48 81 EC 08 01 00 00 48 C7 84 24 90 00 00", &SVC_Menu__ReadFromBuffer, static_cast<decltype(SVC_Menu__ReadFromBuffer)>(&SVC_Menu::ReadFromBuffer));

static constexpr const char* SEC_GUARD_SIGNONSTATE = "signonstate_reader";

static bool (*NET_SignonState__ReadFromBuffer)(NET_SignonState*, bf_read*);
static bool (*NET_SignonState__Process)(NET_SignonState*);

// The NET_SignonState whose reader just skipped it, and why; its Process
// (next on the same thread) disconnects the sender.
static thread_local const NET_SignonState* g_pRefusedSignonState = nullptr;
static thread_local const char* g_pszRefusedSignonStateReason = nullptr;

//-----------------------------------------------------------------------------
// Purpose: NET_SignonState reader. A payload the stock reader would stop the
//          game on (a map or game mode name above 32 characters, a negative
//          block size) is skipped and refused in Process instead.
// Output : the stock reader's result, true for a skipped payload, false when
//          the payload runs past the message
//-----------------------------------------------------------------------------
bool NET_SignonState::ReadFromBuffer(NET_SignonState* const pMessage, bf_read* pBuffer)
{
	g_pRefusedSignonState = nullptr;

	if (Sec_GuardDisabled(SEC_GUARD_SIGNONSTATE))
		return NET_SignonState__ReadFromBuffer(pMessage, pBuffer);

	CSecBitReader reader(*pBuffer);
	const char* const pszReason = Sec_CheckSignonState(reader);
	if (!pszReason)
		return NET_SignonState__ReadFromBuffer(pMessage, pBuffer);

	Sec_Refused(SEC_GUARD_SIGNONSTATE, "signon state refused: %s", pszReason);

	if (reader.IsOverflowed() || !pBuffer->Seek(static_cast<int64>(reader.GetNumBitsRead())) || pBuffer->IsOverflowed())
	{
		pBuffer->SetOverflowFlag();
		return false;
	}

	g_pRefusedSignonState = pMessage;
	g_pszRefusedSignonStateReason = pszReason;
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: a refused NET_SignonState: the peer is disconnected
//-----------------------------------------------------------------------------
bool NET_SignonState::Process(NET_SignonState* const pMessage)
{
	if (g_pRefusedSignonState != pMessage)
		return NET_SignonState__Process(pMessage);

	g_pRefusedSignonState = nullptr;

	char szDisconnect[128];
	snprintf(szDisconnect, sizeof(szDisconnect), "malformed signon state (%s)", g_pszRefusedSignonStateReason);
	if (CNetChan* const pChannel = pMessage->GetNetChannel())
		pChannel->AbortMessageProcessing(szDisconnect);
	return false;
}

///////////////////////////////////////////////////////////////////////////////
DECLARE_HOOK(VSecSignonState_NET_SignonState__ReadFromBuffer, "engine.dll + 0x211110 : 48 89 54 24 10 48 89 4C 24 08 48 81 EC 98 01 00 00 C7 44 24 38 08 00 00 00", &NET_SignonState__ReadFromBuffer, static_cast<decltype(NET_SignonState__ReadFromBuffer)>(&NET_SignonState::ReadFromBuffer));

DECLARE_HOOK(VSecSignonState_NET_SignonState__Process, "engine.dll + 0x05BB20 : 48 8B D1 48 8B 49 18 48 8B 01 48 FF 60 18", &NET_SignonState__Process, static_cast<decltype(NET_SignonState__Process)>(&NET_SignonState::Process));

static constexpr const char* SEC_GUARD_PLAYLISTS_READER = "playlists_reader";
// SVC_Playlists header: compressed flag, compressed size, uncompressed size.
constexpr int PLAYLISTS_FLAG_BITS = 1;
constexpr int PLAYLISTS_SIZE_BITS = 32;

// Room for the NUL the playlist parser needs after the text.
constexpr size_t PLAYLISTS_TERMINATOR_BYTES = 1;

//-----------------------------------------------------------------------------
// Purpose: refuses the message: no text, and the reader fails so the read
//          wrapper drops it
//-----------------------------------------------------------------------------
bool SVC_Playlists::RefuseRead(bf_read* const pBuffer, const char* const pszReason,
	const int32 nCompressedSize, const int32 nUncompressedSize)
{
	Sec_Refused(SEC_GUARD_PLAYLISTS_READER, "%s (compressed %d, uncompressed %d)", pszReason, nCompressedSize, nUncompressedSize);

	m_pData = nullptr;
	m_nDataSize = 0;
	pBuffer->SetOverflowFlag();
	return false;
}

//-----------------------------------------------------------------------------
// Purpose: SVC_Playlists reader with bounded sizes and a terminated text
// Input  : *pBuffer - the packet reader
// Output : false refuses the message
//-----------------------------------------------------------------------------
bool SVC_Playlists::ReadFromBuffer(SVC_Playlists* const pMessage, bf_read* pBuffer)
{
	if (Sec_GuardDisabled(SEC_GUARD_PLAYLISTS_READER))
		return SVC_Playlists__ReadFromBuffer(pMessage, pBuffer);

	const bool bCompressed = pBuffer->ReadUBitLong(PLAYLISTS_FLAG_BITS) != 0;
	const int32 nCompressedSize = static_cast<int32>(pBuffer->ReadUBitLong(PLAYLISTS_SIZE_BITS));
	const int32 nUncompressedSize = static_cast<int32>(pBuffer->ReadUBitLong(PLAYLISTS_SIZE_BITS));

	const size_t nBitsLeft = static_cast<size_t>(std::max<int64>(pBuffer->GetNumBitsLeft(), 0));
	const char* const pszReason = pBuffer->m_bOverflow ? "message ends inside the sizes"
		: Sec_CheckPlaylistSizes(nCompressedSize, nUncompressedSize, nBitsLeft);

	if (pszReason)
		return pMessage->RefuseRead(pBuffer, pszReason, nCompressedSize, nUncompressedSize);

	char* const pSource = static_cast<char*>(v_EngineMalloc(static_cast<size_t>(nCompressedSize) + PLAYLISTS_TERMINATOR_BYTES));
	if (!pSource)
		return pMessage->RefuseRead(pBuffer, "out of memory", nCompressedSize, nUncompressedSize);

	pBuffer->ReadBytes(pSource, nCompressedSize);

	if (!bCompressed)
	{
		pSource[nCompressedSize] = '\0';
		pMessage->m_pData = pSource;
		pMessage->m_nDataSize = nCompressedSize;
		return !pBuffer->m_bOverflow;
	}

	char* const pText = static_cast<char*>(v_EngineMalloc(static_cast<size_t>(nUncompressedSize) + PLAYLISTS_TERMINATOR_BYTES));
	size_t nTextSize = static_cast<size_t>(nUncompressedSize);

	if (!pText || !v_NET_BufferToBufferDecompress(pText, &nTextSize, pSource, static_cast<size_t>(nCompressedSize)) || nTextSize > static_cast<size_t>(nUncompressedSize))
	{
		v_EngineFree(pText);
		v_EngineFree(pSource);
		return pMessage->RefuseRead(pBuffer, "decompression failed", nCompressedSize, nUncompressedSize);
	}

	v_EngineFree(pSource);

	pText[nTextSize] = '\0';
	pMessage->m_pData = pText;
	pMessage->m_nDataSize = nUncompressedSize;
	return !pBuffer->m_bOverflow;
}

///////////////////////////////////////////////////////////////////////////////
DECLARE_HOOK(VSecPlaylists_SVC_Playlists__ReadFromBuffer, "engine.dll + 0x2193B0 : 48 89 54 24 10 48 89 4C 24 08 48 81 EC A8 00 00 00 48 8B 84 24 B8 00 00", &SVC_Playlists__ReadFromBuffer, static_cast<decltype(SVC_Playlists__ReadFromBuffer)>(&SVC_Playlists::ReadFromBuffer));

static constexpr const char* SEC_GUARD_SERVER_SCREENSHOT = "server_screenshot";

static ConVar cl_allow_server_screenshots("cl_allow_server_screenshots", "0", FCVAR_ARCHIVE,
	"Let the server you are connected to take a screenshot of your game (SVC_RequestScreenshot); 0 ignores its requests.");

//-----------------------------------------------------------------------------
// Purpose: a server's screenshot request, taken only with the opt-in
// Output : true (an ignored request is not an error)
//-----------------------------------------------------------------------------
bool SVC_RequestScreenshot::Process(SVC_RequestScreenshot* const pMessage)
{
	if (cl_allow_server_screenshots.GetBool() || Sec_GuardDisabled(SEC_GUARD_SERVER_SCREENSHOT))
		return SVC_RequestScreenshot__Process(pMessage);

	Sec_Refused(SEC_GUARD_SERVER_SCREENSHOT, "screenshot request from the server ignored (cl_allow_server_screenshots 0)");
	return true;
}

///////////////////////////////////////////////////////////////////////////////
DECLARE_HOOK(VSecScreenshot_SVC_RequestScreenshot__Process, "engine.dll + 0x05CCE0 : 48 83 EC 28 48 8B D1 4C 8D 05 ?? ?? ?? ?? 48 8B 49 18 48 8B 01 49 3B C0", &SVC_RequestScreenshot__Process, static_cast<decltype(SVC_RequestScreenshot__Process)>(&SVC_RequestScreenshot::Process));

constexpr const char* SEC_GUARD_CLC_SCREENSHOT = "clc_screenshot";

//-----------------------------------------------------------------------------
// Purpose: refuses the message: nothing is read, the buffer is marked
//          overflowed so the message loop drops the sender
//-----------------------------------------------------------------------------
bool CLC_Screenshot::ReadFromBuffer(CLC_Screenshot* const pMessage, bf_read* pBuffer)
{
	if (Sec_GuardDisabled(SEC_GUARD_CLC_SCREENSHOT))
		return CLC_Screenshot__ReadFromBuffer(pMessage, pBuffer);

	Sec_Refused(SEC_GUARD_CLC_SCREENSHOT, "CLC_Screenshot from a client (no server requests screenshots); sender dropped");
	pBuffer->m_bOverflow = true;
	return false;
}

///////////////////////////////////////////////////////////////////////////////
DECLARE_HOOK(VSecClcScreenshot_CLC_Screenshot__ReadFromBuffer, "engine.dll + 0x2259B0 : 48 89 54 24 10 48 89 4C 24 08 56 57 48 81 EC D8 00 00 00", &CLC_Screenshot__ReadFromBuffer, static_cast<decltype(CLC_Screenshot__ReadFromBuffer)>(&CLC_Screenshot::ReadFromBuffer));

// Count byte that announces a UBitVar count.
constexpr uint8 NETMSG_EXTENDED_COUNT = 0xFF;

// Largest entry count a reader accepts.
constexpr uint32 NETMSG_MAX_CONVARS = 4096 * 4;

//-----------------------------------------------------------------------------
// Purpose: replaces the entries of a message
//-----------------------------------------------------------------------------
static void NetMessage_SetConVars(NET_SetConVar* const pMsg, const std::vector<NET_SetConVar::cvar_t>& entries)
{
	pMsg->m_ConVars.RemoveAll();

	for (const NET_SetConVar::cvar_t& entry : entries)
		pMsg->m_ConVars.AddToTail(entry);
}

static bool NetMessage_MakeEntry(const char* const pszName, const char* const pszValue, NET_SetConVar::cvar_t& entry)
{
	entry = {};
	return strcpy_s(entry.name, pszName) == 0 && strcpy_s(entry.value, pszValue) == 0;
}

// Normalize renamed weapon tokens before validating the active schema.
static void NetMessage_NormalizeRenamedNames(char* const pszBuffer, const size_t nCapacity)
{
	string svRenamed;
	if (!PersistentDataStore::RenameTokens(std::string_view(pszBuffer, strnlen(pszBuffer, nCapacity)), svRenamed)
		|| svRenamed.size() >= nCapacity)
		return;
	memcpy(pszBuffer, svRenamed.c_str(), svRenamed.size() + 1);
}

static void NetMessage_NormalizeEntry(NET_SetConVar::cvar_t& entry)
{
	NetMessage_NormalizeRenamedNames(entry.name + PDATA_CONVAR_PREFIX_LENGTH, sizeof(entry.name) - PDATA_CONVAR_PREFIX_LENGTH);
	NetMessage_NormalizeRenamedNames(entry.value, sizeof(entry.value));
}

static bool NetMessage_IsSchemaValidEntry(const NET_SetConVar::cvar_t& entry)
{
	const char* const pszKey = entry.name + PDATA_CONVAR_PREFIX_LENGTH;

	return PData_IsValidUserInfo(pszKey) && PData_IsValidUserInfo(entry.value)
		&& PDef_IsValidKeyAndValue(pszKey, entry.value);
}

static void NetMessage_WarnDroppedEntry(const char* const pszKey, const char* const pszValue)
{
	static int s_nBudget = 32;

	if (s_nBudget <= 0)
		return;

	--s_nBudget;
	Warning(eDLL_T::ENGINE, "R1Delta: packed decode dropped persistent data entry that fails the active schema: key=%s value=%s\n",
		pszKey, pszValue);
}

//-----------------------------------------------------------------------------
// Purpose: server player slot of the client a message came from, -1 when the
//          receiver is the client state
//-----------------------------------------------------------------------------
static int NetMessage_ServerSlotFromHandler(const void* const pHandler)
{
	const int nMaxClients = PData_ServerMaxClients();

	if (!pHandler || nMaxClients <= 0)
		return -1;

	const uintp nHandler = reinterpret_cast<uintp>(pHandler);
	const uintp nFirst = reinterpret_cast<uintp>(MaxPlayers_GetGameClients());

	if (nHandler < nFirst || nHandler >= nFirst + sizeof(CGameClient) * static_cast<size_t>(nMaxClients))
		return -1;

	return static_cast<int>((nHandler - nFirst) / sizeof(CGameClient));
}

//-----------------------------------------------------------------------------
// Purpose: writes a NET_SetConVar; the packed persistent data payload
//          replaces the '__ <key>' entries
//-----------------------------------------------------------------------------
bool NET_SetConVar::WriteToBuffer(NET_SetConVar* const pMessage, bf_write* pBuffer)
{
	if (PData_ClientIsNoSend())
	{
		pBuffer->WriteUBitLong(0, 8);
		return !pBuffer->m_bOverflow;
	}

	std::vector<NET_SetConVar::cvar_t> entries(pMessage->m_ConVars.begin(), pMessage->m_ConVars.end());

	// The client's signon message carries the sound script marker; its bucket
	// hashes ride along, and a new signon restarts the script sync check.
	bool bCarriesMarker = false;
	for (const NET_SetConVar::cvar_t& entry : entries)
	{
		if (strcmp(entry.name, SOUNDSCRIPT_MARKER_CONVAR) == 0)
		{
			bCarriesMarker = true;
			break;
		}
	}

	SoundScriptUploadChunk_t chunks[SOUNDSCRIPT_UPLOAD_CHUNKS];
	const int nChunkCount = SoundScriptCheck_ClientUploadChunks(bCarriesMarker, chunks);

	if (bCarriesMarker)
		ScriptSyncParity_ClientSignon();

	for (int i = 0; i < nChunkCount; ++i)
	{
		NET_SetConVar::cvar_t entry;
		if (NetMessage_MakeEntry(chunks[i].name, chunks[i].value, entry))
			entries.push_back(entry);
	}

	// Custom Titan insignia uploads accompany the client's marker.
	if (!IsDedicated())
	{
		const char* pszInsigniaMarker = nullptr;
		for (const NET_SetConVar::cvar_t& entry : entries)
		{
			if (strcmp(entry.name, TitanInsignia::Wire::kMarkerConVar) == 0)
				pszInsigniaMarker = entry.value;
		}
		std::vector<std::string> insigniaChunks;
		TitanInsignia_ClientUploadChunks(pszInsigniaMarker, bCarriesMarker, insigniaChunks);
		for (const std::string& svChunk : insigniaChunks)
		{
			NET_SetConVar::cvar_t entry;
			if (NetMessage_MakeEntry(TitanInsignia::Wire::kUploadChunkConVar, svChunk.c_str(), entry))
				entries.push_back(entry);
		}
	}

	// Entries the active schema rejects (data of a mod that is not loaded)
	// stay in the store but are not sent; a server would reject them.
	std::vector<PersistentDataCodec::Entry> packed;
	std::vector<NET_SetConVar::cvar_t> plain;
	plain.reserve(entries.size());
	size_t nPersistentCount = 0;
	bool bHasMarker = false;

	for (const NET_SetConVar::cvar_t& entry : entries)
	{
		if (strcmp(entry.name, PDATA_FULL_SNAPSHOT_MARKER) == 0)
			bHasMarker = true;

		if (!PData_IsPersistentConVarName(entry.name))
		{
			plain.push_back(entry);
			continue;
		}

		++nPersistentCount;

		if (NetMessage_IsSchemaValidEntry(entry))
			packed.push_back({ entry.name + PDATA_CONVAR_PREFIX_LENGTH, entry.value });
	}

	if (!bHasMarker && !IsDedicated() && nPersistentCount > 0 && nPersistentCount >= PData_ClientConVarCount())
	{
		NET_SetConVar::cvar_t marker;
		if (NetMessage_MakeEntry(PDATA_FULL_SNAPSHOT_MARKER, "1", marker))
			plain.push_back(marker);
	}

	string svEncoded;
	if (!packed.empty() && !PersistentDataCodec::Encode(packed, svEncoded))
	{
		Warning(eDLL_T::ENGINE, "R1Delta: failed to pack %zu persistent data entries; they are not sent\n", packed.size());
		svEncoded.clear();
	}

	const uint32 nChunks = static_cast<uint32>((svEncoded.size() + PersistentDataCodec::ChunkSize - 1) / PersistentDataCodec::ChunkSize);
	const uint32 nCount = static_cast<uint32>(plain.size()) + nChunks;

	if (nCount < NETMSG_EXTENDED_COUNT)
	{
		pBuffer->WriteUBitLong(nCount, 8);
	}
	else
	{
		pBuffer->WriteUBitLong(NETMSG_EXTENDED_COUNT, 8);
		pBuffer->WriteUBitVar(nCount);
	}

	for (const NET_SetConVar::cvar_t& entry : plain)
	{
		pBuffer->WriteString(entry.name);
		pBuffer->WriteString(entry.value);
	}

	for (size_t nOffset = 0; nOffset < svEncoded.size(); nOffset += PersistentDataCodec::ChunkSize)
	{
		const size_t nLength = std::min(PersistentDataCodec::ChunkSize, svEncoded.size() - nOffset);
		char szChunk[PersistentDataCodec::ChunkSize + 1] = {};
		memcpy(szChunk, svEncoded.data() + nOffset, nLength);

		pBuffer->WriteString(PersistentDataCodec::WireName);
		pBuffer->WriteString(szChunk);
	}

	return !pBuffer->m_bOverflow;
}

//-----------------------------------------------------------------------------
// Purpose: reads a NET_SetConVar, unpacks persistent data and, on a server,
//          reconciles it with the slot's unacknowledged writes
//-----------------------------------------------------------------------------
bool NET_SetConVar::ReadFromBuffer(NET_SetConVar* const pMessage, bf_read* pBuffer)
{
	const uint32 nByteCount = pBuffer->ReadUBitLong(8);
	const uint32 nCount = nByteCount == NETMSG_EXTENDED_COUNT ? pBuffer->ReadUBitVar() : nByteCount;

	if (nCount > NETMSG_MAX_CONVARS)
	{
		Warning(eDLL_T::ENGINE, "Client sent too many ConVars %u\n", nCount);
		return false;
	}

	const int nSlot = NetMessage_ServerSlotFromHandler(pMessage->m_pMessageHandler);
	PersistentDataState::EntryList persistent;
	std::vector<NET_SetConVar::cvar_t> staged;
	staged.reserve(nCount);
	string svPacked;
	bool bSawPacked = false;
	bool bSawFullSnapshot = false;
	PersistentDataState::KeyList rejected;
	SoundScriptUpload_t soundScripts;
	TitanInsigniaUpload_t insignia;

	for (uint32 i = 0; i < nCount; i++)
	{
		NET_SetConVar::cvar_t entry = {};

		if (!pBuffer->ReadString(entry.name, sizeof(entry.name))
			|| !pBuffer->ReadString(entry.value, sizeof(entry.value)))
		{
			Warning(eDLL_T::ENGINE, "Failed to read convar %u/%u\n", i, nCount);
			return false;
		}

		if (soundScripts.Accept(entry.name, entry.value))
			continue;

		if (insignia.Accept(entry.name, entry.value))
			continue;

		if (strcmp(entry.name, PersistentDataCodec::WireName) == 0)
		{
			const size_t nChunkLength = strlen(entry.value);

			if (!nChunkLength || svPacked.size() > PersistentDataCodec::MaxEncodedSize
				|| PersistentDataCodec::MaxEncodedSize - svPacked.size() < nChunkLength)
			{
				Warning(eDLL_T::ENGINE, "Invalid packed persistent data chunk\n");
				return false;
			}

			bSawPacked = true;
			svPacked.append(entry.value, nChunkLength);
			continue;
		}

		if (strcmp(entry.name, PDATA_FULL_SNAPSHOT_MARKER) == 0)
		{
			bSawFullSnapshot = true;
			continue;
		}

		if (_stricmp(entry.name, "networkid_force") == 0)
			continue;

		const ConVar* const pVar = g_pCVar ? g_pCVar->FindVar(entry.name) : nullptr;
		const bool bServerSide = nSlot >= 0;

		// Dedicated servers do not load client.dll, so client-owned FCVAR_USERINFO
		// convars that server_local.dll reads via GetClientConVarValue (lagcomp,
		// prediction, language, etc.) are absent from g_pCVar.
		auto IsClientOnlyUserInfoVar = [](const char* const pszName) -> bool
		{
			static const char* const s_ClientUserInfoVars[] = {
				"cl_predict", "cl_predictweapons", "cl_lagcompensation",
				"cl_thirdperson", "english", "cl_interp", "cl_interp_ratio",
				"cl_interpolate", "cl_updaterate", "cl_cmdrate",
				"cl_autowepswitch", "closecaption", "cc_lang", "cl_language",
				"cl_spec_mode", "cl_showhelp", "fov_desired",
			};
			for (const char* const pszAllowed : s_ClientUserInfoVars)
				if (_stricmp(pszName, pszAllowed) == 0)
					return true;
			return false;
		};

		if (pVar)
		{
			if (!(pVar->IsFlagSet(FCVAR_USERINFO) || pVar->IsFlagSet(FCVAR_REPLICATED)))
			{
				Warning(eDLL_T::ENGINE, "Invalid userinfo convar (doesn't exist or missing FCVAR_USERINFO or FCVAR_REPLICATED flag): %s\n", entry.name);
				continue;
			}
		}
		else if (!((bServerSide || IsDedicated()) && IsClientOnlyUserInfoVar(entry.name)))
		{
			Warning(eDLL_T::ENGINE, "Invalid userinfo convar (doesn't exist or missing FCVAR_USERINFO or FCVAR_REPLICATED flag): %s\n", entry.name);
			continue;
		}

		// A server's value lands in the client's config file when the convar
		// is archived: no '"', ';' or line breaks.
		if (!bServerSide && !IsDedicated() && !SecConVar_AcceptReplicated(entry.name, entry.value))
			continue;

		staged.push_back(entry);
	}

	if (pBuffer->m_bOverflow)
		return false;

	if (bSawPacked)
	{
		std::vector<PersistentDataCodec::Entry> decoded;

		if (!PersistentDataCodec::Decode(svPacked, decoded))
		{
			Warning(eDLL_T::ENGINE, "Failed to decode packed persistent data payload\n");
			return false;
		}

		if (nSlot >= 0)
			persistent.reserve(decoded.size());
		for (const PersistentDataCodec::Entry& decodedEntry : decoded)
		{
			NET_SetConVar::cvar_t entry = {};
			const string svName = PDATA_CONVAR_PREFIX + decodedEntry.key;

			if (!NetMessage_MakeEntry(svName.c_str(), decodedEntry.value.c_str(), entry))
				return false;

			NetMessage_NormalizeEntry(entry);

			// One entry the server's schema does not know (a client side mod)
			// must not throw away the rest of the player's data.
			if (!NetMessage_IsSchemaValidEntry(entry))
			{
				NetMessage_WarnDroppedEntry(decodedEntry.key.c_str(), decodedEntry.value.c_str());
				if (PData_IsValidUserInfo(decodedEntry.key.c_str()))
					rejected.push_back(svName);
				continue;
			}
			// The server reads progression from the connection's mirror. Feeding
			// it to CBaseClient as userinfo too walks the whole KeyValues sibling
			// list for every key in a snapshot and every later acknowledgement.
			if (nSlot >= 0)
				persistent.emplace_back(entry.name, entry.value);
			else
				staged.push_back(entry);
		}
	}

	if (nSlot >= 0)
	{
		PData_ServerReconcileIncoming(nSlot, persistent, rejected,
			PersistentDataState::ClassifyReport(bSawFullSnapshot, soundScripts.m_bPresent));
		TitanInsignia_ServerReceive(nSlot, insignia, soundScripts.m_bPresent);
	}

	NetMessage_SetConVars(pMessage, staged);

	if (soundScripts.m_bPresent && nSlot >= 0)
	{
		SoundScriptCheck_ServerCheck(nSlot, soundScripts);
		ScriptSyncParity_ServerPush(nSlot);
	}

	return true;
}

ON_DLL_LOAD("engine.dll", NetSetConVarBindings, [](CModule&)
{
		Module_CheckedRVA(g_EngineDll, 0x90040, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 63 71 18 48 8B DA").GetPtr(CUtlVector_NetMessageCvar__AddToTail);
		LogFunAdr("CUtlVector<NET_SetConVar::cvar_t>::AddToTail", CUtlVector_NetMessageCvar__AddToTail);
});

DECLARE_HOOK(VPersistentNetWriteToBuffer, "engine.dll + 0x219DA0 : 48 89 54 24 10 48 89 4C 24 08 48 83 EC 48 48 8B 44 24 50 48 83 C0 20", &NET_SetConVar__WriteToBuffer, static_cast<decltype(NET_SetConVar__WriteToBuffer)>(&NET_SetConVar::WriteToBuffer));
DECLARE_HOOK(VPersistentNetReadFromBuffer, "engine.dll + 0x219E70 : 48 89 54 24 10 48 89 4C 24 08 48 81 EC 88 02 00 00 C7 44 24 30 08 00 00", &NET_SetConVar__ReadFromBuffer, static_cast<decltype(NET_SetConVar__ReadFromBuffer)>(&NET_SetConVar::ReadFromBuffer));

int CNetMessage::GetHeaderBits() const
{
	return CNetMessage__GetHeaderBits(this);
}

int SVC_VoiceData::GetFixedBits() const
{
	return SVC_VoiceData__GetFixedBits(this);
}

ON_DLL_LOAD("engine.dll", VSecVoiceBindings, [](CModule&)
{
	Module_CheckedRVA(g_EngineDll, 0x205D60, "48 89 4C 24 08 48 83 EC 48 C7 44 24 20 00 00 00 00 E8").GetPtr(CNetMessage__GetHeaderBits);
	Module_CheckedRVA(g_EngineDll, 0x214890, "48 89 4C 24 08 B8 59 00 00 00 C3").GetPtr(SVC_VoiceData__GetFixedBits);
	Module_CheckedRVA(g_EngineDll, 0x20CF70, "48 89 54 24 10 48 89 4C 24 08 48 83 EC 38 48 8B 44 24 40 48 83 C0 28").GetPtr(NET_StringCmd__ReadFromBuffer);
	Module_CheckedRVA(g_EngineDll, 0x20CF20, "48 89 54 24 10 48 89 4C 24 08 48 83 EC 38 48 8B 44 24 40 48 83 78 20 00").GetPtr(NET_StringCmd__WriteToBuffer);
	Module_CheckedRVA(g_EngineDll, 0x20CFC0, "48 89 4C 24 08 48 83 EC 38 48 8B 44 24 40 48 8B 00").GetPtr(NET_StringCmd__ToString);
	Module_CheckedRVA(g_EngineDll, 0x214920, "48 89 54 24 10 48 89 4C 24 08 56 57 48 81 EC 98 00 00 00").GetPtr(SVC_VoiceData__ReadFromBuffer);
	Module_CheckedRVA(g_EngineDll, 0x2148A0, "48 89 54 24 10 48 89 4C 24 08 48 83 EC 28 48 8B 44 24 30").GetPtr(SVC_VoiceData__WriteToBuffer);
	Module_CheckedRVA(g_EngineDll, 0x215100, "48 89 4C 24 08 48 83 EC 48 48 8B 44 24 50 8B 40 24").GetPtr(SVC_VoiceData__ToString);
	LogFunAdr("CNetMessage::GetHeaderBits", CNetMessage__GetHeaderBits);
	LogFunAdr("SVC_VoiceData::GetFixedBits", SVC_VoiceData__GetFixedBits);
	LogFunAdr("NET_StringCmd::ReadFromBuffer", NET_StringCmd__ReadFromBuffer);
	LogFunAdr("NET_StringCmd::WriteToBuffer", NET_StringCmd__WriteToBuffer);
	LogFunAdr("NET_StringCmd::ToString", NET_StringCmd__ToString);
	LogFunAdr("SVC_VoiceData::ReadFromBuffer", SVC_VoiceData__ReadFromBuffer);
	LogFunAdr("SVC_VoiceData::WriteToBuffer", SVC_VoiceData__WriteToBuffer);
	LogFunAdr("SVC_VoiceData::ToString", SVC_VoiceData__ToString);
});
