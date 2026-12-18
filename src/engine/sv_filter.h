//========= Copyright © 1996-2005, Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $Workfile:     $
// $Date:         $
//
//-----------------------------------------------------------------------------
// $Log: $
//
// $NoKeywords: $
//=============================================================================//
#if !defined( SV_FILTER_H )
#define SV_FILTER_H
#ifdef _WIN32
#pragma once
#endif

#include <string>
#include "tier1/utlvector.h"
#include "common/userid.h"
#include "ipuserfilter.h"
#include "tier1/netadr.h"

struct ns_address;
class IClient;

void Filter_Init( void );
void Filter_Shutdown( void );

bool Filter_ShouldDiscardID( unsigned int userid );
bool Filter_ShouldDiscard( const ns_address& adr );
void Filter_SendBan( const ns_address& adr );
const char *GetUserIDString( const USERID_t& id );

bool Filter_IsUserBanned( const USERID_t& userid );

extern CUtlVector< ipfilter_t > g_IPFilters;
extern CUtlVector< userfilter_t > g_UserFilters;

constexpr int USERID_TYPE_PLATFORM = 5;

struct UserFilter_t
{
	int      m_nIdType;          // USERID_t::idtype
	int      m_nPad;
	uint64 m_nPlatformUserId;  // USERID_TYPE_PLATFORM only
	uint32 m_nSteamUserIdLow;  // Native Steam ID payload; zero for platform IDs.
	uint32 m_nSteamUserIdHigh;
	float    m_flBanEndTime;     // realtime the ban ends, 0 = permanent
	float    m_flBanTime;        // duration in minutes, 0 = permanent
};
static_assert(sizeof(UserFilter_t) == 32);
static_assert(offsetof(UserFilter_t, m_nPlatformUserId) == 0x08);
static_assert(offsetof(UserFilter_t, m_nSteamUserIdLow) == 0x10);
static_assert(offsetof(UserFilter_t, m_nSteamUserIdHigh) == 0x14);
static_assert(offsetof(UserFilter_t, m_flBanEndTime) == 0x18);
static_assert(offsetof(UserFilter_t, m_flBanTime) == 0x1C);

//-----------------------------------------------------------------------------
// Element of the engine's IP ban list (g_IPFilters); IPv4 only. The octets
// are in memory order (first octet in the lowest byte).
//-----------------------------------------------------------------------------
struct IPFilter_t
{
	uint32 m_nMask;
	uint32 m_nCompare;
	float    m_flBanEndTime;     // realtime the ban ends, 0 = permanent
	float    m_flBanTime;        // duration in minutes, 0 = permanent
};
static_assert(sizeof(IPFilter_t) == 16);
static_assert(offsetof(IPFilter_t, m_nCompare) == 0x04);
static_assert(offsetof(IPFilter_t, m_flBanEndTime) == 0x08);
static_assert(offsetof(IPFilter_t, m_flBanTime) == 0x0C);


// Count and FNV-1a hash of a list's raw entries; tells whether a command
// changed the list.
struct BanListState_t
{
	int      m_nCount;
	uint64 m_nHash;

	bool operator!=(const BanListState_t& other) const { return m_nCount != other.m_nCount || m_nHash != other.m_nHash; }
};

// The engine's list length limit (its ban commands refuse to grow past it).
constexpr int BANLIST_MAX_ENTRIES = 0x8000;

BanListState_t BanList_GetUserState();
BanListState_t BanList_GetIPState();

// Writes permanent bans as executable cfg commands, with CRLF line endings
// and autosave disabled around replay. Atomic replacing moves prevent partial
// files; bAnnounce controls success messages only (errors always print).
bool BanList_WriteUserFile(bool bAnnounce);
bool BanList_WriteIPFile(bool bAnnounce);

// Saves only when the list changed and sv_banlist_autosave is enabled.
void BanList_AutosaveUsers(const BanListState_t& before);
void BanList_AutosaveIPs(const BanListState_t& before);

// Drops timed bans that have ended from both lists.
void BanList_PruneExpired();

// The id a user ban entry is listed and written as. False for entries the
// ban files cannot hold (ids the engine wrote itself), 'pszOut' then holds a
// description.
bool BanList_FormatUserId(const UserFilter_t& filter, char* const pszOut, const size_t nOutSize);

// Index of the platform_user_id's entry, -1 when it has none.
int BanList_FindPlatformUser(const uint64 nPlatformUserId);

