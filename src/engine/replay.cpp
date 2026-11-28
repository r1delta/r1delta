//=============================================================================//
//
// Purpose: Kill replay with MAX_CLIENTS_SDK server slots (docs/REPLAY64.md).
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/memstd.h"
#include "engine/replay.h"
#include "engine/server/sv_server.h"

//-----------------------------------------------------------------------------
// Layouts. Stock values are pinned to the disassembly by static_asserts; the
// SDK values follow from MAX_CLIENTS_SDK with the same formulas.
//-----------------------------------------------------------------------------
static constexpr ptrdiff_t Replay_AlignUp(const ptrdiff_t n, const ptrdiff_t a) { return (n + a - 1) / a * a; }

// bf_write (0x20 bytes; constructor loop of +0x1ACD90).
static constexpr ptrdiff_t BFWRITE_SIZE = sizeof(bf_write);

// CReplayFrame: three message streams per slot from +0x220 (reliable,
// unreliable, voice [INFERENCE: from the order SendSnapshot sends them]), then
// one float per slot (the slot's CGameClient replay time when the frame was
// taken, searched by +0x1AD8F0).
static constexpr int REPLAYFRAME_STREAMS = CReplayFrame::STREAMS_PER_CLIENT;
static constexpr ptrdiff_t REPLAYFRAME_MESSAGES = offsetof(CReplayFrame, m_Messages);
static constexpr ptrdiff_t REPLAYFRAME_SLOT_STRIDE = REPLAYFRAME_STREAMS * BFWRITE_SIZE;
static constexpr ptrdiff_t REPLAYFRAME_ALIGN = 8;

static constexpr ptrdiff_t ReplayFrame_Times(const int nSlots) { return REPLAYFRAME_MESSAGES + nSlots * REPLAYFRAME_SLOT_STRIDE; }
static constexpr ptrdiff_t ReplayFrame_Size(const int nSlots) { return Replay_AlignUp(ReplayFrame_Times(nSlots) + nSlots * ptrdiff_t(sizeof(float)), REPLAYFRAME_ALIGN); }

static_assert(ReplayFrame_Times(MAX_CLIENTS_STOCK) == 0x940);
static_assert(ReplayFrame_Size(MAX_CLIENTS_STOCK) == 0x990);

static constexpr ptrdiff_t REPLAYFRAME_TIMES_SDK = ReplayFrame_Times(MAX_CLIENTS_SDK);
static constexpr ptrdiff_t REPLAYFRAME_SIZE_SDK = ReplayFrame_Size(MAX_CLIENTS_SDK);
static_assert(REPLAYFRAME_TIMES_SDK == 0x1A80 && REPLAYFRAME_SIZE_SDK == 0x1B88);
static_assert(REPLAYFRAME_TIMES_SDK == offsetof(CReplayFrame, m_ReplayTimes));
static_assert(REPLAYFRAME_SIZE_SDK == sizeof(CReplayFrame));

// CReplayServer (constructor +0x1AD070): IGameEventListener2 at +0,
// CServerClientFrameManager at +8 (frame list head +0x10), proxy client +0x50,
// CReplayDemoRecorder at +0x58, last tick +0x6F0, embedded CReplayFrame
// +0x6F8, bool[19] "do not record this slot" behind it, a bit vector with one
// bit per slot at +0x1764 (only read, by the replay demo request +0x1A8F00).
static constexpr ptrdiff_t REPLAYSERVER_SIZE_STOCK = CReplayServer::STOCK_SIZE;
static constexpr ptrdiff_t REPLAYSERVER_FRAME_STOCK = 0x6F8;
static constexpr ptrdiff_t REPLAYSERVER_NORECORD_STOCK = REPLAYSERVER_FRAME_STOCK + ReplayFrame_Size(MAX_CLIENTS_STOCK);
static constexpr ptrdiff_t REPLAYSERVER_DOWNLOADING = CReplayServer::DOWNLOADING_OFFSET;
static constexpr int REPLAYSERVER_DOWNLOADING_CLEARED = 2; // dwords the engine clears (one qword store)

static_assert(REPLAYSERVER_NORECORD_STOCK == 0x1088);

