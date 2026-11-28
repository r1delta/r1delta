//=============================================================================//
//
// Purpose: Redirects a few instructions inside a game function to an
//          assembly bridge. Only for spots no function detour can reach.
//
//=============================================================================//
#ifndef MIDFUNCTION_JUMP_H
#define MIDFUNCTION_JUMP_H
#include "tier0/platform.h"

class CMidFunctionJump
{
public:
	CMidFunctionJump() = default;
	CMidFunctionJump(const CMidFunctionJump&) = delete;
	CMidFunctionJump& operator=(const CMidFunctionJump&) = delete;

	//-------------------------------------------------------------------------
	// Purpose: replaces the instructions at a site with a jump to a bridge.
	//          The site must have been byte checked; the bridge must end in
	//          a jump back into the function.
	// Input  : site - first instruction to replace
	//          nSize - bytes of whole instructions replaced (5 or more)
	//          pBridge - code the jump goes to
	//          pszName - name for error messages
	//-------------------------------------------------------------------------
	void Install(const CMemory site, const size_t nSize, const void* const pBridge, const char* const pszName);

	// Puts the original instructions back.
	void Remove();

private:
	CMemory m_Site;
	vector<uint8> m_Original;
	void* m_pRelay = nullptr;
};

#endif // MIDFUNCTION_JUMP_H