// True when the platform_user_id has a ban that has not ended.
bool BanList_IsPlatformUserBanned(const uint64 nPlatformUserId);

// Adds a ban for the platform_user_id or updates its existing one. False
// when the list is full.
bool BanList_AddPlatformUser(const uint64 nPlatformUserId, const float flMinutes);

void BanList_RemoveUser(const int nIndex);
void BanList_RemoveIP(const int nIndex);

// Removes every entry of a list. False if the engine's list did not shrink.
bool BanList_RemoveAllUsers();
bool BanList_RemoveAllIPs();

// Turns an address argument into dotted IPv4: IPv4 text, an IPv6 address in
// brackets or not, IPv4-mapped IPv6 (::ffff:1.2.3.4) and ::1 (127.0.0.1).
// Quotes and surrounding whitespace are dropped. False for other addresses.
bool BanList_NormalizeIPArgument(const char* const pszInput, char* const pszOut, const size_t nOutSize);

// True when the IP ban list (with the engine's sv_filterban rule) refuses
// the address (engine netadr_t).
bool BanList_IsAddressBanned(const netadr_t* pAddress);

// Ban command arguments.
class CCommand;

// An all-digit argument of at most this many digits is a session userid
// (banid) or a list slot (removeid); a longer one is a unique id.
inline constexpr size_t BAN_SHORT_NUMBER_MAX_DIGITS = 7;

// True for a non-empty string of decimal digits.
bool BanList_IsDigits(const char* const pszText);

// A ban duration in minutes, >= 0; below 0.01 means permanent (0), the
// engine's rule.
bool BanList_ParseMinutes(const char* const pszText, float& flMinutes);

// A non-zero decimal uint64 (a platform_user_id).
bool BanList_ParseUniqueId(const char* const pszText, uint64& nId);

// Joins the arguments from 'nFirst' on without separators: the tokenizer
// splits an IPv6 address at its colons.
void BanList_JoinArgs(const CCommand& args, const int nFirst, char* const pszOut, const size_t nOutSize);

// "permanently" or "for <minutes> minutes", as the engine's ban event.
void BanList_FormatDuration(const float flMinutes, char* const pszOut, const size_t nOutSize);

// Dotted form of an IPFilter_t address or mask.
void BanList_FormatIPv4(const uint32 nAddress, char* const pszOut, const size_t nOutSize);

// Line above and below the entries of 'listip' and 'listid', as the original.
inline constexpr const char* BANLIST_LISTING_RULE = "------------------------------------";

// Minutes until a timed ban ends ('m_flBanEndTime' of an entry), not below 0.
float BanList_RemainingMinutes(const float flBanEndTime);

// Writes '<mod>\cfg\<file>' through a temporary file and a replacing move, so
// a reader never sees a partial file. Returns ERROR_SUCCESS or the Win32
// error; 'svPath' receives the full path.
unsigned long BanList_WriteCfgFileAtomic(const char* const pszFileName, const std::string& svContents, std::wstring& svPath);

// UTF-8 form of a path for console output.
std::string BanList_PathToUTF8(const std::wstring& svPath);

// The connected client with this userid, or the connected human client with
// this platform_user_id; null when there is none.
IClient* SV_FindClientByUserID(const int nUserID);
IClient* SV_FindClientByPlatformUserId(const uint64 nPlatformUserId);

/* ==== SV_FILTER ======================================================================================================================================================= */
// bool Filter_ShouldDiscard(const netadr_t* pAddress, uint32 nKeepCompare):
// sv_filterban decides what a match means (1: discard). Reads only the IPv4
// dword at netadr_t+4 and drops ended entries, except entries whose address
// equals 'nKeepCompare'.
inline bool(*v_Filter_ShouldDiscard)(const netadr_t* pAddress, uint32 nKeepCompare);

// Removal by index (the first argument is not read); storage stays native.
inline void(*v_Filter_RemoveUserFilter)(int64 nUnused, int nIndex);
inline void(*v_Filter_RemoveIPFilter)(int64 nUnused, int nIndex);

// const char* GetUserIDString(const USERID_t* pId): "HLTV", "REPLAY" or "UNKNOWN".
inline const char*(*v_GetUserIDString)(const void* pId);


inline CUtlVector<UserFilter_t>* g_pUserFilters;
inline CUtlVector<IPFilter_t>* g_pIPFilters;
inline const double* g_pRealTime;   // realtime, the clock ban end times use.

///////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////


#endif // SV_FILTER_H