// SDK: the embedded frame and the flags move to a tail behind the stock object.
static constexpr ptrdiff_t REPLAYSERVER_ALIGN = 16;
static constexpr ptrdiff_t REPLAYSERVER_FRAME_SDK = Replay_AlignUp(REPLAYSERVER_SIZE_STOCK, REPLAYSERVER_ALIGN);
static constexpr ptrdiff_t REPLAYSERVER_NORECORD_SDK = REPLAYSERVER_FRAME_SDK + REPLAYFRAME_SIZE_SDK;
static constexpr ptrdiff_t REPLAYSERVER_SIZE_SDK = Replay_AlignUp(REPLAYSERVER_NORECORD_SDK + MAX_CLIENTS_SDK, REPLAYSERVER_ALIGN);
static_assert(REPLAYSERVER_FRAME_SDK == 0x1770 && REPLAYSERVER_NORECORD_SDK == 0x32F8 && REPLAYSERVER_SIZE_SDK == 0x3340);
static_assert(REPLAYSERVER_FRAME_SDK == offsetof(CReplayServer, m_Frame));
static_assert(REPLAYSERVER_NORECORD_SDK == offsetof(CReplayServer, m_DoNotRecord));
static_assert(REPLAYSERVER_SIZE_SDK == sizeof(CReplayServer));

// The bit vector holds every slot inside the stock object.
static constexpr int REPLAYSERVER_DOWNLOADING_DWORDS = CReplayServer::DOWNLOADING_DWORDS;
static_assert(REPLAYSERVER_DOWNLOADING + REPLAYSERVER_DOWNLOADING_DWORDS * 4 <= REPLAYSERVER_SIZE_STOCK);

// Stock members nothing references after the move (guarded with -maxplayersguard).
static constexpr ptrdiff_t REPLAYSERVER_DEAD_BEGIN = REPLAYSERVER_FRAME_STOCK;
static constexpr ptrdiff_t REPLAYSERVER_DEAD_END = REPLAYSERVER_NORECORD_STOCK + MAX_CLIENTS_STOCK;
static constexpr uint8 REPLAYSERVER_DEAD_FILL = 0xFD;

// CGameClient (full object): replay time, written by IVEngineServer +0x15DE30.
static constexpr ptrdiff_t GAMECLIENT_REPLAY_TIME = 0x2B934;

//-----------------------------------------------------------------------------
// Patch sites
//-----------------------------------------------------------------------------
enum class ReplaySiteOperand_t : uint8
{
	SERVER_SIZE,     // imm32: sizeof(CReplayServer)
	FRAME_SIZE,      // imm32: sizeof(CReplayFrame)
	SLOT_COUNT,      // imm32: client slots
	FRAME_MEMBER,    // disp32/imm32: server offset inside the embedded frame
	NORECORD_MEMBER, // disp32: server offset inside the bool array
	FRAME_TIMES,     // disp32: frame offset of the time array
};

struct ReplaySite_t
{
	uint32 m_nRVA;
	uint8 m_Bytes[9];
	uint8 m_nLength;
	uint8 m_nOperandOffset; // a 32-bit operand
	ReplaySiteOperand_t m_eOperand;
	const char* m_pszWhat;
};

