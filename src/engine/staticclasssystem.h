#ifndef STATICCLASSSYSTEM_H
#define STATICCLASSSYSTEM_H
#include "tier0/platform.h"
#include "engine/istaticclasssystem.h"

// Respawn-specific TFO owner; no Valve counterpart is applicable.
// Complete target virtual contract is declared by IStaticClassSystem.
class CStaticClassSystem : public IStaticClassSystem
{
public:
	CStaticClassSystem() = delete;
	CStaticClassSystem(const CStaticClassSystem&) = delete;
	CStaticClassSystem& operator=(const CStaticClassSystem&) = delete;
	static char GetFieldByName(CStaticClassSystem* self, CStaticClassRecord* record, const char* name, int* type, void** field);
private:
	~CStaticClassSystem() override;
};

// Models of a player class that the engine's class records have no room for.
struct DeltaClassModels_t
{
	StaticClassModel_t m_BodyModelMilitia;
	StaticClassModel_t m_ArmsModelMilitia;
};

// Returns the extra models of the class record at the given index.
const DeltaClassModels_t& StaticClassSystem_GetDeltaModels(const size_t nClassIndex);

/* ==== CSTATICCLASSSYSTEM ============================================================================================================================================== */
// Reads the models a class's set file names into its class record.
inline int64(*v_Class_SetPreCache)(CStaticClassRecord* pRecord, void* pKeyValues, char bUnknown);

// Reads one model key and its optional ":skin" suffix.
inline char(*v_Class_ReadModelKey)(const char* pszKey, void* pKeyValues, EngineStdString_t* pModel, int* pSkin);

// Resolves a set file field name to its type and storage in a class record;
// behind the 'GetPlayerSettingsField' script functions.
inline char(*CStaticClassSystem__GetFieldByName)(CStaticClassSystem* thisptr, CStaticClassRecord* pRecord, const char* pszName, int* pType, void** ppField);

inline CStaticClassRecord* g_pStaticClassRecords;

///////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////

#endif // STATICCLASSSYSTEM_H
