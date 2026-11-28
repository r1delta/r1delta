//=============================================================================//
//
// Purpose: 64 players in server_local.dll (docs/re/limits.md 1.5): the player
//          cap the game DLL reports to the engine, the networked team player
//          list and the SendProps that carry a player count or index. Also
//          the patch-site description and the game accessors the other
//          server 64-player hooks share (maxplayers_playerresource,
//          maxplayers_catapult, maxplayers_voice, maxplayers_idlekick).
//
//=============================================================================//
#ifndef SERVER_MAXPLAYERS_SERVER_H
#define SERVER_MAXPLAYERS_SERVER_H
#include "tier0/platform.h"
#include "public/engine/maxplayers.h"
#include "game/server/util_server.h"
#include "game/server/baseentity.h"

class CBaseEntity;

//-----------------------------------------------------------------------------
// Patch sites
//-----------------------------------------------------------------------------
// Longest instruction (or checked instruction sequence) a server patch site
// covers.
constexpr size_t SV_MAXPLAYERS_SITE_MAX_LENGTH = 20;

// Encoding of the operand a site rewrites.
enum ESvMaxPlayersOperand : uint8
{
	SV_OPERAND_NONE = 0, // Check-only site.
	SV_OPERAND_S8 = 1,   // imm8 or disp8, sign extended by the CPU.
	SV_OPERAND_U16 = 2,  // imm16 (low word of a stored dword).
	SV_OPERAND_S32 = 4,  // imm32 or disp32.
};

//-----------------------------------------------------------------------------
// Purpose: one instruction of server_local.dll (or a short sequence that is
//          only checked): its full original bytes, verified against the
//          on-disk TFO 2017 file, and the little endian operand inside it
//          that receives a value computed from the constants of
//          public/engine/maxplayers.h
//-----------------------------------------------------------------------------
struct SvMaxPlayersSite_t
{
	QWORD nRVA;
	uint8 nLength;                                 // Bytes of the site; every byte is checked.
	uint8 nOperand;                                // Offset of the operand inside the site.
	ESvMaxPlayersOperand eOperand;
	uint8 original[SV_MAXPLAYERS_SITE_MAX_LENGTH];
};

//-----------------------------------------------------------------------------
// Purpose: true when 'nValue' is representable by the operand encoding
//-----------------------------------------------------------------------------
constexpr bool SvMaxPlayers_OperandFits(const ESvMaxPlayersOperand eOperand, const int64 nValue)
{
	switch (eOperand)
	{
	case SV_OPERAND_S8:
		return nValue >= INT8_MIN && nValue <= INT8_MAX;
	case SV_OPERAND_U16:
		return nValue >= 0 && nValue <= UINT16_MAX;
	case SV_OPERAND_S32:
		return nValue >= INT32_MIN && nValue <= INT32_MAX;
	default:
		return false;
	}
}

//-----------------------------------------------------------------------------
// Purpose: the operand of the original bytes as the CPU reads it
//-----------------------------------------------------------------------------
constexpr int64 SvMaxPlayers_ReadOperand(const SvMaxPlayersSite_t& site)
{
	const int nBytes = static_cast<int>(site.eOperand);
	uint64 nValue = 0;

	for (int i = nBytes - 1; i >= 0; i--)
		nValue = (nValue << 8) | site.original[site.nOperand + i];

	if (site.eOperand == SV_OPERAND_U16)
		return static_cast<int64>(nValue);

	const uint64 nSignBit = uint64(1) << (nBytes * 8 - 1);
	return static_cast<int64>((nValue ^ nSignBit) - nSignBit);
}

//-----------------------------------------------------------------------------
// Purpose: the operand lies inside the instruction, which fits the record
//-----------------------------------------------------------------------------
constexpr bool SvMaxPlayers_SiteIsWellFormed(const SvMaxPlayersSite_t& site)
{
	if (site.nLength == 0 || site.nLength > SV_MAXPLAYERS_SITE_MAX_LENGTH)
		return false;

	if (site.eOperand == SV_OPERAND_NONE)
		return true;

	return site.nOperand + static_cast<int>(site.eOperand) <= site.nLength;
}

//-----------------------------------------------------------------------------
// Purpose: rounds an object size up to its allocation alignment
//-----------------------------------------------------------------------------
constexpr size_t SvMaxPlayers_AlignUp(const size_t nValue, const size_t nAlign)
{
	return (nValue + nAlign - 1) / nAlign * nAlign;
}

// Fatal unless the site holds its original bytes.
void SvMaxPlayers_CheckSite(const SvMaxPlayersSite_t& site, const char* const pszSite);
// Checks the site, then writes 'nValue' into its operand (fatal when the
// value does not fit the encoding).
void SvMaxPlayers_PatchSite(const SvMaxPlayersSite_t& site, const int64 nValue, const char* const pszSite);

//-----------------------------------------------------------------------------
// Game accessors shared by the server 64-player hooks
//-----------------------------------------------------------------------------
// CBaseEntity: the entity's edict_t*.
constexpr ptrdiff_t SV_ENTITY_EDICT_OFFSET = 0x40;

// The server DLL's 'gpGlobals' (CGlobalVars*, set in DLLInit).
inline CGlobalVars** g_ppServerGameGlobals;

//-----------------------------------------------------------------------------
// Purpose: the game's inlined UTIL_PlayerByIndex: the entity on player edict
//          'nIndex' (1..maxClients), or null when the edict is free or empty
//-----------------------------------------------------------------------------
inline CBaseEntity* SvMaxPlayers_PlayerByIndex(const int nIndex)
{
	const CGlobalVars* const pGlobals = *g_ppServerGameGlobals;

	if (nIndex <= 0 || nIndex > pGlobals->maxClients)
		return nullptr;

	const edict_t* const pEdicts = static_cast<const edict_t*>(pGlobals->pEdicts);

	if (!pEdicts)
		return nullptr;

	const edict_t& edict = pEdicts[nIndex];

	if ((edict.m_fStateFlags & FL_EDICT_FREE) || !edict.m_pEntity)
		return nullptr;

	return edict.m_pEntity->GetBaseEntity();
}

//-----------------------------------------------------------------------------
// Purpose: entity index of an edict as the game computes it (0 for null)
//-----------------------------------------------------------------------------
inline int SvMaxPlayers_IndexOfEdict(const edict_t* const pEdict)
{
	if (!pEdict)
		return 0;

	return static_cast<int>(pEdict - static_cast<const edict_t*>((*g_ppServerGameGlobals)->pEdicts));
}

//-----------------------------------------------------------------------------
// Purpose: the entity's edict (CBaseEntity +0x40)
//-----------------------------------------------------------------------------
inline edict_t* SvMaxPlayers_EntityEdict(CBaseEntity* const pEntity)
{
	return *reinterpret_cast<edict_t**>(reinterpret_cast<uint8*>(pEntity) + SV_ENTITY_EDICT_OFFSET);
}


#endif // SERVER_MAXPLAYERS_SERVER_H
