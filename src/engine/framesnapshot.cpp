//=============================================================================//
//
// Purpose: Per-client arrays of the server's frame snapshots for the
//          enlarged server slots (docs/PLAYERS64.md, defect 2).
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/framesnapshot.h"


enum class FrameSnapshotOperand_t
{
	ELEMENT_SIZE,       // imm32/data dword: sizeof(CFrameSnapshot)
	COUNTS_OFFSET,      // disp32: offset of the int array
	RECORD_INDEX,       // imm8/disp8: record array offset / 32
	CTOR_RECORD_INDEX,  // disp8: record array offset / 8
};

struct FrameSnapshotSite_t
{
	uint32 m_nRVA;
	uint8 m_Bytes[8];
	uint8 m_nLength;
	uint8 m_nOperandOffset;
	FrameSnapshotOperand_t m_eOperand;
	const char* m_pszWhat;
};

static const FrameSnapshotSite_t s_FrameSnapshotSites[] =
{
	{ 0x6D20F0, { 0xA8, 0x03, 0x00, 0x00 }, 4, 0, FrameSnapshotOperand_t::ELEMENT_SIZE, "pool element size (data)" },
	{ 0x14A27B, { 0x48, 0x3D, 0xA8, 0x03, 0x00, 0x00 }, 6, 2, FrameSnapshotOperand_t::ELEMENT_SIZE, "allocator: cmp rax, 3A8h" },
	{ 0x14B297, { 0x4C, 0x8D, 0xB1, 0x58, 0x03, 0x00, 0x00 }, 7, 3, FrameSnapshotOperand_t::COUNTS_OFFSET, "ctor: lea r14, [rcx+358h]" },
	{ 0x14B2E6, { 0x4C, 0x8D, 0x8F, 0x58, 0x03, 0x00, 0x00 }, 7, 3, FrameSnapshotOperand_t::COUNTS_OFFSET, "ctor: lea r9, [rdi+358h]" },
	{ 0x14B2F5, { 0x48, 0x8D, 0x40, 0x0C }, 4, 3, FrameSnapshotOperand_t::CTOR_RECORD_INDEX, "ctor: lea rax, [rax+0Ch]" },
	{ 0x14589F, { 0x4D, 0x63, 0x9C, 0x91, 0x58, 0x03, 0x00, 0x00 }, 8, 4, FrameSnapshotOperand_t::COUNTS_OFFSET, "+0x145850: movsxd r11, [r9+rdx*4+358h]" },
	{ 0x1458B1, { 0x48, 0x83, 0xC2, 0x03 }, 4, 3, FrameSnapshotOperand_t::RECORD_INDEX, "+0x145850: add rdx, 3" },
	{ 0x14592F, { 0x4D, 0x63, 0x9C, 0x91, 0x58, 0x03, 0x00, 0x00 }, 8, 4, FrameSnapshotOperand_t::COUNTS_OFFSET, "+0x1458E0: movsxd r11, [r9+rdx*4+358h]" },
	{ 0x145941, { 0x48, 0x83, 0xC2, 0x03 }, 4, 3, FrameSnapshotOperand_t::RECORD_INDEX, "+0x1458E0: add rdx, 3" },
	{ 0x1459C6, { 0x4D, 0x63, 0x9C, 0x91, 0x58, 0x03, 0x00, 0x00 }, 8, 4, FrameSnapshotOperand_t::COUNTS_OFFSET, "+0x145970: movsxd r11, [r9+rdx*4+358h]" },
	{ 0x1459D8, { 0x48, 0x83, 0xC2, 0x03 }, 4, 3, FrameSnapshotOperand_t::RECORD_INDEX, "+0x145970: add rdx, 3" },
	{ 0x1470B7, { 0x44, 0x8B, 0x94, 0x83, 0x58, 0x03, 0x00, 0x00 }, 8, 4, FrameSnapshotOperand_t::COUNTS_OFFSET, "svc_Snapshot writer: mov r10d, [rbx+rax*4+358h]" },
	{ 0x1470C4, { 0x4C, 0x8D, 0x40, 0x03 }, 4, 3, FrameSnapshotOperand_t::RECORD_INDEX, "svc_Snapshot writer: lea r8, [rax+3]" },
	{ 0x14712A, { 0x44, 0x8B, 0x94, 0x86, 0x58, 0x03, 0x00, 0x00 }, 8, 4, FrameSnapshotOperand_t::COUNTS_OFFSET, "svc_Snapshot writer: mov r10d, [rsi+rax*4+358h]" },
	{ 0x147137, { 0x4C, 0x8D, 0x40, 0x03 }, 4, 3, FrameSnapshotOperand_t::RECORD_INDEX, "svc_Snapshot writer: lea r8, [rax+3]" },
	{ 0x1478C0, { 0x45, 0x8B, 0x84, 0x89, 0x58, 0x03, 0x00, 0x00 }, 8, 4, FrameSnapshotOperand_t::COUNTS_OFFSET, "svc_Snapshot writer: mov r8d, [r9+rcx*4+358h]" },
	{ 0x1478CD, { 0x48, 0x83, 0xC1, 0x03 }, 4, 3, FrameSnapshotOperand_t::RECORD_INDEX, "svc_Snapshot writer: add rcx, 3" },
	{ 0x147935, { 0x44, 0x8B, 0x84, 0x8E, 0x58, 0x03, 0x00, 0x00 }, 8, 4, FrameSnapshotOperand_t::COUNTS_OFFSET, "svc_Snapshot writer: mov r8d, [rsi+rcx*4+358h]" },
	{ 0x147942, { 0x48, 0x83, 0xC1, 0x03 }, 4, 3, FrameSnapshotOperand_t::RECORD_INDEX, "svc_Snapshot writer: add rcx, 3" },
	{ 0x147C60, { 0x44, 0x8B, 0x84, 0x8E, 0x58, 0x03, 0x00, 0x00 }, 8, 4, FrameSnapshotOperand_t::COUNTS_OFFSET, "svc_Snapshot writer: mov r8d, [rsi+rcx*4+358h]" },
	{ 0x147C6D, { 0x48, 0x83, 0xC1, 0x03 }, 4, 3, FrameSnapshotOperand_t::RECORD_INDEX, "svc_Snapshot writer: add rcx, 3" },
};

