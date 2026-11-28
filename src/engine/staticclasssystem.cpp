//=============================================================================//
//
// Purpose: Player class models the engine's static class system lacks.
//
// The engine's player class records keep one body and one arms model. The
// game's set files also name militia variants ("bodymodel_militia",
// "armsmodel_militia") and spell the IMC keys "bodymodel_imc" and
// "armsmodel_imc". 'r1delta.wpatch' renames the engine's body model key to
// "bodymodel_imc"; SetPreCache reads the other keys and GetFieldByName serves
// them to scripts.
//
//=============================================================================//
#include "tier0/platform.h"
#include "core/stdafx.h"
#include "engine/staticclasssystem.h"

static DeltaClassModels_t s_DeltaClassModels[STATIC_CLASS_RECORD_COUNT];

//-----------------------------------------------------------------------------
// Purpose: gets the extra models of a class record
// Output : null if the pointer is not one of the engine's class records
//-----------------------------------------------------------------------------
static DeltaClassModels_t* StaticClassSystem_DeltaModelsForRecord(const CStaticClassRecord* const pRecord)
{
	const uintp nFirst = uintp(g_pStaticClassRecords);
	const uintp nRecord = uintp(pRecord);

	if (nRecord < nFirst)
		return nullptr;

	const uintp nOffset = nRecord - nFirst;
	const uintp nIndex = nOffset / STATIC_CLASS_RECORD_SIZE;

	if (nOffset % STATIC_CLASS_RECORD_SIZE != 0 || nIndex >= STATIC_CLASS_RECORD_COUNT)
		return nullptr;

	return &s_DeltaClassModels[nIndex];
}

//-----------------------------------------------------------------------------
// Purpose: gets the extra models of the class record at an index
//-----------------------------------------------------------------------------
const DeltaClassModels_t& StaticClassSystem_GetDeltaModels(const size_t nClassIndex)
{
	Assert(nClassIndex < STATIC_CLASS_RECORD_COUNT);
	return s_DeltaClassModels[nClassIndex];
}

//-----------------------------------------------------------------------------
// Purpose: also reads the set file's model keys the engine ignores
//-----------------------------------------------------------------------------
int64 CStaticClassRecord::SetPreCache(void* pKeyValues, char bUnknown)
{
	CStaticClassRecord* const pRecord = this;
	const int64 nResult = v_Class_SetPreCache(pRecord, pKeyValues, bUnknown);
	DeltaClassModels_t* const pModels = StaticClassSystem_DeltaModelsForRecord(pRecord);

	if (!pModels)
		return nResult;

	v_Class_ReadModelKey("bodymodel_militia", pKeyValues, &pModels->m_BodyModelMilitia.m_Name, &pModels->m_BodyModelMilitia.m_nSkin);

	// Explicit multiplayer arms override generic/inherited single-player arms.
	// An absent key leaves the native model and skin unchanged.
	StaticClassModel_t& armsModel = pRecord->m_ArmsModel;
	v_Class_ReadModelKey("armsmodel_imc", pKeyValues, &armsModel.m_Name, &armsModel.m_nSkin);

	v_Class_ReadModelKey("armsmodel_militia", pKeyValues, &pModels->m_ArmsModelMilitia.m_Name, &pModels->m_ArmsModelMilitia.m_nSkin);

	return nResult;
}

//-----------------------------------------------------------------------------
// Purpose: resolves the set file fields the engine has no storage for
//-----------------------------------------------------------------------------
char CStaticClassSystem::GetFieldByName(CStaticClassSystem* self, CStaticClassRecord* pRecord, const char* pszName, int* pType, void** ppField)
{
	const char bFound = CStaticClassSystem__GetFieldByName(self, pRecord, pszName, pType, ppField);

	if (bFound || !pszName)
		return bFound;

	DeltaClassModels_t* const pModels = StaticClassSystem_DeltaModelsForRecord(pRecord);

	if (!pModels)
		return bFound;

	EngineStdString_t* pStorage;

	if (_stricmp(pszName, "armsmodel_imc") == 0)
		pStorage = &pRecord->m_ArmsModel.m_Name;
	else if (_stricmp(pszName, "bodymodel_militia") == 0)
		pStorage = &pModels->m_BodyModelMilitia.m_Name;
	else if (_stricmp(pszName, "armsmodel_militia") == 0)
		pStorage = &pModels->m_ArmsModelMilitia.m_Name;
	else
		return bFound;

	*pType = STATIC_CLASS_FIELD_STD_STRING;
	*ppField = pStorage;

	return true;
}

ON_DLL_LOAD("engine.dll", VStaticClassSystemBindings, [](CModule&)
{
	// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
	// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
	Module_CheckedRVA(g_EngineDll, 0xF5680, "48 89 74 24 10 57 48 81 EC 20 01 00 00 48 8B C2 49 8B F0").GetPtr(v_Class_ReadModelKey);
	// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)

	g_pStaticClassRecords = g_EngineDll.Offset(0x2555C00).RCast<CStaticClassRecord*>();

	LogFunAdr("Class_ReadModelKey", v_Class_ReadModelKey);
	LogVarAdr("g_pStaticClassRecords", g_pStaticClassRecords);
});

DECLARE_HOOK(VStaticClassSystem_v_Class_SetPreCache, "engine.dll + 0xF5790 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20", &v_Class_SetPreCache, &CStaticClassRecord::SetPreCache);

DECLARE_HOOK(VStaticClassSystem_CStaticClassSystem__GetFieldByName, "engine.dll + 0xF80A0 : 48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B FA", &CStaticClassSystem__GetFieldByName, &CStaticClassSystem::GetFieldByName);
