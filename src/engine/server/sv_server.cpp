//=============================================================================//
//
// Purpose: 64-player server slots in engine.dll: relocation of sv.m_Clients,
//          literal slot bounds, per-slot globals and the userinfo table.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/icommandline.h"
#include "engine/server/sv_server.h"
#include "core/init.h"
#include "engine/playlists.h"
#include "engine/host_transition_trace.h"
#include <chrono>
// SDK-owned replacement for the two proven native per-slot globals.
// Native instruction operands address these fields directly. The 0x104-byte
// buffers at RVA 0x2998504 that docs/re/limits.md 1.4.2 first listed here are
// per-team names, not per-slot; engine/maxteams_engine.cpp moves them.
class CGameClient;
struct ServerClientSlotData_t
{
	CGameClient* m_Receivers[MAX_CLIENTS_SDK];
	int32 m_SnapshotBytes[MAX_CLIENTS_SDK];
};
static_assert(offsetof(ServerClientSlotData_t, m_SnapshotBytes) == MAX_CLIENTS_SDK * sizeof(void*));


//-----------------------------------------------------------------------------
// Slot relocation metadata; checked native instruction bytes stay verbatim.
//-----------------------------------------------------------------------------
enum MaxPlayersRelocRule_t : uint8
{
	RELOC_D,         // Operand addresses the array: add the move distance.
	RELOC_D_PLUS_G,  // One past the stock array, or its last slot: also add the growth.
	RELOC_NONE,      // Checked only.
};

struct MaxPlayersRelocSite_t
{
	uint32 m_nRVA;
	uint8 m_nDispOffset;           // Offset of the disp32 inside the instruction.
	MaxPlayersRelocRule_t m_eRule;
	uint8 m_Bytes[12];             // Original instruction.
	uint8 m_nLength;
};

enum MaxPlayersLiteralKind_t : uint8
{
	LIT_SLOTS,            // 19: slot count       -> MAX_CLIENTS_SDK
	LIT_LAST_SLOT,        // 18: last slot index  -> MAX_CLIENTS_SDK - 1
	LIT_FIRST_NONPLAYER,  // 20: first non-player edict -> MAX_CLIENTS_SDK + 1
	LIT_PLAYERS,          // 19 as the default player limit -> MAX_PLAYERS_SDK
};

enum MaxPlayersLiteralWhen_t : uint8
{
	LIT_APPLIED,      // Patched.
	LIT_NOT_APPLIED,  // Checked only; the structure behind it is handled otherwise.
};

struct MaxPlayersLiteralSite_t
{
	uint32 m_nRVA;
	uint8 m_nImmOffset;            // Offset of the immediate byte.
	MaxPlayersLiteralKind_t m_eKind;
	MaxPlayersLiteralWhen_t m_eWhen;
	uint8 m_Bytes[12];             // Original instruction.
	uint8 m_nLength;
};

