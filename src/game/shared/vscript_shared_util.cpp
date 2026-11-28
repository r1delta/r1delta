//=============================================================================//
//
// Purpose: Script argument helpers shared by the server and client natives
//
//=============================================================================//
#include "core/stdafx.h"
#include "vscript/languages/squirrel_re/squirrel/sqclass.h"
#include "game/shared/vscript_shared_util.h"

//-----------------------------------------------------------------------------
// Purpose: returns the native object behind a script instance on the stack
//-----------------------------------------------------------------------------
void* Script_GetNativeInstance(HSQUIRRELVM v, const SQInteger idx, const char* const pszBaseScriptName)
{
	SQObject obj;

	if (SQ_FAILED(sq_getstackobj(v, idx, &obj)) || obj._type != OT_INSTANCE || !obj._unVal.pInstance)
		return nullptr;

	const ScriptInstanceContext_t* const pContext =
		static_cast<const ScriptInstanceContext_t*>(obj._unVal.pInstance->_userpointer);

	if (!pContext || !pContext->m_pInstance || !pContext->m_pDesc)
		return nullptr;

	// Only accept instances of the requested class or one derived from it.
	const ScriptClassDesc_t* pDesc = pContext->m_pDesc;

	while (pDesc && strcmp(pDesc->m_pszScriptName, pszBaseScriptName) != 0)
		pDesc = pDesc->m_pBaseDesc;

	if (!pDesc)
		return nullptr;

	// The game stores a handle for entities; its helper maps it to the object.
	IScriptInstanceHelper* const pHelper = pContext->m_pDesc->pHelper;

	return pHelper ? pHelper->GetProxied(pContext->m_pInstance) : pContext->m_pInstance;
}

//-----------------------------------------------------------------------------
// Purpose: adds a raw native as a method of a class of the root table
//-----------------------------------------------------------------------------
bool Script_AddClassMethod(HSQUIRRELVM v, const char* const pszClassName, const char* const pszMethodName,
	const SQFUNCTION pfnMethod, const char* const pszTypeMask, const int nParamsCheck)
{
	const SQInteger nTop = sq_gettop(v);

	sq_pushroottable(v);
	sq_pushstring(v, pszClassName, -1);

	if (SQ_FAILED(sq_get_noerr(v, -2)) || sq_gettype(v, -1) != OT_CLASS)
	{
		sq_settop(v, nTop);
		return false;
	}

	sq_pushstring(v, pszMethodName, -1);
	sq_newclosure(v, pfnMethod, 0);
	sq_setparamscheck(v, nParamsCheck, pszTypeMask);
	sq_setnativeclosurename(v, -1, pszMethodName);

	const bool bResult = SQ_SUCCEEDED(sq_newslot(v, -3, SQFalse));
	sq_settop(v, nTop);

	return bResult;
}