static const ReplaySite_t s_ReplaySites[] =
{
	{ 0x152D98, { 0xB9, 0x70, 0x17, 0x00, 0x00 }, 5, 1, ReplaySiteOperand_t::SERVER_SIZE, "server activation +0x152B70: operator new(sizeof(CReplayServer))" },
	{ 0x1AD1F9, { 0xBA, 0x70, 0x17, 0x00, 0x00 }, 5, 1, ReplaySiteOperand_t::SERVER_SIZE, "CReplayServer scalar deleting destructor: sized delete" },
	{ 0x1ACE3B, { 0xBA, 0x90, 0x09, 0x00, 0x00 }, 5, 1, ReplaySiteOperand_t::FRAME_SIZE, "CReplayFrame scalar deleting destructor: sized delete" },
	{ 0x1AD09C, { 0x48, 0x8D, 0x8F, 0xF8, 0x06, 0x00, 0x00 }, 7, 3, ReplaySiteOperand_t::FRAME_MEMBER, "CReplayServer ctor: lea rcx, [rdi+6F8h] (embedded frame ctor)" },
	{ 0x1AD2EE, { 0x48, 0x89, 0x87, 0xF8, 0x06, 0x00, 0x00 }, 7, 3, ReplaySiteOperand_t::FRAME_MEMBER, "CReplayServer dtor: embedded frame vtable" },
	{ 0x1AD2F5, { 0x48, 0x8D, 0x8F, 0xF8, 0x06, 0x00, 0x00 }, 7, 3, ReplaySiteOperand_t::FRAME_MEMBER, "CReplayServer dtor: embedded frame buffers" },
	{ 0x1AD302, { 0x48, 0x8D, 0x8F, 0xF8, 0x06, 0x00, 0x00 }, 7, 3, ReplaySiteOperand_t::FRAME_MEMBER, "CReplayServer dtor: embedded frame base dtor" },
	{ 0x1ADA6E, { 0x48, 0x81, 0xC1, 0xF8, 0x06, 0x00, 0x00 }, 7, 3, ReplaySiteOperand_t::FRAME_MEMBER, "replay stop +0x1ADA50: add rcx, 6F8h (embedded frame buffers)" },
	{ 0x1AD36E, { 0x48, 0x8D, 0x9E, 0x24, 0x09, 0x00, 0x00 }, 7, 3, ReplaySiteOperand_t::FRAME_MEMBER, "replay start +0x1AD340: lea rbx, [rsi+924h] (stream buffers)" },
	{ 0x1AD8A0, { 0x48, 0x8D, 0x96, 0x18, 0x09, 0x00, 0x00 }, 7, 3, ReplaySiteOperand_t::FRAME_MEMBER, "record message +0x1AD840: lea rdx, [rsi+918h] (slot streams)" },
	{ 0x1AD18E, { 0x48, 0x89, 0x8F, 0x88, 0x10, 0x00, 0x00 }, 7, 3, ReplaySiteOperand_t::NORECORD_MEMBER, "CReplayServer ctor: clear flags 0..7" },
	{ 0x1AD195, { 0x48, 0x89, 0x8F, 0x90, 0x10, 0x00, 0x00 }, 7, 3, ReplaySiteOperand_t::NORECORD_MEMBER, "CReplayServer ctor: clear flags 8..15" },
	{ 0x1AD19C, { 0x66, 0x89, 0x8F, 0x98, 0x10, 0x00, 0x00 }, 7, 3, ReplaySiteOperand_t::NORECORD_MEMBER, "CReplayServer ctor: clear flags 16..17" },
	{ 0x1AD1A3, { 0x88, 0x8F, 0x9A, 0x10, 0x00, 0x00 }, 6, 2, ReplaySiteOperand_t::NORECORD_MEMBER, "CReplayServer ctor: clear flag 18" },
	{ 0x1AD561, { 0x48, 0x89, 0x86, 0x88, 0x10, 0x00, 0x00 }, 7, 3, ReplaySiteOperand_t::NORECORD_MEMBER, "replay start: set flags 0..7" },
	{ 0x1AD568, { 0x48, 0x89, 0x86, 0x90, 0x10, 0x00, 0x00 }, 7, 3, ReplaySiteOperand_t::NORECORD_MEMBER, "replay start: set flags 8..15" },
	{ 0x1AD56F, { 0x66, 0x89, 0x86, 0x98, 0x10, 0x00, 0x00 }, 7, 3, ReplaySiteOperand_t::NORECORD_MEMBER, "replay start: set flags 16..17" },
	{ 0x1AD576, { 0x88, 0x86, 0x9A, 0x10, 0x00, 0x00 }, 6, 2, ReplaySiteOperand_t::NORECORD_MEMBER, "replay start: set flag 18" },
	{ 0x1AD595, { 0x44, 0x88, 0xBC, 0x30, 0x88, 0x10, 0x00, 0x00 }, 8, 4, ReplaySiteOperand_t::NORECORD_MEMBER, "replay start: clear the proxy's flag" },
	{ 0x1AD865, { 0x80, 0xBC, 0x37, 0x88, 0x10, 0x00, 0x00, 0x00 }, 8, 3, ReplaySiteOperand_t::NORECORD_MEMBER, "record message: test the slot's flag" },
	{ 0x13CC56, { 0xC6, 0x84, 0x08, 0x88, 0x10, 0x00, 0x00, 0x01 }, 8, 3, ReplaySiteOperand_t::NORECORD_MEMBER, "client signon state +0x13CB10: set the slot's flag" },
	{ 0x143A5A, { 0xC6, 0x84, 0x08, 0x88, 0x10, 0x00, 0x00, 0x00 }, 8, 3, ReplaySiteOperand_t::NORECORD_MEMBER, "client spawn +0x1438B0: clear the slot's flag" },
	{ 0x14444A, { 0x80, 0xBC, 0x08, 0x88, 0x10, 0x00, 0x00, 0x00 }, 8, 3, ReplaySiteOperand_t::NORECORD_MEMBER, "client message send +0x1443D0: test the slot's flag" },
	{ 0x1AD375, { 0xBD, 0x13, 0x00, 0x00, 0x00 }, 5, 1, ReplaySiteOperand_t::SLOT_COUNT, "replay start: stream buffers for every slot" },
	{ 0x1AD01B, { 0xBE, 0x13, 0x00, 0x00, 0x00 }, 5, 1, ReplaySiteOperand_t::SLOT_COUNT, "CReplayFrame buffer release +0x1AD000: every slot" },
	{ 0x1ACE7C, { 0x48, 0xC7, 0x44, 0x24, 0x20, 0x13, 0x00, 0x00, 0x00 }, 9, 5, ReplaySiteOperand_t::SLOT_COUNT, "CReplayFrame::CopyMessages +0x1ACE60: every slot" },
	{ 0x1AD960, { 0xF3, 0x0F, 0x10, 0x94, 0x98, 0x40, 0x09, 0x00, 0x00 }, 9, 5, ReplaySiteOperand_t::FRAME_TIMES, "frame by slot time +0x1AD8F0: first read" },
	{ 0x1AD98D, { 0xF3, 0x0F, 0x10, 0x8C, 0x99, 0x40, 0x09, 0x00, 0x00 }, 9, 5, ReplaySiteOperand_t::FRAME_TIMES, "frame by slot time +0x1AD8F0: second read" },
};

