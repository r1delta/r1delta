//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $NoKeywords: $
//===========================================================================//

#ifndef ICLIENTRENDERABLE_H
#define ICLIENTRENDERABLE_H
#ifdef _WIN32
#pragma once
#endif

#include "mathlib/mathlib.h"
#include "tier1/interface.h"
#include "iclientunknown.h"
#include "client_render_handle.h"
#include "tier0/platform.h"

class IClientModelRenderable;
struct RenderViewSetup;
typedef uint16 ModelInstanceHandle_t;
inline constexpr ModelInstanceHandle_t MODEL_INSTANCE_INVALID = 0xffff;

struct model_t;
struct matrix3x4_t;

extern void DefaultRenderBoundsWorldspace( IClientRenderable *pRenderable, Vector &absMins, Vector &absMaxs );

//-----------------------------------------------------------------------------
// Handles to a client shadow
//-----------------------------------------------------------------------------
typedef uint16 ClientShadowHandle_t;

enum
{
	CLIENTSHADOW_INVALID_HANDLE = (ClientShadowHandle_t)~0
};

//-----------------------------------------------------------------------------
// What kind of shadows to render?
//-----------------------------------------------------------------------------
enum ShadowType_t
{
	SHADOWS_NONE = 0,
	SHADOWS_SIMPLE,
	SHADOWS_RENDER_TO_TEXTURE,
	SHADOWS_RENDER_TO_TEXTURE_DYNAMIC,	// the shadow is always changing state
	SHADOWS_RENDER_TO_DEPTH_TEXTURE,
};


// This provides a way for entities to know when they've entered or left the PVS.
// Normally, server entities can use NotifyShouldTransmit to get this info, but client-only
// entities can use this. Store a CPVSNotifyInfo in your 
//
// When bInPVS=true, it's being called DURING rendering. It might be after rendering any
// number of views.
//
// If no views had the entity, then it is called with bInPVS=false after rendering.
abstract_class IPVSNotify
{
public:
	virtual void OnPVSStatusChanged( bool bInPVS ) = 0;
};

//-----------------------------------------------------------------------------
// Information needed to draw a model
//-----------------------------------------------------------------------------
struct RenderableInstance_t
{
	uint8 m_nAlpha;
};



//-----------------------------------------------------------------------------
// Purpose: All client entities must implement this interface.
//-----------------------------------------------------------------------------
abstract_class IClientRenderable
{
public:
	// Gets at the containing class...
	virtual IClientUnknown*	GetIClientUnknown() = 0;

	// Data accessors
	virtual Vector const&			GetRenderOrigin( void ) = 0;
	virtual QAngle const&			GetRenderAngles( void ) = 0;
	virtual bool					ShouldDraw( void ) = 0;
	virtual bool					IsTransparent( void ) = 0;
	virtual void					Unused() const = 0;

	// Used by the leaf system to store its render handle.
	virtual ClientRenderHandle_t&	VirtualVisibleObjectHandleRef() = 0;
	virtual ClientRenderHandle_t	VirtualRenderableHandle() const = 0;

	// Render baby!
	virtual const model_t*			GetModel( ) const = 0;
	virtual int						DrawModel( const RenderViewSetup* pView, int flags, const RenderableInstance_t& instance ) = 0;

	// Get the body parameter
	virtual int		GetBody() const = 0;


	// Determine the color modulation amount
	virtual void	GetColorModulation( float* color ) = 0;

	// Returns false if the entity shouldn't be drawn due to LOD. 
	// (NOTE: This is no longer used/supported, but kept in the vtable for backwards compat)
	virtual bool	LODTest() = 0;

	// Call this to get the current bone transforms for the model.
	// currentTime parameter will affect interpolation
	// nMaxBones specifies how many matrices pBoneToWorldOut can hold. (Should be greater than or
	// equal to studiohdr_t::numbones. Use MAXSTUDIOBONES to be safe.)
	virtual bool	SetupBones( matrix3x4_t *pBoneToWorldOut, int nMaxBones, int boneMask, float currentTime ) = 0;

	virtual void	SetupWeights( const matrix3x4_t *pBoneToWorld, int nFlexWeightCount, float *pFlexWeights, float *pFlexDelayedWeights ) = 0;
	virtual void	DoAnimationEvents( void ) = 0;
	

	// Returns the bounds relative to the origin (render bounds)
	virtual void	GetRenderBounds( Vector& mins, Vector& maxs ) = 0;
	
	// returns the bounds as an AABB in worldspace
	virtual void	GetRenderBoundsWorldspace( Vector& mins, Vector& maxs ) = 0;


	// Create/get/destroy model instance
	virtual void CreateModelInstance() = 0;
	virtual ModelInstanceHandle_t GetModelInstance() = 0;

	// Returns the transform from RenderOrigin/RenderAngles to world
	virtual const matrix3x4_t &RenderableToWorldTransform() = 0;
	virtual float GetSkyLightingScale() = 0;

	// Attachments
	virtual int LookupAttachment( const char *pAttachmentName ) = 0;
	virtual bool GetAttachment_IndexMatrix( int number, matrix3x4_t &matrix ) = 0;
	virtual bool GetAttachment_IndexOriginAngles( int number, Vector &origin, QAngle &angles ) = 0;


	// Get the skin parameter
	virtual int		GetSkin() const = 0;


	virtual void	OnThreadedDrawSetup() = 0;

	virtual bool RenderableShouldDrawForSplitScreenUser( int nSlot ) = 0;
	virtual bool RenderableShouldDrawShadowForSplitScreenUser( int nSlot ) = 0;
	virtual bool ShouldReceiveProjectedTextures( int flags ) = 0;
	virtual bool ShouldUseCloak() = 0;
	virtual float OverrideAlphaModulation( float flAlpha ) = 0;
	virtual IClientModelRenderable* GetClientModelRenderable() = 0;
};
static_assert(sizeof(IClientRenderable) == sizeof(void*));

//-----------------------------------------------------------------------------
// Purpose: All client renderables supporting the fast-path mdl
// rendering algorithm must inherit from this interface
//-----------------------------------------------------------------------------
abstract_class IClientModelRenderable
{
public:
	virtual bool GetRenderData( void *pData, int nCategory ) = 0;
};
static_assert(sizeof(IClientModelRenderable) == sizeof(void*));




#endif // ICLIENTRENDERABLE_H