//-----------------------------------------------------------------------------
// Purpose: operand value of a site for the stock or the SDK layout, and its
//          width in bytes
//-----------------------------------------------------------------------------
static int FrameSnapshot_OperandValue(const FrameSnapshotOperand_t eOperand, const bool bSDK, size_t& nWidth)
{
	switch (eOperand)
	{
	case FrameSnapshotOperand_t::ELEMENT_SIZE:
		nWidth = 4;
		return bSDK ? FRAMESNAPSHOT_SIZE_SDK : FRAMESNAPSHOT_SIZE_STOCK;
	case FrameSnapshotOperand_t::COUNTS_OFFSET:
		nWidth = 4;
		return bSDK ? FRAMESNAPSHOT_COUNTS_SDK : FRAMESNAPSHOT_COUNTS_STOCK;
	case FrameSnapshotOperand_t::RECORD_INDEX:
		nWidth = 1;
		return (bSDK ? FRAMESNAPSHOT_RECORDS_SDK : FRAMESNAPSHOT_RECORDS_STOCK) / FRAMESNAPSHOT_RECORD_INDEX_UNIT;
	case FrameSnapshotOperand_t::CTOR_RECORD_INDEX:
		nWidth = 1;
		return (bSDK ? FRAMESNAPSHOT_RECORDS_SDK : FRAMESNAPSHOT_RECORDS_STOCK) / FRAMESNAPSHOT_CTOR_INDEX_UNIT;
	}

	Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "MaxPlayers: unknown frame snapshot operand %d\n", static_cast<int>(eOperand));
	return 0;
}

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("engine.dll", VMaxPlayersFrameSnapshotPatches, [](CModule&)
{
	// Nothing is restored: snapshots built with the new layout outlive the detach.

	for (const FrameSnapshotSite_t& site : s_FrameSnapshotSites)
	{
		// The stock layout reproduces each site's operand: the site table and
		// the layout constants agree before anything is written.
		size_t nWidth = 0;
		const int nStock = FrameSnapshot_OperandValue(site.m_eOperand, false, nWidth);

		if (memcmp(&site.m_Bytes[site.m_nOperandOffset], &nStock, nWidth) != 0)
			Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "MaxPlayers: frame snapshot site engine.dll+0x%X (%s) does not hold the stock layout\n", site.m_nRVA, site.m_pszWhat);

		MaxPlayers_CheckBytes(g_EngineDll, site.m_nRVA, site.m_Bytes, site.m_nLength, site.m_pszWhat);

		const int nSDK = FrameSnapshot_OperandValue(site.m_eOperand, true, nWidth);

		uint8 newBytes[sizeof(site.m_Bytes)];
		memcpy(newBytes, site.m_Bytes, site.m_nLength);
		memcpy(&newBytes[site.m_nOperandOffset], &nSDK, nWidth);

		MaxPlayers_WriteBytes(g_EngineDll, site.m_nRVA, newBytes, site.m_nLength);
	}
});