//-----------------------------------------------------------------------------
// CReplayFrame::CReplayFrame +0x1ACD90: the stream constructor loop count is
// 'lea ecx, [rdx+39h]' (rdx = 0; 19 * 3 streams), which has no room for more
// than 127. The 13 bytes from it to the loop head (the count, an independent
// store and 6 bytes of alignment padding; no branch targets them) are rewritten
// with the same store first and a 32-bit count:
//   1acdd3: lea  ecx, [rdx+39h]           ->  mov  [rbx+10h], rdx
//   1acdd6: mov  [rbx+10h], rdx           ->  mov  ecx, <slots * 3>
//   1acdda: nop  word [rax+rax+00h]       ->  nop  dword [rax+00h]
//   1acde0: loop head (rcx counts down)
//-----------------------------------------------------------------------------
static constexpr uint64 REPLAYFRAME_CTOR_COUNT_RVA = 0x1ACDD3;
static constexpr uint8 s_FrameCtorCount[] = { 0x8D, 0x4A, MAX_CLIENTS_STOCK * REPLAYFRAME_STREAMS, 0x48, 0x89, 0x53, 0x10, 0x66, 0x0F, 0x1F, 0x44, 0x00, 0x00 };
static constexpr uint32 REPLAYFRAME_CTOR_COUNT_SDK = MAX_CLIENTS_SDK * REPLAYFRAME_STREAMS;
static constexpr uint8 s_FrameCtorCountSDK[] = {
	0x48, 0x89, 0x53, 0x10,                     // mov  [rbx+10h], rdx
	0xB9, uint8(REPLAYFRAME_CTOR_COUNT_SDK), uint8(REPLAYFRAME_CTOR_COUNT_SDK >> 8),
	uint8(REPLAYFRAME_CTOR_COUNT_SDK >> 16), uint8(REPLAYFRAME_CTOR_COUNT_SDK >> 24), // mov ecx, count
	0x0F, 0x1F, 0x40, 0x00,                     // nop  dword [rax+00h]
};
static_assert(sizeof(s_FrameCtorCount) == sizeof(s_FrameCtorCountSDK));

