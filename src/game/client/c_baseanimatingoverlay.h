//===== Copyright © 1996-2005, Valve Corporation, All rights reserved. ======//
//
// Purpose: 
//
// $NoKeywords: $
//
//===========================================================================//

#ifndef C_BASEANIMATINGOVERLAY_H
#define C_BASEANIMATINGOVERLAY_H
#pragma once

#include "c_baseanimating.h"


class C_BaseAnimatingOverlay : public C_BaseAnimating
{
	// Inherited from C_BaseAnimating
public:
	virtual C_BaseAnimatingOverlay *GetBaseAnimatingOverlay();

	virtual void	AccumulateLayers( IBoneSetup &boneSetup, Vector *pos, Quaternion *q, Vector *scales, float currentTime );
	virtual void	DoAnimationEvents( CStudioHdr *pStudioHdr );
	virtual CStudioHdr *OnNewModel();

	C_BaseAnimatingOverlay() = delete;
	C_BaseAnimatingOverlay& operator=(const C_BaseAnimatingOverlay&) = delete;
	static constexpr size_t PrimaryVirtualCount = C_BaseAnimating::PrimaryVirtualCount;

protected:
	~C_BaseAnimatingOverlay() override;

private:
	C_BaseAnimatingOverlay( const C_BaseAnimatingOverlay & ); // not defined, not accessible
};




#endif // C_BASEANIMATINGOVERLAY_H




