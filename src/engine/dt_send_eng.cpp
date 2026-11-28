//=============================================================================//
// Purpose: Send-table checksums, including dynamically constructed array tables.
//=============================================================================//
#include "core/stdafx.h"
#include "engine/dt_send_eng.h"

static CRC32_t(*v_SendTable_CRCTable)(CRC32_t* pCRC, const SendTable* pTable);
static constexpr int SENDTABLE_MAX_NESTING = 32;
static CRC32_t* g_pSendTableCRC;

CRC32_t SendTable_GetCRC()
{
	return *g_pSendTableCRC;
}

ON_DLL_LOAD("engine.dll", SendTableCRCBindings, [](CModule&)
{
	g_pSendTableCRC = g_EngineDll.Offset(0x22FB5A0).RCast<CRC32_t*>();
	LogVarAdr("g_SendTableCRC", g_pSendTableCRC);
});

// The native CRC includes a DataTable property's table name, but not that
// table's properties. SendPropArray3 builds unregistered nested tables, so an
// array-size change must also contribute to the prebaked-table signon CRC.
static void SendTable_CRCNestedTables(CRC32_t* const pCRC, const SendTable* const pTable, const int nDepth)
{
	if (nDepth >= SENDTABLE_MAX_NESTING)
	{
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE,
			"SendTable_CRCTable: send tables nested more than %d levels deep\n", SENDTABLE_MAX_NESTING);
	}

	for (int i = 0; i < pTable->GetNumProps(); i++)
	{
		const SendProp* const pProp = pTable->GetProp(i);
		if (pProp->GetType() != DPT_DataTable)
			continue;

		const SendTable* const pNested = pProp->GetDataTable();
		if (!pNested)
			continue;

		v_SendTable_CRCTable(pCRC, pNested);
		SendTable_CRCNestedTables(pCRC, pNested, nDepth + 1);
	}
}

CRC32_t SendTable_CRCTable(CRC32_t* const pCRC, const SendTable* const pTable)
{
	v_SendTable_CRCTable(pCRC, pTable);
	SendTable_CRCNestedTables(pCRC, pTable, 0);
	return *pCRC;
}

DECLARE_HOOK(SendTable_CRCTable,
	"engine.dll + 0x1ED650 : 48 89 74 24 20 57 41 56 41 57 48 83 EC 20 4C 8B F2 48 8B F9",
	&v_SendTable_CRCTable, &SendTable_CRCTable);