//-----------------------------------------------------------------------------
// GetPlayerLimits +0x150640 adds a slot to the player limit (and to the limit
// stored at sv+0x33EF44) while the replay server has a proxy:
//   150747: inc eax
//   150749: inc dword ptr [rbx+33EF44h]
// The proxy uses slot MAX_CLIENTS_SDK - 1 = MAX_PLAYERS_SDK, so with the extra
// slot sv.m_nMaxClients would reach the proxy's slot and the game DLL's
// 1..maxClients loops its entity index MAX_CLIENTS_SDK, one past its per-player
// arrays. Without it the proxy stays above m_nMaxClients on every map, as on a
// stock first map (the replay server is created after the first map's limits).
// Both become NOPs of the same length.
//-----------------------------------------------------------------------------
static constexpr uint64 SV_REPLAY_EXTRA_SLOT_RVA = 0x150747;
static constexpr uint8 s_ReplayExtraSlot[] = { 0xFF, 0xC0, 0xFF, 0x83, 0x44, 0xEF, 0x33, 0x00 };
static constexpr uint8 s_ReplayExtraSlotNop[] = { 0x66, 0x90, 0x66, 0x0F, 0x1F, 0x44, 0x00, 0x00 };
static_assert(sizeof(s_ReplayExtraSlot) == sizeof(s_ReplayExtraSlotNop));

//-----------------------------------------------------------------------------
// Purpose: operand of a site in the stock or the SDK layout; the stock value
//          is the site's own operand for the size and count kinds, and the
//          member kinds move the operand by the distance of their member
//-----------------------------------------------------------------------------
static int64 Replay_SiteOperand(const ReplaySiteOperand_t eOperand, const int32 nStock, const bool bSDK)
{
	switch (eOperand)
	{
	case ReplaySiteOperand_t::SERVER_SIZE:
		return bSDK ? REPLAYSERVER_SIZE_SDK : REPLAYSERVER_SIZE_STOCK;
	case ReplaySiteOperand_t::FRAME_SIZE:
		return bSDK ? REPLAYFRAME_SIZE_SDK : ReplayFrame_Size(MAX_CLIENTS_STOCK);
	case ReplaySiteOperand_t::SLOT_COUNT:
		return bSDK ? MAX_CLIENTS_SDK : MAX_CLIENTS_STOCK;
	case ReplaySiteOperand_t::FRAME_TIMES:
		return bSDK ? REPLAYFRAME_TIMES_SDK : ReplayFrame_Times(MAX_CLIENTS_STOCK);
	case ReplaySiteOperand_t::FRAME_MEMBER:
		if (nStock < REPLAYSERVER_FRAME_STOCK || nStock >= REPLAYSERVER_NORECORD_STOCK)
			break;
		return bSDK ? nStock - REPLAYSERVER_FRAME_STOCK + REPLAYSERVER_FRAME_SDK : nStock;
	case ReplaySiteOperand_t::NORECORD_MEMBER:
		if (nStock < REPLAYSERVER_NORECORD_STOCK || nStock >= REPLAYSERVER_NORECORD_STOCK + MAX_CLIENTS_STOCK)
			break;
		return bSDK ? nStock - REPLAYSERVER_NORECORD_STOCK + REPLAYSERVER_NORECORD_SDK : nStock;
	}

	return INT64_MIN;
}