// Columns: RVA, offset of the disp32 in the instruction, rule, original bytes,
// length. RELOC_D: the operand addresses the array; RELOC_D_PLUS_G: it is
// one past the last stock slot (a loop bound) or the last stock slot itself;
// RELOC_NONE: checked only (the CReplayServer frame copy +0x1AD600, replaced
// by replay.cpp).
static const MaxPlayersRelocSite_t g_MaxPlayersRelocSites[] =
{
	{ 0x53B61, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0xC8, 0x5B, 0x60, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x53CC3, 3, RELOC_D, { 0x48, 0x8D, 0x3D, 0x66, 0x5A, 0x60, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x53DC2, 3, RELOC_D, { 0x48, 0x8D, 0x3D, 0x67, 0x59, 0x60, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x53E52, 3, RELOC_D, { 0x48, 0x8D, 0x3D, 0xD7, 0x58, 0x60, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x53F5B, 3, RELOC_D, { 0x48, 0x8D, 0x3D, 0xCE, 0x57, 0x60, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x54097, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0x92, 0x56, 0x60, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x542C7, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0x62, 0x54, 0x60, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x58530, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x01, 0x12, 0x60, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x58B73, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0xBE, 0x0B, 0x60, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x58D01, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x30, 0x0A, 0x60, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x58EC4, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x6D, 0x08, 0x60, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x59056, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0xDB, 0x06, 0x60, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x592C9, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x68, 0x04, 0x60, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x59C49, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x08, 0xFF, 0x5F, 0x02 }, 7 }, // ABS_C0_FIELD C[0]+0x428
	{ 0x5A40B, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x26, 0xF3, 0x5F, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x5A552, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0xDF, 0xF1, 0x5F, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x5AB0D, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x24, 0xEC, 0x5F, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x5B1C3, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x6E, 0xE5, 0x5F, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x5B478, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0xB9, 0xE2, 0x5F, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0xF507B, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0xAE, 0x46, 0x56, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x13336A, 3, RELOC_D, { 0x48, 0x8D, 0x81, 0xE0, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E0
	{ 0x133376, 3, RELOC_D, { 0x48, 0x8D, 0x81, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x1335AF, 3, RELOC_D, { 0x48, 0x8D, 0x0D, 0x7A, 0x61, 0x52, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x133B83, 3, RELOC_D, { 0x48, 0x8D, 0x8B, 0xE0, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E0
	{ 0x133DD4, 3, RELOC_D, { 0x48, 0x8D, 0xB1, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x133E11, 3, RELOC_D, { 0x48, 0x8D, 0x8F, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x133E32, 3, RELOC_D, { 0x48, 0x8D, 0x8F, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x133E7F, 3, RELOC_D, { 0x48, 0x8D, 0x87, 0xE0, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E0
	{ 0x133E8B, 3, RELOC_D, { 0x4C, 0x8D, 0xB7, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x133F07, 3, RELOC_D, { 0x49, 0x8D, 0xBF, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x133F33, 3, RELOC_D, { 0x49, 0x8D, 0x8F, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x133F54, 3, RELOC_D, { 0x49, 0x8D, 0x8F, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x134E5A, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0xD7, 0x48, 0x52, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x1354CD, 3, RELOC_D, { 0x48, 0x8D, 0x35, 0x64, 0x42, 0x52, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x135E13, 3, RELOC_D, { 0x48, 0x8D, 0x35, 0x1E, 0x39, 0x52, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x13672B, 3, RELOC_D, { 0x48, 0x8D, 0xB1, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x136759, 3, RELOC_D, { 0x48, 0x8D, 0x8F, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x13677A, 3, RELOC_D, { 0x48, 0x8D, 0x8F, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x1367DC, 3, RELOC_D, { 0x4C, 0x8D, 0xB1, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x136813, 3, RELOC_D, { 0x48, 0x81, 0xC1, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x13687B, 3, RELOC_D, { 0x48, 0x8D, 0xB1, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x1368A9, 3, RELOC_D, { 0x48, 0x8D, 0x8F, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x1368CA, 3, RELOC_D, { 0x48, 0x8D, 0x8F, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x136C67, 3, RELOC_D, { 0x48, 0x8D, 0x8B, 0xE0, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E0
	{ 0x136D35, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0xFC, 0x29, 0x52, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x137861, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0xD0, 0x1E, 0x52, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x137ADF, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x52, 0x1C, 0x52, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x137BD6, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x5B, 0x1B, 0x52, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x137D57, 3, RELOC_D, { 0x48, 0x8D, 0x3D, 0xDA, 0x19, 0x52, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x13804D, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0xE4, 0x16, 0x52, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x13810D, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x24, 0x16, 0x52, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x1381BD, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x74, 0x15, 0x52, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x1389B0, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x79, 0x10, 0x52, 0x02 }, 7 }, // ABS_C0_FIELD C[0]+0x300
	{ 0x138ACF, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x62, 0x0C, 0x52, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x138BB4, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x7D, 0x0B, 0x52, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x138CD7, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x52, 0x0A, 0x52, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x139451, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0xD8, 0x02, 0x52, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x1396B7, 3, RELOC_D, { 0x4C, 0x8D, 0x2D, 0x7A, 0x00, 0x52, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x139912, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x1F, 0xFE, 0x51, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x139A86, 3, RELOC_D, { 0x4C, 0x8D, 0x25, 0xA3, 0xFC, 0x51, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x13ACAC, 3, RELOC_D, { 0x48, 0x8D, 0x35, 0x85, 0xEA, 0x51, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x13ACBC, 3, RELOC_D, { 0x4C, 0x8D, 0x35, 0x75, 0xEA, 0x51, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x13ADAE, 3, RELOC_D, { 0x48, 0x8D, 0x3D, 0x83, 0xE9, 0x51, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x13ADE1, 4, RELOC_D, { 0x49, 0x8D, 0x8C, 0x24, 0xE8, 0x01, 0x00, 0x00 }, 8 }, // SV_DISP sv+0x1E8
	{ 0x13AE03, 4, RELOC_D, { 0x49, 0x8D, 0x8C, 0x24, 0xE8, 0x01, 0x00, 0x00 }, 8 }, // SV_DISP sv+0x1E8
	{ 0x13AECB, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x66, 0xE8, 0x51, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x13AF6F, 3, RELOC_D, { 0x48, 0x8D, 0xA9, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x13B070, 3, RELOC_D, { 0x48, 0x8D, 0xB9, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x13B13B, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0xF6, 0xE5, 0x51, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x13D3F3, 3, RELOC_D, { 0x49, 0x8D, 0x80, 0xE0, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E0
	{ 0x13D3FF, 3, RELOC_D, { 0x49, 0x8D, 0x98, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x13DD4F, 3, RELOC_D, { 0x49, 0x8D, 0x80, 0xE0, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E0
	{ 0x13DD5B, 3, RELOC_D, { 0x49, 0x8D, 0x80, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x13DF26, 3, RELOC_D, { 0x48, 0x8D, 0x81, 0xE0, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E0
	{ 0x13DF32, 3, RELOC_D, { 0x48, 0x8D, 0x81, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x1410DC, 3, RELOC_D, { 0x49, 0x8D, 0x87, 0xE0, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E0
	{ 0x1410E8, 3, RELOC_D, { 0x48, 0x81, 0xC1, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x14198A, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0xA7, 0x7D, 0x51, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x143156, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0xD3, 0x65, 0x51, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x145000, 3, RELOC_D, { 0x48, 0x8D, 0x86, 0x30, 0x97, 0x65, 0x02 }, 7 }, // RVA_DISP imagebase+RVA form
	{ 0x14500E, 3, RELOC_D, { 0x48, 0x8D, 0x89, 0x38, 0x97, 0x65, 0x02 }, 7 }, // RVA_DISP imagebase+RVA form
	{ 0x1485A1, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x90, 0x11, 0x51, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x1499F8, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x39, 0xFD, 0x50, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x14A975, 3, RELOC_D, { 0x49, 0x8D, 0x87, 0xE0, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E0
	{ 0x14A981, 3, RELOC_D, { 0x48, 0x81, 0xC1, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x14B29E, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x93, 0xE4, 0x50, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x1504C5, 3, RELOC_D, { 0x49, 0x8D, 0x87, 0xE0, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E0
	{ 0x1504D8, 3, RELOC_D, { 0x49, 0x8D, 0x9F, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x1505E0, 3, RELOC_D, { 0x48, 0x8D, 0x87, 0xE0, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E0
	{ 0x1505EC, 3, RELOC_D, { 0x48, 0x81, 0xC1, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x1512D1, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x60, 0x84, 0x50, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x15167D, 3, RELOC_D, { 0x48, 0x8D, 0xB9, 0xE0, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E0
	{ 0x1517CB, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x66, 0x7F, 0x50, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x151926, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x0B, 0x7E, 0x50, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x151CF4, 3, RELOC_D, { 0x48, 0x8D, 0x99, 0xE0, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E0
	{ 0x15215A, 3, RELOC_D, { 0x49, 0x8D, 0x86, 0xE0, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E0
	{ 0x152166, 3, RELOC_D, { 0x48, 0x81, 0xC1, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x1522DA, 3, RELOC_D, { 0x48, 0x8D, 0x82, 0xE0, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E0
	{ 0x1522E6, 3, RELOC_D, { 0x48, 0x8D, 0x82, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x1524CD, 4, RELOC_D, { 0x49, 0x8D, 0x84, 0x24, 0xE0, 0x01, 0x00, 0x00 }, 8 }, // SV_DISP sv+0x1E0
	{ 0x1524DA, 4, RELOC_D, { 0x49, 0x8D, 0x84, 0x24, 0xE8, 0x01, 0x00, 0x00 }, 8 }, // SV_DISP sv+0x1E8
	{ 0x1536B0, 3, RELOC_D, { 0x4C, 0x8D, 0x8F, 0x40, 0x02, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x240 = C[0]+0x60 folded (SpawnServer edict loop; not in the plan, found by the old-array guard)
	{ 0x154047, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0xEA, 0x56, 0x50, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x15427C, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x1D, 0x59, 0x50, 0x02 }, 7 }, // ABS_C0_FIELD C[0]+0x470
	{ 0x154283, 3, RELOC_D_PLUS_G, { 0x48, 0x8D, 0x3D, 0x5E, 0x45, 0x84, 0x02 }, 7 }, // ABS_LOOPEND C[19]+0x470
	{ 0x15669A, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x97, 0x30, 0x50, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x156CDC, 3, RELOC_D, { 0x48, 0x8D, 0x0D, 0x4D, 0x2A, 0x50, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15704A, 3, RELOC_D, { 0x48, 0x8D, 0x0D, 0xDF, 0x26, 0x50, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x157103, 3, RELOC_D, { 0x48, 0x8D, 0x81, 0xE0, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E0
	{ 0x15710F, 3, RELOC_D, { 0x48, 0x81, 0xC1, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x15B647, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0xEA, 0xE0, 0x4F, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x15C659, 3, RELOC_D, { 0x48, 0x8D, 0x0D, 0xD0, 0xD0, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15C99C, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0x8D, 0xCD, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15C9EC, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0x3D, 0xCD, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15CA3C, 3, RELOC_D, { 0x48, 0x8D, 0x0D, 0xED, 0xCC, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15CAA4, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x8D, 0xCC, 0x4F, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x15CB34, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0xFD, 0xCB, 0x4F, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x15CBBA, 3, RELOC_D, { 0x48, 0x8D, 0x0D, 0xDF, 0xCF, 0x4F, 0x02 }, 7 }, // ABS_C0_FIELD C[0]+0x470
	{ 0x15CBEA, 3, RELOC_D, { 0x48, 0x8D, 0x0D, 0x23, 0xCE, 0x4F, 0x02 }, 7 }, // ABS_C0_FIELD C[0]+0x2E4
	{ 0x15CC23, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0x06, 0xCB, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15CC97, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0x92, 0xCA, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15CEE5, 3, RELOC_D, { 0x48, 0x8D, 0x0D, 0x44, 0xC8, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15D0C9, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0x60, 0xC6, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15D178, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0xB1, 0xC5, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15D2D6, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x5B, 0xC4, 0x4F, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x15D77A, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0xAF, 0xBF, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15D98B, 3, RELOC_D, { 0x48, 0x8D, 0x0D, 0x9E, 0xBD, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15D9EB, 3, RELOC_D, { 0x48, 0x8D, 0x15, 0x3E, 0xBD, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15DA6B, 3, RELOC_D, { 0x48, 0x8D, 0x15, 0xBE, 0xBC, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15DB02, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0x27, 0xBC, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15DCDE, 3, RELOC_D, { 0x48, 0x8D, 0x81, 0xE0, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E0
	{ 0x15DCEA, 3, RELOC_D, { 0x48, 0x81, 0xC1, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x15DD7A, 4, RELOC_D_PLUS_G, { 0xF3, 0x0F, 0x11, 0x05, 0x8A, 0xEE, 0x80, 0x02 }, 8 }, // ABS_CONSTIDX C[18]+0x42C
	{ 0x15DD8D, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0x9C, 0xB9, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15DDCD, 3, RELOC_D, { 0x48, 0x8D, 0x0D, 0x99, 0xBD, 0x4F, 0x02 }, 7 }, // ABS_C0_FIELD C[0]+0x43D
	{ 0x15DDF5, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0x60, 0xBD, 0x4F, 0x02 }, 7 }, // ABS_C0_FIELD C[0]+0x42C
	{ 0x15DE1D, 3, RELOC_D, { 0x48, 0x8D, 0x0D, 0x40, 0xBD, 0x4F, 0x02 }, 7 }, // ABS_C0_FIELD C[0]+0x434
	{ 0x15DE7C, 3, RELOC_D, { 0x48, 0x8D, 0x0D, 0xAD, 0xB8, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15DEFC, 3, RELOC_D, { 0x48, 0x8D, 0x0D, 0x2D, 0xB8, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15DFD3, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0x56, 0xB7, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15E129, 3, RELOC_D, { 0x48, 0x8D, 0x0D, 0x00, 0xB6, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15E391, 3, RELOC_D, { 0x48, 0x8D, 0x0D, 0x98, 0xB3, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15E401, 3, RELOC_D, { 0x48, 0x8D, 0x0D, 0x28, 0xB3, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15E45A, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0xCF, 0xB2, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15E4D1, 3, RELOC_D, { 0x48, 0x8D, 0x0D, 0x58, 0xB2, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15E552, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0xD7, 0xB1, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15E60F, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0x1A, 0xB1, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15E7DA, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0x4F, 0xAF, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15E86E, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0xC3, 0xAE, 0x4F, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x15E987, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0xA2, 0xAD, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15E9EA, 3, RELOC_D, { 0x48, 0x8D, 0x0D, 0x3F, 0xAD, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15EA41, 3, RELOC_D, { 0x48, 0x8D, 0x0D, 0xE8, 0xAC, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15EAB0, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0x79, 0xAC, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15F05A, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0xCF, 0xA6, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15F1AA, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x87, 0xA5, 0x4F, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x15F2DC, 3, RELOC_D, { 0x48, 0x8D, 0x35, 0x4D, 0xA4, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15F621, 3, RELOC_D, { 0x48, 0x8D, 0x0D, 0x08, 0xA1, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15F681, 3, RELOC_D, { 0x48, 0x8D, 0x0D, 0xA8, 0xA0, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15F6E1, 3, RELOC_D, { 0x48, 0x8D, 0x0D, 0x48, 0xA0, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15F911, 3, RELOC_D, { 0x48, 0x8D, 0x0D, 0x18, 0x9E, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x15FC39, 3, RELOC_D, { 0x4C, 0x8D, 0x2D, 0xF0, 0x9A, 0x4F, 0x02 }, 7 }, // ABS_BASE C[0]+0x0
	{ 0x16006B, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0xC6, 0x96, 0x4F, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x1729AF, 3, RELOC_D, { 0x48, 0x8D, 0x2D, 0x82, 0x6D, 0x4E, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x1848E0, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x31, 0x51, 0x4D, 0x02 }, 7 }, // ABS_C0_FIELD C[0]+0x2E8
	{ 0x185B6A, 3, RELOC_D, { 0x48, 0x8D, 0x85, 0xE0, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E0
	{ 0x185B76, 3, RELOC_D, { 0x48, 0x8D, 0x9D, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x185C1A, 3, RELOC_D, { 0x48, 0x8D, 0x85, 0xE0, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E0
	{ 0x185C26, 3, RELOC_D, { 0x48, 0x8D, 0x9D, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x185D4A, 3, RELOC_D, { 0x49, 0x8D, 0x86, 0xE0, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E0
	{ 0x185D56, 3, RELOC_D, { 0x49, 0x8D, 0x9E, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x18780E, 3, RELOC_D, { 0x49, 0x8D, 0x86, 0xE0, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E0
	{ 0x18781A, 3, RELOC_D, { 0x49, 0x8D, 0x9E, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x187B6C, 4, RELOC_D, { 0x49, 0x8D, 0x84, 0x24, 0xE0, 0x01, 0x00, 0x00 }, 8 }, // SV_DISP sv+0x1E0
	{ 0x187B79, 4, RELOC_D, { 0x49, 0x8D, 0x9C, 0x24, 0xE8, 0x01, 0x00, 0x00 }, 8 }, // SV_DISP sv+0x1E8
	{ 0x187D3B, 3, RELOC_D, { 0x48, 0x8D, 0x85, 0xE0, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E0
	{ 0x187D47, 3, RELOC_D, { 0x48, 0x8D, 0x9D, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x18CA3E, 3, RELOC_D, { 0x48, 0x8B, 0x05, 0xF3, 0xCC, 0x4C, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x18CA51, 2, RELOC_D, { 0x83, 0x3D, 0x58, 0xD1, 0x4C, 0x02, 0x08 }, 7 }, // ABS_C0_FIELD C[0]+0x480
	{ 0x18CA66, 3, RELOC_D, { 0x48, 0x8B, 0x15, 0x23, 0xCD, 0x4C, 0x02 }, 7 }, // ABS_C0_FIELD C[0]+0x60
	{ 0x18CA90, 3, RELOC_D, { 0x48, 0x8D, 0x0D, 0xA1, 0xCC, 0x4C, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x1978B5, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0x7C, 0x1E, 0x4C, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x197955, 3, RELOC_D, { 0x48, 0x8D, 0x1D, 0xDC, 0x1D, 0x4C, 0x02 }, 7 }, // ABS_ICLIENT C[0]+0x8
	{ 0x1A9187, 4, RELOC_D, { 0x4A, 0x8B, 0x84, 0x30, 0xE4, 0x04, 0x00, 0x00 }, 8 }, // SV_DISP sv+0x1E0+0x304 folded
	{ 0x1AD786, 3, RELOC_NONE, { 0x48, 0x8D, 0x0D, 0x6F, 0x34, 0x50, 0x02 }, 7 }, // ABS_CONSTIDX C[1]+0x2B934
	{ 0x1AD794, 3, RELOC_NONE, { 0x4C, 0x8D, 0x05, 0x81, 0xFF, 0x70, 0x02 }, 7 }, // ABS_CONSTIDX C[13]+0x2B934
	{ 0x1AD7F4, 3, RELOC_NONE, { 0x48, 0x8D, 0x0D, 0xE9, 0x31, 0x79, 0x02 }, 7 }, // ABS_CONSTIDX C[16]+0x2B934
	{ 0x1AD802, 3, RELOC_NONE, { 0x4C, 0x8D, 0x05, 0xA3, 0x64, 0x81, 0x02 }, 7 }, // ABS_LOOPEND C[19]+0x2B934
	{ 0x1D30CD, 3, RELOC_D, { 0x49, 0x8D, 0x80, 0xE0, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E0
	{ 0x1D30D9, 3, RELOC_D, { 0x48, 0x81, 0xC1, 0xE8, 0x01, 0x00, 0x00 }, 7 }, // SV_DISP sv+0x1E8
	{ 0x1D312F, 3, RELOC_D, { 0x48, 0x8D, 0x05, 0x26, 0x1F, 0x4B, 0x02 }, 7 }, // ABS_C0_FIELD C[0]+0x2B92C
	{ 0x134E70, 3, RELOC_D_PLUS_G, { 0x4C, 0x8D, 0x3D, 0x09, 0x35, 0x86, 0x02 }, 7 }, // ABS_ICLIENT_END C[19]+0x8
	{ 0x137AED, 3, RELOC_D_PLUS_G, { 0x48, 0x8D, 0x35, 0x8C, 0x08, 0x86, 0x02 }, 7 }, // ABS_ICLIENT_END C[19]+0x8
	{ 0x13992E, 3, RELOC_D_PLUS_G, { 0x4C, 0x8D, 0x3D, 0x4B, 0xEA, 0x85, 0x02 }, 7 }, // ABS_ICLIENT_END C[19]+0x8
	{ 0x13B158, 3, RELOC_D_PLUS_G, { 0x4C, 0x8D, 0x35, 0x21, 0xD2, 0x85, 0x02 }, 7 }, // ABS_ICLIENT_END C[19]+0x8
	{ 0x14197F, 3, RELOC_D_PLUS_G, { 0x48, 0x8D, 0x0D, 0xFA, 0x69, 0x85, 0x02 }, 7 }, // ABS_ICLIENT_END C[19]+0x8
	{ 0x1419F2, 3, RELOC_D_PLUS_G, { 0x48, 0x8D, 0x0D, 0x87, 0x69, 0x85, 0x02 }, 7 }, // ABS_ICLIENT_END C[19]+0x8
	{ 0x141AC2, 3, RELOC_D_PLUS_G, { 0x48, 0x8D, 0x0D, 0xB7, 0x68, 0x85, 0x02 }, 7 }, // ABS_ICLIENT_END C[19]+0x8
	{ 0x1512E6, 3, RELOC_D_PLUS_G, { 0x48, 0x8D, 0x3D, 0x93, 0x70, 0x84, 0x02 }, 7 }, // ABS_ICLIENT_END C[19]+0x8
	{ 0x15D2EB, 3, RELOC_D_PLUS_G, { 0x48, 0x8D, 0x3D, 0x8E, 0xB0, 0x83, 0x02 }, 7 }, // ABS_ICLIENT_END C[19]+0x8
};
static const size_t g_nMaxPlayersRelocSites = ARRAYSIZE(g_MaxPlayersRelocSites);

// Columns: RVA, offset of the immediate byte, value kind, when it is applied,
// original bytes, length.
static const MaxPlayersLiteralSite_t g_MaxPlayersLiteralSites[] =
{
	{ 0x355A, 1, LIT_SLOTS, LIT_NOT_APPLIED, { 0xBF, 0x13, 0x00, 0x00, 0x00 }, 5 }, // static ctor +0x3550: 19 client voice channel objects at RVA 0x232F620
	{ 0x4AD25, 2, LIT_SLOTS, LIT_NOT_APPLIED, { 0x83, 0xFB, 0x13 }, 3 }, // client voice playback: loop over 19 per-sender voice channels (+0x4A8A0 init, +0x4FC30)
	{ 0x4FFC4, 2, LIT_SLOTS, LIT_NOT_APPLIED, { 0x83, 0xFB, 0x13 }, 3 }, // client voice playback: loop over 19 per-sender voice channels (+0x4A8A0 init, +0x4FC30)
	{ 0x5856E, 3, LIT_SLOTS, LIT_NOT_APPLIED, { 0x49, 0x6B, 0xC9, 0x13 }, 4 }, // matchmaking: imul r,r,13h row stride of members[19][19]
	{ 0x5859E, 1, LIT_SLOTS, LIT_NOT_APPLIED, { 0xBE, 0x13, 0x00, 0x00, 0x00 }, 5 }, // matchmaking +0x584A0: row count 19
	{ 0x58BA6, 3, LIT_SLOTS, LIT_NOT_APPLIED, { 0x49, 0x6B, 0xC9, 0x13 }, 4 }, // matchmaking: imul r,r,13h row stride of members[19][19]
	{ 0x58C4D, 2, LIT_SLOTS, LIT_NOT_APPLIED, { 0x83, 0xFE, 0x13 }, 3 }, // matchmaking team balance +0x58AD0: row loop over CGameClient* members[19][19] stack arra
	{ 0x59B33, 2, LIT_SLOTS, LIT_NOT_APPLIED, { 0x83, 0xF9, 0x13 }, 3 }, // matchmaking party table fill +0x59AB0/+0x59BD0: party count bound (returns 0 at 19)
	{ 0x59D44, 3, LIT_SLOTS, LIT_NOT_APPLIED, { 0x41, 0x83, 0xFB, 0x13 }, 4 }, // matchmaking party table fill +0x59AB0/+0x59BD0: party count bound (returns 0 at 19)
	{ 0x5A585, 3, LIT_SLOTS, LIT_NOT_APPLIED, { 0x49, 0x6B, 0xC9, 0x13 }, 4 }, // matchmaking: imul r,r,13h row stride of members[19][19]
	{ 0x5A5D5, 2, LIT_SLOTS, LIT_NOT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // match result report +0x5A4A0 (matchresults.php): loop over 19 rows
	{ 0x5AB7C, 2, LIT_SLOTS, LIT_NOT_APPLIED, { 0x83, 0xF8, 0x13 }, 3 }, // team skill report +0x5AAA0 (teamskill.php): loop over 19 rows
	{ 0x5B4BE, 3, LIT_SLOTS, LIT_NOT_APPLIED, { 0x48, 0x6B, 0xC8, 0x13 }, 4 }, // matchmaking: imul r,r,13h row stride of members[19][19]
	{ 0x619DA, 2, LIT_LAST_SLOT, LIT_APPLIED, { 0x83, 0xF8, 0x12 }, 3 }, // CClientState::ProcessServerInfo +0x61970: m_nMaxClients-1 <= 18
	{ 0x1335AB, 3, LIT_SLOTS, LIT_APPLIED, { 0x44, 0x8D, 0x43, 0x13 }, 4 }, // CBaseServer ctor +0x133520: element count of eh vector constructor iterator (lea r8d,[r
	{ 0x133B96, 2, LIT_SLOTS, LIT_APPLIED, { 0x41, 0xB8, 0x13, 0x00, 0x00, 0x00 }, 6 }, // CBaseServer dtor +0x133AB0: element count of eh vector destructor iterator
	{ 0x133F6E, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFB, 0x13 }, 3 }, // unique user-ID allocator +0x133ED0: checks all 19 slots for a collision
	{ 0x133F73, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFB, 0x13 }, 3 }, // unique user-ID allocator +0x133ED0: checks all 19 slots for a collision
	{ 0x133F7B, 3, LIT_SLOTS, LIT_APPLIED, { 0x41, 0x83, 0xFE, 0x13 }, 4 }, // unique user-ID allocator +0x133ED0: checks all 19 slots for a collision
	{ 0x138A9C, 2, LIT_LAST_SLOT, LIT_APPLIED, { 0x83, 0xF8, 0x12 }, 3 }, // GetFreeClient +0x138A60: search min(m_nMaxClients,18) slots
	{ 0x138ABA, 1, LIT_LAST_SLOT, LIT_APPLIED, { 0xBD, 0x12, 0x00, 0x00, 0x00 }, 5 }, // GetFreeClient: search bound 18
	{ 0x138DA3, 1, LIT_LAST_SLOT, LIT_APPLIED, { 0xBA, 0x12, 0x00, 0x00, 0x00 }, 5 }, // CreateFakeClient: GetClient(18) for the replay proxy
	{ 0x139445, 2, LIT_LAST_SLOT, LIT_APPLIED, { 0x83, 0xF8, 0x12 }, 3 }, // CreateFakeClient/connect +0x138D60: slot index <= 18
	{ 0x139ABE, 2, LIT_LAST_SLOT, LIT_APPLIED, { 0x83, 0xF8, 0x12 }, 3 }, // SV_BroadcastMessage +0x1399E0: slot index <= 18
	{ 0x13A940, 1, LIT_SLOTS, LIT_APPLIED, { 0xB8, 0x13, 0x00, 0x00, 0x00 }, 5 }, // CBaseServer::SetMaxClients-style vfunc +0x13A930: clamp m_nMaxClients to [1,19]
	{ 0x13AFFE, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFF, 0x13 }, 3 }, // +0x13AF50: loop over all 19 slots (calls +0x141AE0 per client)
	{ 0x13B0E1, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFB, 0x13 }, 3 }, // +0x13B050: loop over all 19 slots (calls +0x141C30 per client)
	{ 0x13D458, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFF, 0x13 }, 3 }, // +0x13D280: player-name collision check over 19 slots ((%d)%-.*s)
	{ 0x13D4D7, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFF, 0x13 }, 3 }, // +0x13D280: player-name collision check over 19 slots ((%d)%-.*s)
	{ 0x13DD18, 2, LIT_LAST_SLOT, LIT_APPLIED, { 0x83, 0xFA, 0x12 }, 3 }, // client disconnect +0x13DC80: slot [client+0x84] <= 18
	{ 0x13DEEB, 2, LIT_LAST_SLOT, LIT_APPLIED, { 0x83, 0xFA, 0x12 }, 3 }, // splitscreen disconnect +0x13DEB0: slot <= 18
	{ 0x13FEF5, 3, LIT_LAST_SLOT, LIT_APPLIED, { 0x41, 0x83, 0xFC, 0x12 }, 4 }, // CBaseClient::SendSnapshot +0x13FC80: kill replay: killer slot <= 18 (else the client's own streams)
	{ 0x145A71, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // +0x145A00: per-client value [client+0x2B858+4*i] <= 19 (player entity index)
	{ 0x145A91, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xF8, 0x13 }, 3 }, // +0x145A00: per-client value [client+0x2B858+4*i] <= 19 (player entity index)
	{ 0x146FCC, 3, LIT_SLOTS, LIT_APPLIED, { 0x41, 0x83, 0xF8, 0x13 }, 4 }, // svc_Snapshot writer +0x146B00: entity index <= 19 test (player entity)
	{ 0x14A966, 2, LIT_LAST_SLOT, LIT_APPLIED, { 0x83, 0xFB, 0x12 }, 3 }, // +0x14A8C0: slot <= 18
	{ 0x150158, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFB, 0x13 }, 3 }, // userinfo string table: pre-add loop of 19 entries in +0x14FF30
	{ 0x150655, 1, LIT_PLAYERS, LIT_APPLIED, { 0xBA, 0x13, 0x00, 0x00, 0x00 }, 5 }, // GetPlayerLimits: initial max, used only if the game DLL interface is missing (1.4.10)
	{ 0x1506D5, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // GetPlayerLimits +0x150640: prints max players limited to %i when the game DLL max exceed
	{ 0x1506DA, 1, LIT_SLOTS, LIT_APPLIED, { 0xBA, 0x13, 0x00, 0x00, 0x00 }, 5 }, // GetPlayerLimits: value printed in that message
	{ 0x151D10, 3, LIT_SLOTS, LIT_APPLIED, { 0x41, 0x8D, 0x6F, 0x13 }, 4 }, // CGameServer::SendClientMessages +0x151CD0: loop count 19 (lea ebp,[r15+13h])
	// +0x152E5E (activation loop over the per-team names) belongs to engine/maxteams_engine.cpp.
	{ 0x153610, 6, LIT_FIRST_NONPLAYER, LIT_APPLIED, { 0xC7, 0x87, 0x24, 0xEF, 0x33, 0x00, 0x14, 0x00, 0x00, 0x00 }, 10 }, // SpawnServer: num_edicts = 20
	{ 0x1536B7, 2, LIT_SLOTS, LIT_APPLIED, { 0x41, 0xBA, 0x13, 0x00, 0x00, 0x00 }, 6 }, // SpawnServer +0x153410: loop over 19 player edicts
	{ 0x15C63F, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // CVEngineServer method (IVEngineServer): (idx>=1 && idx<=sv.m_nMaxClients)  idx==19 (spec
	{ 0x15CECE, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // CVEngineServer method (IVEngineServer): (idx>=1 && idx<=sv.m_nMaxClients)  idx==19 (spec
	{ 0x15D0B7, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // CVEngineServer method (IVEngineServer): (idx>=1 && idx<=sv.m_nMaxClients)  idx==19 (spec
	{ 0x15D166, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // CVEngineServer method (IVEngineServer): (idx>=1 && idx<=sv.m_nMaxClients)  idx==19 (spec
	{ 0x15D76F, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // CVEngineServer method (IVEngineServer): (idx>=1 && idx<=sv.m_nMaxClients)  idx==19 (spec
	{ 0x15D96F, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // CVEngineServer method (IVEngineServer): (idx>=1 && idx<=sv.m_nMaxClients)  idx==19 (spec
	{ 0x15D9D5, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // CVEngineServer method (IVEngineServer): (idx>=1 && idx<=sv.m_nMaxClients)  idx==19 (spec
	{ 0x15DA55, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // CVEngineServer method (IVEngineServer): (idx>=1 && idx<=sv.m_nMaxClients)  idx==19 (spec
	{ 0x15DAEC, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // CVEngineServer method (IVEngineServer): (idx>=1 && idx<=sv.m_nMaxClients)  idx==19 (spec
	{ 0x15DCBD, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // CVEngineServer method (IVEngineServer): (idx>=1 && idx<=sv.m_nMaxClients)  idx==19 (spec
	{ 0x15DD75, 2, LIT_LAST_SLOT, LIT_APPLIED, { 0x83, 0xFA, 0x12 }, 3 }, // +0x15DD70: idx == 18 writes the last (replay) slot (see special row +0x15DD7A)
	{ 0x15DDE2, 2, LIT_LAST_SLOT, LIT_APPLIED, { 0x83, 0xFA, 0x12 }, 3 }, // +0x15DDE0: idx == 18 last-slot test
	{ 0x15DE5F, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // CVEngineServer method (IVEngineServer): (idx>=1 && idx<=sv.m_nMaxClients)  idx==19 (spec
	{ 0x15DFC4, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // CVEngineServer method (IVEngineServer): (idx>=1 && idx<=sv.m_nMaxClients)  idx==19 (spec
	{ 0x15E112, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // CVEngineServer method (IVEngineServer): (idx>=1 && idx<=sv.m_nMaxClients)  idx==19 (spec
	{ 0x15E244, 2, LIT_FIRST_NONPLAYER, LIT_APPLIED, { 0x83, 0xF8, 0x14 }, 3 }, // +0x15E230: first non-player edict index 20
	{ 0x15E37F, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // CVEngineServer method (IVEngineServer): (idx>=1 && idx<=sv.m_nMaxClients)  idx==19 (spec
	{ 0x15E7CF, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // CVEngineServer method (IVEngineServer): (idx>=1 && idx<=sv.m_nMaxClients)  idx==19 (spec
	{ 0x15E96F, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // CVEngineServer method (IVEngineServer): (idx>=1 && idx<=sv.m_nMaxClients)  idx==19 (spec
	{ 0x15E9CF, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // CVEngineServer method (IVEngineServer): (idx>=1 && idx<=sv.m_nMaxClients)  idx==19 (spec
	{ 0x15EA2F, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // CVEngineServer method (IVEngineServer): (idx>=1 && idx<=sv.m_nMaxClients)  idx==19 (spec
	{ 0x15EA8F, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // CVEngineServer method (IVEngineServer): (idx>=1 && idx<=sv.m_nMaxClients)  idx==19 (spec
	{ 0x15F2A2, 2, LIT_SLOTS, LIT_NOT_APPLIED, { 0x41, 0xBA, 0x13, 0x00, 0x00, 0x00 }, 6 }, // +0x15F2A0: client list count clamped to 19 (fills CGameClient* list[19] on the caller's
	{ 0x15F315, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // CVEngineServer method (IVEngineServer): (idx>=1 && idx<=sv.m_nMaxClients)  idx==19 (spec
	{ 0x15F60F, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // CVEngineServer method (IVEngineServer): (idx>=1 && idx<=sv.m_nMaxClients)  idx==19 (spec
	{ 0x15F66F, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // CVEngineServer method (IVEngineServer): (idx>=1 && idx<=sv.m_nMaxClients)  idx==19 (spec
	{ 0x15F6CF, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // CVEngineServer method (IVEngineServer): (idx>=1 && idx<=sv.m_nMaxClients)  idx==19 (spec
	{ 0x15F8EF, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFA, 0x13 }, 3 }, // CVEngineServer method (IVEngineServer): (idx>=1 && idx<=sv.m_nMaxClients)  idx==19 (spec
	{ 0x172A69, 2, LIT_SLOTS, LIT_APPLIED, { 0x83, 0xFF, 0x13 }, 3 }, // +0x172990: loop over all 19 slots collecting clients
	{ 0x1A3867, 1, LIT_FIRST_NONPLAYER, LIT_APPLIED, { 0xB8, 0x14, 0x00, 0x00, 0x00 }, 5 }, // ED_Alloc +0x1A3810: first free index max(hint, 20)
	{ 0x1A3AC1, 2, LIT_LAST_SLOT, LIT_APPLIED, { 0x83, 0xF8, 0x12 }, 3 }, // ED_Free +0x1A3A70: player edicts idx-1 <= 18 are never freed
	{ 0x1AD70A, 1, LIT_SLOTS, LIT_NOT_APPLIED, { 0xB9, 0x13, 0x00, 0x00, 0x00 }, 5 }, // +0x1AD600 (replaced by replay.cpp): reset loop over 19 slots of the embedded frame
};
static const size_t g_nMaxPlayersLiteralSites = ARRAYSIZE(g_MaxPlayersLiteralSites);

// Old-array guard parameter (docs/re/limits_impl.md 1.1, docs/REPLAY64.md).
static constexpr const char* MAXPLAYERS_GUARD_PARM = "-maxplayersguard";

// Relocated data must be reachable with a signed 32-bit displacement from
// every patched instruction and from the image base (some sites address it
// as 'imagebase + rva'); keep it well inside 2 GiB of the image.
static constexpr uint64 NEAR_MODULE_SEARCH_RANGE = 0x60000000;
static constexpr uint64 NEAR_MODULE_ALLOC_GRANULARITY = 0x10000;

static uint8* s_pGameClients = nullptr;

//-----------------------------------------------------------------------------
// Purpose: '-maxplayersguard' (or a Debug build) turns on the old-array guard
//-----------------------------------------------------------------------------
bool MaxPlayers_GuardEnabled()
{
#ifdef _DEBUG
	return true;
#else
	static const bool s_bEnabled = CommandLine_HasRawParm(GetCommandLineA(), MAXPLAYERS_GUARD_PARM);
	return s_bEnabled;
#endif
}

int MaxPlayers_GetServerSlotCount()
{
	return MAX_CLIENTS_SDK;
}

int MaxPlayers_GetGameMaxPlayers()
{
	return MAX_PLAYERS_SDK;
}

//-----------------------------------------------------------------------------
// Purpose: reserves and commits 'nSize' zeroed bytes with protection
//          'nProtect' at a free address within
//          NEAR_MODULE_SEARCH_RANGE above the end of 'module', or below its
//          base when nothing above is free
//-----------------------------------------------------------------------------
uint8* MaxPlayers_AllocNearModule(const CModule& module, const size_t nSize, const DWORD nProtect)
{
	const uint64 nImageBase = module.GetModuleBase();
	const uint64 nImageEnd = nImageBase + module.GetModuleSize();

	auto TryRegion = [nSize, nProtect](uint64 nStart, const uint64 nLimit) -> uint8*
	{
		while (nStart + nSize <= nLimit)
		{
			MEMORY_BASIC_INFORMATION mbi;
			if (!VirtualQuery(reinterpret_cast<void*>(nStart), &mbi, sizeof(mbi)))
				return nullptr;

			const uint64 nRegionBase = reinterpret_cast<uint64>(mbi.BaseAddress);
			const uint64 nRegionEnd = nRegionBase + mbi.RegionSize;

			if (mbi.State == MEM_FREE && nRegionEnd >= nStart + nSize)
			{
				void* const p = VirtualAlloc(reinterpret_cast<void*>(nStart), nSize, MEM_RESERVE | MEM_COMMIT, nProtect);
				if (p)
					return static_cast<uint8*>(p);
			}

			nStart = (nRegionEnd + NEAR_MODULE_ALLOC_GRANULARITY - 1) & ~(NEAR_MODULE_ALLOC_GRANULARITY - 1);
		}
		return nullptr;
	};

	const uint64 nAbove = (nImageEnd + NEAR_MODULE_ALLOC_GRANULARITY - 1) & ~(NEAR_MODULE_ALLOC_GRANULARITY - 1);
	if (uint8* const p = TryRegion(nAbove, nImageBase + NEAR_MODULE_SEARCH_RANGE))
		return p;

	// Below the image: walk down in allocation granules.
	for (uint64 nStart = (nImageBase - nSize) & ~(NEAR_MODULE_ALLOC_GRANULARITY - 1);
		nStart > nImageBase - NEAR_MODULE_SEARCH_RANGE && nStart < nImageBase;
		nStart -= NEAR_MODULE_ALLOC_GRANULARITY)
	{
		void* const p = VirtualAlloc(reinterpret_cast<void*>(nStart), nSize, MEM_RESERVE | MEM_COMMIT, nProtect);
		if (p)
			return static_cast<uint8*>(p);
	}

	return nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: the server's CGameClient array: the MAX_CLIENTS_SDK element block
//          the SDK allocates near engine.dll
//-----------------------------------------------------------------------------
uint8* MaxPlayers_GetGameClients()
{
	if (s_pGameClients)
		return s_pGameClients;

	const size_t nSize = static_cast<size_t>(MAX_CLIENTS_SDK) * GAMECLIENT_SIZE;
	s_pGameClients = MaxPlayers_AllocNearModule(g_EngineDll, nSize, PAGE_READWRITE);

	if (!s_pGameClients)
	{
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "MaxPlayers: no free %zu byte region within 0x%llX of %s for %d server slots\n",
			nSize, NEAR_MODULE_SEARCH_RANGE, g_EngineDll.GetModuleName().c_str(), MAX_CLIENTS_SDK);
	}

	return s_pGameClients;
}

uint8* MaxPlayers_GetClientSlots()
{
	return MaxPlayers_GetGameClients() + GAMECLIENT_ICLIENT_SUBOBJECT;
}

//-----------------------------------------------------------------------------
// Purpose: byte check of a 64-player patch site; a mismatch is fatal
//-----------------------------------------------------------------------------
void MaxPlayers_CheckBytes(const CModule& module, const uint64 nRVA, const uint8* const pExpected, const size_t nLen, const char* const pszSite)
{
	if (nRVA + nLen > module.GetModuleSize())
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "MaxPlayers: %s+0x%llX (%s) is outside the module; %s is not the supported build\n",
			module.GetModuleName().c_str(), nRVA, pszSite, module.GetModuleName().c_str());
	}

	const uint8* const pActual = reinterpret_cast<const uint8*>(module.GetModuleBase() + nRVA);

	if (memcmp(pActual, pExpected, nLen) != 0)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "MaxPlayers: %s+0x%llX (%s) does not hold the expected bytes; %s is not the supported build\n",
			module.GetModuleName().c_str(), nRVA, pszSite, module.GetModuleName().c_str());
	}
}

//-----------------------------------------------------------------------------
// Purpose: writes over code or data of a mapped module
//-----------------------------------------------------------------------------
void MaxPlayers_WriteBytes(const CModule& module, const uint64 nRVA, const uint8* const pBytes, const size_t nLen)
{
	void* const pTarget = reinterpret_cast<void*>(module.GetModuleBase() + nRVA);
	DWORD nOldProtect;

	if (!VirtualProtect(pTarget, nLen, PAGE_EXECUTE_READWRITE, &nOldProtect))
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "MaxPlayers: VirtualProtect of %s+0x%llX failed (%lu)\n",
			module.GetModuleName().c_str(), nRVA, GetLastError());
	}

	memcpy(pTarget, pBytes, nLen);
	VirtualProtect(pTarget, nLen, nOldProtect, &nOldProtect);
	FlushInstructionCache(GetCurrentProcess(), pTarget, nLen);
}

void MaxPlayers_Patch(const CModule& module, const uint64 nRVA, const uint8* const pOld, const uint8* const pNew, const size_t nLen, const char* const pszSite)
{
	MaxPlayers_CheckBytes(module, nRVA, pOld, nLen, pszSite);
	MaxPlayers_WriteBytes(module, nRVA, pNew, nLen);
}

// sv.m_Clients in the stock image and its 19 objects.
static constexpr uint64 SV_CLIENTS_RVA = CGameServer::NATIVE_RVA + CGameServer::STOCK_CLIENTS_OFFSET;
static constexpr uint64 SV_CLIENTS_END_RVA = SV_CLIENTS_RVA + MAX_CLIENTS_STOCK * GAMECLIENT_SIZE;
static_assert(SV_CLIENTS_END_RVA == 0x2998378);

// Distance from one past the stock array to one past the enlarged one.
static constexpr int64 SV_CLIENTS_GROWTH = int64(MAX_CLIENTS_SDK - MAX_CLIENTS_STOCK) * int64(GAMECLIENT_SIZE);

//-----------------------------------------------------------------------------
// Per-slot globals (docs/re/limits.md 1.4.1)
//-----------------------------------------------------------------------------
// CGameServer::SendClientMessages receiver list: CGameClient* [19].
static constexpr uint64 SV_RECEIVERS_RVA = 0x2CAA340;
// Per-slot snapshot byte totals: int[19], added to by +0x144FE0 (called at the
// end of CBaseClient::SendSnapshot with the client slot) for every client whose
// channel has an address of type 2 (real clients and sv_stressbots bots); never
// read. Slot 19 and up wrote into the next globals: +0x2EF4E0 is the index of
// the 60-entry frame time ring at +0x2CAA3E0 (+0x154300), so a bot in slot 20
// sent that ring's writes out of bounds (docs/PLAYERS64.md, defect 1).
static constexpr uint64 SV_SNAPSHOTBYTES_RVA = 0x22EF490;

struct MaxPlayersGlobalSite_t
{
	uint32 m_nRVA;
	uint8 m_nDispOffset;
	uint64 m_nTargetRVA;   // Global the operand addresses.
	uint8 m_Bytes[8];
	uint8 m_nLength;
};

static const MaxPlayersGlobalSite_t s_GlobalSites[] =
{
	// Receiver list (the plan lists seven; +0x155360 is the eighth, an
	// image-base-relative read found by an operand scan of .text).
	{ 0x151C98, 3, SV_RECEIVERS_RVA, { 0x48, 0x8D, 0x1D, 0xA1, 0x86, 0xB5, 0x02 }, 7 },             // lea rbx, receivers
	{ 0x151D02, 3, SV_RECEIVERS_RVA, { 0x4C, 0x8D, 0x35, 0x37, 0x86, 0xB5, 0x02 }, 7 },             // lea r14, receivers
	{ 0x151F66, 3, SV_RECEIVERS_RVA, { 0x4C, 0x8D, 0x2D, 0xD3, 0x83, 0xB5, 0x02 }, 7 },             // lea r13, receivers
	{ 0x151FC2, 3, SV_RECEIVERS_RVA, { 0x4C, 0x8D, 0x2D, 0x77, 0x83, 0xB5, 0x02 }, 7 },             // lea r13, receivers
	{ 0x155075, 3, SV_RECEIVERS_RVA, { 0x4C, 0x8B, 0x2D, 0xC4, 0x52, 0xB5, 0x02 }, 7 },             // mov r13, receivers[0]
	{ 0x155360, 4, SV_RECEIVERS_RVA, { 0x49, 0x8B, 0x8C, 0xC5, 0x40, 0xA3, 0xCA, 0x02 }, 8 },       // mov rcx, [r13(imagebase)+rax*8+receivers]
	{ 0x1554E7, 3, SV_RECEIVERS_RVA, { 0x4C, 0x8D, 0x3D, 0x52, 0x4E, 0xB5, 0x02 }, 7 },             // lea r15, receivers
	{ 0x1555D7, 3, SV_RECEIVERS_RVA, { 0x48, 0x8B, 0x0D, 0x62, 0x4D, 0xB5, 0x02 }, 7 },             // mov rcx, receivers[0]
	// Per-slot snapshot byte totals; the only reference (operand and byte scan of .text).
	{ 0x14504F, 3, SV_SNAPSHOTBYTES_RVA, { 0x01, 0x9C, 0xBE, 0x90, 0xF4, 0x2E, 0x02 }, 7 },       // add [rsi(imagebase)+rdi*4+totals], ebx
};

//-----------------------------------------------------------------------------
// userinfo string table (docs/re/limits.md 1.4.7)
//-----------------------------------------------------------------------------
// CGameServer::CreateEngineStringTables: 'lea r8d,[rsi+20h]' (max entries 32,
// rsi = 0) followed by 'mov [rdi+0D8h],rax' (stores the previous table).
// String tables need a power of two; the entry bits are derived from it.
static constexpr uint64 SV_USERINFO_MAXENTRIES_RVA = 0x150078;
static const uint8 s_UserInfoMaxEntriesBytes[] = { 0x44, 0x8D, 0x46, 0x20, 0x48, 0x89, 0x87, 0xD8, 0x00, 0x00, 0x00 };

static constexpr int MaxPlayers_NextPow2(const int n)
{
	int v = 1;
	while (v < n)
		v <<= 1;
	return v;
}
static constexpr int SV_USERINFO_MAXENTRIES = MaxPlayers_NextPow2(MAX_CLIENTS_SDK);
static_assert(SV_USERINFO_MAXENTRIES == 128);

static constexpr uint64 PAGE_BYTES = 0x1000;

static ServerClientSlotData_t* s_pSlotGlobals = nullptr;
static uint8* s_pUserInfoStub = nullptr;

//-----------------------------------------------------------------------------
// Purpose: new disp32 for an operand moved by 'nDelta'; fatal if it does not fit
//-----------------------------------------------------------------------------
static int32 MaxPlayers_MovedDisp(const QWORD nRVA, const int32 nOld, const int64 nDelta)
{
	const int64 nNew = int64(nOld) + nDelta;

	if (nNew < INT32_MIN || nNew > INT32_MAX)
	{
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "MaxPlayers: displacement at engine.dll+0x%llX does not fit 32 bits after the move (%lld)\n",
			nRVA, nNew);
	}

	return static_cast<int32>(nNew);
}

static void MaxPlayers_PatchDisp(const QWORD nRVA, const uint8* const pBytes, const uint8 nLength, const uint8 nDispOffset, const int64 nDelta)
{
	int32 nOld;
	memcpy(&nOld, pBytes + nDispOffset, sizeof(nOld));

	const int32 nNew = MaxPlayers_MovedDisp(nRVA, nOld, nDelta);

	uint8 newBytes[16];
	memcpy(newBytes, pBytes, nLength);
	memcpy(newBytes + nDispOffset, &nNew, sizeof(nNew));

	MaxPlayers_WriteBytes(g_EngineDll, nRVA, newBytes, nLength);
}

//-----------------------------------------------------------------------------
// Purpose: value of a patched slot literal
//-----------------------------------------------------------------------------
static uint8 MaxPlayers_LiteralValue(const MaxPlayersLiteralKind_t eKind)
{
	switch (eKind)
	{
	case LIT_SLOTS:           return uint8(MAX_CLIENTS_SDK);
	case LIT_LAST_SLOT:       return uint8(MAX_CLIENTS_SDK - 1);
	case LIT_FIRST_NONPLAYER: return uint8(MAX_CLIENTS_SDK + 1);
	case LIT_PLAYERS:         return uint8(MAX_PLAYERS_SDK);
	}

	Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "MaxPlayers: unknown literal kind %d\n", int(eKind));
	return 0;
}

static uint8 MaxPlayers_LiteralStockValue(const MaxPlayersLiteralKind_t eKind)
{
	switch (eKind)
	{
	case LIT_SLOTS:           return uint8(MAX_CLIENTS_STOCK);
	case LIT_LAST_SLOT:       return uint8(MAX_CLIENTS_STOCK - 1);
	case LIT_FIRST_NONPLAYER: return uint8(MAX_CLIENTS_STOCK + 1);
	case LIT_PLAYERS:         return uint8(MAX_CLIENTS_STOCK);
	}

	Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "MaxPlayers: unknown literal kind %d\n", int(eKind));
	return 0;
}

//-----------------------------------------------------------------------------
// Purpose: moves every reference to sv.m_Clients to the SDK block
//-----------------------------------------------------------------------------
static void MaxPlayers_RelocateClients()
{
	const QWORD nOld = g_EngineDll.GetModuleBase() + SV_CLIENTS_RVA;
	const int64 nDelta = int64(reinterpret_cast<QWORD>(MaxPlayers_GetGameClients())) - int64(nOld);

	int nPatched = 0;

	for (size_t i = 0; i < g_nMaxPlayersRelocSites; i++)
	{
		const MaxPlayersRelocSite_t& site = g_MaxPlayersRelocSites[i];
		MaxPlayers_CheckBytes(g_EngineDll, site.m_nRVA, site.m_Bytes, site.m_nLength, "sv.m_Clients reference");

		if (site.m_eRule == RELOC_NONE)
			continue;

		const int64 nMove = (site.m_eRule == RELOC_D_PLUS_G) ? nDelta + SV_CLIENTS_GROWTH : nDelta;
		MaxPlayers_PatchDisp(site.m_nRVA, site.m_Bytes, site.m_nLength, site.m_nDispOffset, nMove);
		nPatched++;
	}

	DevMsg(eDLL_T::ENGINE, "MaxPlayers: %d server slots at %p (stock %p), %d references moved\n",
		MAX_CLIENTS_SDK, MaxPlayers_GetGameClients(), reinterpret_cast<void*>(nOld), nPatched);
}

//-----------------------------------------------------------------------------
// Purpose: raises the literal slot bounds
//-----------------------------------------------------------------------------
static void MaxPlayers_PatchLiterals()
{
	for (size_t i = 0; i < g_nMaxPlayersLiteralSites; i++)
	{
		const MaxPlayersLiteralSite_t& site = g_MaxPlayersLiteralSites[i];
		MaxPlayers_CheckBytes(g_EngineDll, site.m_nRVA, site.m_Bytes, site.m_nLength, "slot bound");

		if (site.m_Bytes[site.m_nImmOffset] != MaxPlayers_LiteralStockValue(site.m_eKind))
		{
			Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "MaxPlayers: slot bound table row engine.dll+0x%X has the wrong immediate offset\n", site.m_nRVA);
		}

		if (site.m_eWhen == LIT_NOT_APPLIED)
			continue;

		const uint8 nValue = MaxPlayers_LiteralValue(site.m_eKind);
		MaxPlayers_WriteBytes(g_EngineDll, site.m_nRVA + site.m_nImmOffset, &nValue, sizeof(nValue));
	}
}

//-----------------------------------------------------------------------------
// Purpose: moves the receiver list and the snapshot byte totals
//-----------------------------------------------------------------------------
static void MaxPlayers_RelocateSlotGlobals()
{
	// This is SDK-owned relocated storage, not a native server layout.
	static_assert(offsetof(ServerClientSlotData_t, m_SnapshotBytes) + sizeof(int32) * MAX_CLIENTS_SDK <= sizeof(ServerClientSlotData_t));

	s_pSlotGlobals = reinterpret_cast<ServerClientSlotData_t*>(
		MaxPlayers_AllocNearModule(g_EngineDll, sizeof(ServerClientSlotData_t), PAGE_READWRITE));

	if (!s_pSlotGlobals)
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "MaxPlayers: no memory near engine.dll for the per-slot globals\n");

	for (const MaxPlayersGlobalSite_t& site : s_GlobalSites)
	{
		MaxPlayers_CheckBytes(g_EngineDll, site.m_nRVA, site.m_Bytes, site.m_nLength, "per-slot global reference");

		const void* pNew = nullptr;

		switch (site.m_nTargetRVA)
		{
		case SV_RECEIVERS_RVA: pNew = s_pSlotGlobals->m_Receivers; break;
		case SV_SNAPSHOTBYTES_RVA: pNew = s_pSlotGlobals->m_SnapshotBytes; break;
		default: Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "MaxPlayers: per-slot global site engine.dll+0x%X has no target\n", site.m_nRVA);
		}

		const int64 nDelta = int64(reinterpret_cast<QWORD>(pNew)) - int64(g_EngineDll.GetModuleBase() + site.m_nTargetRVA);

		MaxPlayers_PatchDisp(site.m_nRVA, site.m_Bytes, site.m_nLength, site.m_nDispOffset, nDelta);
	}
}

//-----------------------------------------------------------------------------
// Purpose: userinfo gets a power of two entries that covers every slot
//-----------------------------------------------------------------------------
static void MaxPlayers_PatchUserInfoTable()
{
	MaxPlayers_CheckBytes(g_EngineDll, SV_USERINFO_MAXENTRIES_RVA, s_UserInfoMaxEntriesBytes, sizeof(s_UserInfoMaxEntriesBytes), "userinfo max entries");

	// The 11 bytes become 'call stub' and NOPs; the stub does both original
	// instructions with the new entry count. 'mov r8d, imm32' needs more room
	// than the 4-byte 'lea'.
	const int32 nEntries = SV_USERINFO_MAXENTRIES;
	uint8 stub[16] = {
		0x48, 0x89, 0x87, 0xD8, 0x00, 0x00, 0x00, // mov [rdi+0D8h], rax
		0x41, 0xB8, 0x00, 0x00, 0x00, 0x00,       // mov r8d, nEntries
		0xC3,                                     // ret
	};
	memcpy(&stub[9], &nEntries, sizeof(nEntries));

	s_pUserInfoStub = MaxPlayers_AllocNearModule(g_EngineDll, sizeof(stub), PAGE_READWRITE);
	if (!s_pUserInfoStub)
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "MaxPlayers: no memory near engine.dll for the userinfo stub\n");

	memcpy(s_pUserInfoStub, stub, sizeof(stub));

	DWORD nOldProtect;
	VirtualProtect(s_pUserInfoStub, sizeof(stub), PAGE_EXECUTE_READ, &nOldProtect);
	FlushInstructionCache(GetCurrentProcess(), s_pUserInfoStub, sizeof(stub));

	constexpr size_t nCallLength = 5;
	const QWORD nCallSite = g_EngineDll.GetModuleBase() + SV_USERINFO_MAXENTRIES_RVA;
	const int32 nRel = MaxPlayers_MovedDisp(SV_USERINFO_MAXENTRIES_RVA, 0,
		int64(reinterpret_cast<QWORD>(s_pUserInfoStub)) - int64(nCallSite + nCallLength));

	uint8 call[sizeof(s_UserInfoMaxEntriesBytes)];
	memset(call, 0x90, sizeof(call));
	call[0] = 0xE8;
	memcpy(&call[1], &nRel, sizeof(nRel));

	MaxPlayers_WriteBytes(g_EngineDll, SV_USERINFO_MAXENTRIES_RVA, call, sizeof(call));
}

//-----------------------------------------------------------------------------
// Purpose: makes the pages wholly inside the old array inaccessible
//-----------------------------------------------------------------------------
static void MaxPlayers_GuardOldClients()
{
	const QWORD nBase = g_EngineDll.GetModuleBase();
	const QWORD nStart = (nBase + SV_CLIENTS_RVA + PAGE_BYTES - 1) & ~(PAGE_BYTES - 1);
	const QWORD nEnd = (nBase + SV_CLIENTS_END_RVA) & ~(PAGE_BYTES - 1);

	DWORD nOldProtect;
	if (!VirtualProtect(reinterpret_cast<void*>(nStart), nEnd - nStart, PAGE_NOACCESS, &nOldProtect))
	{
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "MaxPlayers: guarding the old client array failed (%lu)\n", GetLastError());
	}

	Msg(eDLL_T::ENGINE, "MaxPlayers: old client array guarded, engine.dll+0x%llX..+0x%llX\n", nStart - nBase, nEnd - nBase);
}

int SV_GetClientCount()
{
	return *g_pnSvClientSlotCount;
}

IClient* SV_GetClient(const int nSlot)
{
	Assert(nSlot >= 0 && nSlot < SV_GetClientCount());
	return reinterpret_cast<IClient*>(g_pSvClientSlots + static_cast<size_t>(nSlot) * GAMECLIENT_SIZE);
}

///////////////////////////////////////////////////////////////////////////////

ON_DLL_LOAD("engine.dll", VMaxPlayersClientsBindings, [](CModule&)
{
	g_pSvClientSlots = MaxPlayers_GetClientSlots();
	CGameServer* const pServer = g_EngineDll.Offset(CGameServer::NATIVE_RVA).RCast<CGameServer*>();
	g_pnSvClientSlotCount = &pServer->m_nMaxClients;
	LogVarAdr("sv.m_Clients", g_pSvClientSlots);
	LogVarAdr("sv.m_nMaxClients", g_pnSvClientSlotCount);
	LogVarAdr("sv.m_Clients (SDK)", MaxPlayers_GetGameClients());
});

ON_DLL_LOAD("engine.dll", VMaxPlayersClientsPatches, [](CModule&)
{
	// Code patches, not detours: they are made once and stay, because the
	// moved array is in use until the process exits.

	MaxPlayers_RelocateClients();
	MaxPlayers_PatchLiterals();
	MaxPlayers_RelocateSlotGlobals();
	MaxPlayers_PatchUserInfoTable();

	if (MaxPlayers_GuardEnabled())
		MaxPlayers_GuardOldClients();
});

static void(*CGameServer__ExecGameTypeCfg)(CGameServer*, const char*);

void CGameServer::ExecGameTypeCfg(const char* pszMapName)
{
	CGameServer__ExecGameTypeCfg(this, pszMapName);
	const int nPlaylistMaxPlayers = Playlist_GetMaxPlayers();
	if (nPlaylistMaxPlayers > m_nMaxClients)
		SetMaxClients(nPlaylistMaxPlayers);
}

DECLARE_HOOK(CGameServer_ExecGameTypeCfg,
	"engine.dll + 0x153260 : 40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 40",
	&CGameServer__ExecGameTypeCfg, &CGameServer::ExecGameTypeCfg, [] { return !IsDedicated(); });

// Stock CVEngineServer::PlayerTrueTeamSwitch flips the player's matchmaking
// team field (+0x4724) instead of their live team (+0x300). On direct-connect
// listen and dedicated servers (+0x4724 == 0), the first TrueTeamSwitch() on
// an IMC (team 2) player therefore computes (0 == 2) + 2 = 2 and leaves them
// on IMC. Sync +0x4724 from +0x300 before running the engine switch.
constexpr ptrdiff_t GAMECLIENT_TEAM_OFFSET = 0x300;
constexpr ptrdiff_t GAMECLIENT_MM_TEAM_OFFSET = 0x4724;

DECLARE_HOOK(CVEngineServer_PlayerTrueTeamSwitch,
	"engine.dll + 0x15CC00 : 48 83 EC 28 83 FA 01 7C 69 3B 15 0D CB 4F 02 7F 61",
	[](auto& hook, void* const thisptr, const int nPlayerIndex) -> void
{
	if (nPlayerIndex >= 1 && nPlayerIndex <= SV_GetClientCount())
	{
		uint8* const pClient = MaxPlayers_GetGameClients() + static_cast<size_t>(nPlayerIndex - 1) * GAMECLIENT_SIZE;
		const int nCurrentTeam = *reinterpret_cast<const int*>(pClient + GAMECLIENT_TEAM_OFFSET);
		if (nCurrentTeam == 2 || nCurrentTeam == 3)
			*reinterpret_cast<int*>(pClient + GAMECLIENT_MM_TEAM_OFFSET) = nCurrentTeam;
	}

	hook.Original(thisptr, nPlayerIndex);
});

//-----------------------------------------------------------------------------
// Join/leave profiling. The hooks below add no work while delta_load_profile
// is off: the convar test is the only cost.
//-----------------------------------------------------------------------------
constexpr double SERVER_SEND_FRAME_HITCH_MS = 4.0;

DECLARE_HOOK(VPerf_CGameServer__SendClientMessages,
	"engine.dll + 0x151CD0 : 48 89 5C 24 18 48 89 6C 24 20 48 89 4C 24 08 56 41 54 41 55 41 56 41 57 48 83 EC 30 45 33 FF 48 89 7C 24 68 48 8D 99 E0 01 00 00 44 0F B6 E2 41",
	[](auto& hook, CGameServer* pServer, bool bSendSnapshots) -> int64
{
	if (!HostTransition_ProfileEnabled())
		return hook.Original(pServer, bSendSnapshots);

	const auto start = std::chrono::steady_clock::now();
	const int64 nResult = hook.Original(pServer, bSendSnapshots);
	const double flMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();

	if (flMs >= SERVER_SEND_FRAME_HITCH_MS)
	{
		char szDetail[64];
		snprintf(szDetail, sizeof(szDetail), "clients=%d", SV_GetClientCount());
		HostTransition_ProfileMarkMs("server-send-client-messages", flMs, szDetail);
	}
	return nResult;
});
