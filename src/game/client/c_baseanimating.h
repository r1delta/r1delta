//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $Workfile:     $
// $NoKeywords: $
//=============================================================================//
#ifndef C_BASEANIMATING_H
#define C_BASEANIMATING_H

#ifdef _WIN32
#pragma once
#endif

#include "c_baseentity.h"

#define LIPSYNC_POSEPARAM_NAME "mouth"
#define NUM_HITBOX_FIRES	10


class IRagdoll;
class CIKContext;
class CIKState;
class ConVar;
class C_RopeKeyframe;
class CBoneBitList;
class CBoneList;
class KeyValues;
class CJiggleBones;
class IBoneSetup;
class CBoneAccessor;
class C_ClientRagdoll;
struct BoneList;
struct ClientModelRenderInfo_t;


class CAttachmentData
{
public:
	matrix3x4_t	m_AttachmentToWorld;
	QAngle	m_angRotation;
	Vector	m_vOriginVelocity;
	int		m_nLastFramecount : 31;
	int		m_bAnglesComputed : 1;
};


typedef unsigned int			ClientSideAnimationListHandle_t;

#define		INVALID_CLIENTSIDEANIMATION_LIST_HANDLE	(ClientSideAnimationListHandle_t)~0


class C_BaseAnimating : public C_BaseEntity
{
public:
	C_BaseAnimating() = delete;
	C_BaseAnimating(const C_BaseAnimating&) = delete;
	C_BaseAnimating& operator=(const C_BaseAnimating&) = delete;

	static constexpr size_t PrimaryVirtualCount = 254;

	virtual void	GetBoneControllers(float controllers[]);
	virtual float	SetBoneController ( int iController, float flValue );
	virtual unsigned int BuildTransformations(CStudioHdr* studioHdr, Vector* positions, Quaternion* rotations, Vector* scales, const matrix3x4_t& cameraTransform, const BoneList* bones, CBoneBitList& boneComputed);
	virtual void ApplyBoneMatrixTransform( matrix3x4_t& transform );
	virtual void UpdateIKLocks( float currentTime );
	virtual void CalculateIKLocks( float currentTime );
	virtual int InternalDrawModel(const RenderViewSetup* view, int flags, const RenderableInstance_t& instance);
	virtual bool OnInternalDrawModel( ClientModelRenderInfo_t *pInfo );
	virtual bool OnPostInternalDrawModel( ClientModelRenderInfo_t *pInfo );
	virtual void DoAnimationEvents( CStudioHdr *pStudio );
	virtual void FireEvent( const Vector& origin, const QAngle& angles, int event, const char *options );
	virtual void FireObsoleteEvent( const Vector& origin, const QAngle& angles, int event, const char *options );
	virtual void AnimEventScriptCallback(const char* options);
	virtual bool DispatchMuzzleEffect( const char *options, bool isFirstPerson );
	virtual void StandardBlendingRules(CStudioHdr* studioHdr, Vector* positions, Quaternion* rotations, Vector* scales, float currentTime, const BoneList* bones);
	virtual void AccumulateLayers(IBoneSetup& boneSetup, Vector* positions, Quaternion* rotations, Vector* scales, float currentTime);
	virtual Vector GetThirdPersonViewPosition();
	virtual bool IsClientRagdoll() const;
	virtual C_BaseAnimating			*BecomeRagdollOnClient();
	virtual C_ClientRagdoll* CreateClientRagdoll(bool impact);
	virtual void					SaveRagdollInfo( int numbones, const matrix3x4_t &cameraTransform, CBoneAccessor &pBoneToWorld );
	virtual bool					RetrieveRagdollInfo( Vector *pos, Quaternion *q );
	virtual void GetRagdollInitBoneArrays(matrix3x4_t* previousBones, matrix3x4_t* currentBones, matrix3x4_t* deltaBones, float boneDeltaTime);
	virtual void ClearAnimationSoundsAndEffects(int sequence, float cycleBegin);
	virtual void					StudioFrameAdvance();
	virtual float					GetSequenceCycleRate( CStudioHdr *pStudioHdr, int iSequence );
	virtual void					UpdateClientSideAnimation();
	virtual unsigned int			ComputeClientSideAnimationFlags();
	virtual bool					IsActivityFinished( void );
	virtual void					UncorrectViewModelAttachment( Vector &vOrigin );
	virtual void DoMuzzleFlash();
	virtual bool					ShouldResetSequenceOnNewModel( void );
	virtual bool					IsViewModel() const;
	virtual bool ForbidThreadedBoneSetup() const;
	virtual bool ShouldRenderWithViewModelFOV();
	virtual bool IsFirstPersonProxy() const;
	virtual C_BaseAnimating* GetBoneSetupDependency();
	virtual void OnScriptAnimStart(int sequence);
	virtual void					FormatViewModelAttachment( int nAttachment, matrix3x4_t &attachmentToWorld );
	virtual bool					IsMenuModel() const;
	virtual bool					CalcAttachments();
	virtual bool					ShouldFlipViewModel();
	virtual bool ShouldAddBaseAnimatingInterpolatedVars();
	virtual void ClearActivityFinished();
	virtual float					LastBoneChangedTime();
	virtual bool UpdateBlending(int flags, const RenderableInstance_t& instance);

	// Native lazy model-cache acquisition; the engine retains ownership.
	CStudioHdr* GetModelPtr();
	void SetSkin(int skin);

	enum
	{
		NUM_POSEPAREMETERS = 24,
		NUM_BONECTRLS = 4
	};
	inline bool IsSequenceFinished( void );

protected:
	~C_BaseAnimating() override;
};

enum 
{
	RAGDOLL_FRICTION_OFF = -2,
	RAGDOLL_FRICTION_NONE,
	RAGDOLL_FRICTION_IN,
	RAGDOLL_FRICTION_HOLD,
	RAGDOLL_FRICTION_OUT,
};

inline bool C_BaseAnimating::IsSequenceFinished( void ) 
{ 
	return IsActivityFinished();
}


#endif // C_BASEANIMATING_H