//-----------------------------------------------------------------------------
// Purpose: byte checks and patches of the replay server and frame layout
//-----------------------------------------------------------------------------
static void Replay_PatchLayout()
{
	for (const ReplaySite_t& site : s_ReplaySites)
	{
		int32 nStock;
		memcpy(&nStock, &site.m_Bytes[site.m_nOperandOffset], sizeof(nStock));

		// The table and the layout constants agree before anything is written.
		if (Replay_SiteOperand(site.m_eOperand, nStock, false) != nStock)
			Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "MaxPlayers: replay site engine.dll+0x%X (%s) does not hold the stock layout\n", site.m_nRVA, site.m_pszWhat);

		const int64 nSDK = Replay_SiteOperand(site.m_eOperand, nStock, true);
		if (nSDK < INT32_MIN || nSDK > INT32_MAX)
			Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "MaxPlayers: replay site engine.dll+0x%X (%s): operand does not fit 32 bits\n", site.m_nRVA, site.m_pszWhat);

		const int32 nNew = static_cast<int32>(nSDK);

		uint8 newBytes[sizeof(site.m_Bytes)];
		memcpy(newBytes, site.m_Bytes, site.m_nLength);
		memcpy(&newBytes[site.m_nOperandOffset], &nNew, sizeof(nNew));

		MaxPlayers_Patch(g_EngineDll, site.m_nRVA, site.m_Bytes, newBytes, site.m_nLength, site.m_pszWhat);
	}

	MaxPlayers_Patch(g_EngineDll, REPLAYFRAME_CTOR_COUNT_RVA, s_FrameCtorCount, s_FrameCtorCountSDK, sizeof(s_FrameCtorCount),
		"CReplayFrame ctor: stream count");
	MaxPlayers_Patch(g_EngineDll, SV_REPLAY_EXTRA_SLOT_RVA, s_ReplayExtraSlot, s_ReplayExtraSlotNop, sizeof(s_ReplayExtraSlot),
		"GetPlayerLimits: replay slot added to the limit");
}

//-----------------------------------------------------------------------------
// -maxplayersguard: the stock frame and flags are filled with a pattern once
// the server is started and checked on every frame taken; nothing may touch them.
//-----------------------------------------------------------------------------
static const void* s_pGuardedReplayServer = nullptr;

static void Replay_CheckDeadMembers(const uint8* const pServer)
{
	if (pServer != s_pGuardedReplayServer)
		return;

	for (ptrdiff_t i = REPLAYSERVER_DEAD_BEGIN; i < REPLAYSERVER_DEAD_END; i++)
	{
		if (pServer[i] != REPLAYSERVER_DEAD_FILL)
		{
			Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "MaxPlayers: the stock replay server member at +0x%llX was written (0x%02X): a reference was not moved\n",
				static_cast<long long>(i), pServer[i]);
		}
	}
}

static void Replay_FillDeadMembers(uint8* const pServer)
{
	if (!MaxPlayers_GuardEnabled())
		return;

	memset(pServer + REPLAYSERVER_DEAD_BEGIN, REPLAYSERVER_DEAD_FILL, REPLAYSERVER_DEAD_END - REPLAYSERVER_DEAD_BEGIN);
	s_pGuardedReplayServer = pServer;
}

CReplayFrame* CReplayFrame::Create()
{
	return CReplayFrame__CReplayFrame(v_EngineOperatorNew(REPLAYFRAME_SIZE_SDK));
}

void CReplayFrame::CopyMessages(const CReplayFrame* const pOther)
{
	CReplayFrame__CopyMessages(this, pOther);
}


//-----------------------------------------------------------------------------
// Purpose: replay start: every slot is first marked as not recorded (the
//          engine marks its stock 19 and clears the proxy's flag), and the
//          bit vector words the engine never clears are cleared
//-----------------------------------------------------------------------------
void CReplayServer::Start()
{
	CReplayServer* const pServer = *g_ppReplayServer;
	Replay_CheckDeadMembers(reinterpret_cast<const uint8*>(pServer));

	memset(pServer->m_DoNotRecord, 1, MAX_CLIENTS_SDK);

	for (int i = REPLAYSERVER_DOWNLOADING_CLEARED; i < REPLAYSERVER_DOWNLOADING_DWORDS; i++)
		pServer->m_Downloading[i] = 0;

	CReplayServer__Start();

	Replay_FillDeadMembers(reinterpret_cast<uint8*>(pServer));
}

