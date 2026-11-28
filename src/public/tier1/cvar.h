//===== Copyright © 1996-2005, Valve Corporation, All rights reserved. ======//
//
// Purpose: 
//
// $Workfile:     $
// $Date:         $
//
//-----------------------------------------------------------------------------
// $NoKeywords: $
//===========================================================================//

#ifndef CVAR_H
#define CVAR_H

#include "vstdlib/concommandhash.h"
#include "tier1/icvar.h"
#include "tier1/convar.h"
#include "tier1/iconvar.h"
#include "tier1/utlmap.h"
#include "tier1/utlvector.h"
#include "tier1/utlstring.h"
#include "tier1/utlbuffer.h"

#define CVAR_INTERFACE_VERSION					"VEngineCvar007"

//-----------------------------------------------------------------------------
// Forward declarations
//-----------------------------------------------------------------------------
class ConCommandBase;

//-----------------------------------------------------------------------------
// Purpose: Interface to ConVars/ConCommands
//-----------------------------------------------------------------------------
class CCvar : public CBaseAppSystem< ICvar >
{ 	// Implementation in engine.
protected:
	enum ConVarSetType_t
	{
		CONVAR_SET_STRING = 0,
		CONVAR_SET_INT,
		CONVAR_SET_FLOAT,
	};

	struct QueuedConVarSet_t
	{
		ConVar* m_pConVar;
		ConVarSetType_t m_nType;
		int m_nInt;
		float m_flFloat;
		CUtlString m_String;
	};

	class CCVarIteratorInternal : public ICVarIteratorInternal
	{
	public:

		virtual void            SetFirst(void) = 0;
		virtual void            Next(void) = 0;
		virtual bool            IsValid(void) = 0;
		virtual ConCommandBase* Get(void) = 0;


		CCvar* const m_pOuter = nullptr;
		CConCommandHash* const m_pHash = nullptr;
		CConCommandHash::CCommandHashIterator_t m_hashIter;
	};

	virtual CCVarIteratorInternal* FactoryInternalIterator(void) = 0;

	friend class CCVarIteratorInternal;
	friend class CCvarUtilities;

private:
	CUtlVector< FnChangeCallbackGlobal_t > m_GlobalChangeCallbacks;
	CUtlVector< IConsoleDisplayFunc* > m_DisplayFuncs;
	int                                m_nNextDLLIdentifier;

	ConCommandBase*                    m_pConCommandList;
	CConCommandHash                    m_CommandHash;

	// temporary console area so we can store prints before console display funs are installed
	mutable CUtlBuffer                 m_TempConsoleBuffer;
	CUtlVector< QueuedConVarSet_t >    m_QueuedConVarSets;
	bool                               m_bMaterialSystemThreadSetAllowed;
};

extern ICvar* g_pCVar;
extern CCvar* EngineCVar();
void ConVar_AdjustShipped(ConCommandBase* const pCommandBase);
void ConVar_AdjustShippedRegistered(ConCommandBase* const pCommandBase);
///////////////////////////////////////////////////////////////////////////////


//-----------------------------------------------------------------------------
// Purpose: Console variable flags container for tools
//-----------------------------------------------------------------------------
class ConVarFlags
{
public:
	ConVarFlags();
	void SetFlag(const int nFlag, const char* szDesc, const char* szShortDesc);

	struct FlagDesc_t
	{
		int			bit;
		const char* desc;
		const char* shortdesc;
	};

	CUtlMap<const char*, int> m_StringToFlags;
	FlagDesc_t m_FlagsToDesc[33];
	int m_Count;
};

extern ConVarFlags g_ConVarFlags;

///////////////////////////////////////////////////////////////////////////////
bool ConVar_ParseFlagString(const char* const pszFlags, int& nFlags, const char* const pszConVarName = "<<unspecified>>");


inline void (*v_ConVar_PrintDescription)(const ConCommandBase* const pVar);

///////////////////////////////////////////////////////////////////////////////

#endif // CVAR_H