//-----------------------------------------------------------------------------
// Purpose: the engine's +0x1AD600 for every slot. Called once per tick for the
//          replay proxy's frame: the embedded frame takes the tick's snapshot
//          and transmit bits, a new heap frame gets the proxy's frame and the
//          messages recorded for every slot during the tick and is appended to
//          the frame list, the embedded streams are emptied and its snapshot
//          released, and the new frame keeps every slot's replay time.
// Input  : *pUnused - not read by the engine either
//          *pProxyFrame - CServerClientFrame of the proxy for this tick
// Output : the new CReplayFrame
//-----------------------------------------------------------------------------
CReplayFrame* CReplayServer::TakeFrame(void* const pUnused, const CServerClientFrame* const pProxyFrame)
{
	NOTE_UNUSED(pUnused);

	CReplayServer* const pServer = *g_ppReplayServer;
	CReplayFrame* const pEmbedded = &pServer->m_Frame;
	const int nTick = pProxyFrame->m_nTickCount;

	Replay_CheckDeadMembers(reinterpret_cast<const uint8*>(pServer));

	pServer->m_nLastTick = nTick;
	pEmbedded->SetSnapshot(pProxyFrame->m_pSnapshot);
	pEmbedded->m_nTickCount = nTick;
	memcpy(pEmbedded->m_TransmitEntity.Base(), pProxyFrame->m_TransmitEntity.Base(), CServerClientFrame::TRANSMIT_BYTES);

	CReplayFrame* const pFrame = CReplayFrame::Create();
	pFrame->CopyFrame(pProxyFrame);
	pFrame->CopyMessages(pEmbedded);

	CServerClientFrame** ppLink = &pServer->m_Frames;
	while (*ppLink)
		ppLink = &(*ppLink)->m_pNext;
	*ppLink = pFrame;

	for (int nSlot = 0; nSlot < MAX_CLIENTS_SDK; nSlot++)
	{
		for (int nStream = 0; nStream < REPLAYFRAME_STREAMS; nStream++)
		{
			bf_write& stream = pEmbedded->m_Messages[nSlot][nStream];
			stream.m_iCurBit = 0;
			stream.m_bOverflow = false;
		}
	}

	pEmbedded->SetSnapshot(nullptr);

	const uint8* const pClients = MaxPlayers_GetGameClients();

	for (int nSlot = 0; nSlot < MAX_CLIENTS_SDK; nSlot++)
	{
		// Preserve the native raw float bits, including NaN payloads.
		memcpy(&pFrame->m_ReplayTimes[nSlot], pClients + nSlot * GAMECLIENT_SIZE + GAMECLIENT_REPLAY_TIME, sizeof(float));
	}

	return pFrame;
}

DECLARE_HOOK(ReplayServer_Start, "engine.dll + 0x1AD340 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 56 41 57 48 83 EC 40", &CReplayServer__Start, &CReplayServer::Start);
DECLARE_HOOK(ReplayServer_TakeFrame, "engine.dll + 0x1AD600 : 48 89 5C 24 10 48 89 6C 24 18 56 57 41 56 48 83 EC 20 48 8B 1D", &CReplayServer__TakeFrame, &CReplayServer::TakeFrame);

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("engine.dll", VMaxPlayersReplayBindings, [](CModule& module)
{
	Module_CheckedRVA(g_EngineDll, 0x1ACD90, "40 53 48 83 EC 20 48 8D 05 ?? ?? ?? ?? 48 8B D9 48 89 01").GetPtr(CReplayFrame__CReplayFrame);
	// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
	Module_CheckedRVA(g_EngineDll, 0x1ACE60, "48 89 54 24 10 48 89 4C 24 08 53 55 56 57 41 54 41 55 41 56 41 57").GetPtr(CReplayFrame__CopyMessages);
	ClientFrame_BindNativeFunctions(module);

	g_ppReplayServer = g_EngineDll.Offset(0x22FAE98).RCast<CReplayServer**>();

	LogFunAdr("CReplayFrame::CReplayFrame", CReplayFrame__CReplayFrame);
	LogFunAdr("CReplayFrame::CopyMessages", CReplayFrame__CopyMessages);
	LogVarAdr("g_pReplayServer", g_ppReplayServer);
});

ON_DLL_LOAD("engine.dll", VMaxPlayersReplayPatches, [](CModule&)
{
	// Code patches stay: replay objects built with the new layout outlive the detach.
	Replay_PatchLayout();
});

