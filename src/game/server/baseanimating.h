//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
//=============================================================================//

#ifndef BASEANIMATING_H
#define BASEANIMATING_H
#ifdef _WIN32
#pragma once
#endif

#include "baseentity.h"
#include "studio.h"
#include "tier0/basetypes.h"
#include "networkvar.h"
#include "datamap.h"
#include "dt_common.h"
enum Activity : int;
class CUtlSymbol;
class SendTable;


struct animevent_t;
struct matrix3x4_t;
class CIKContext;
class KeyValues;
FORWARD_DECLARE_HANDLE( HSCRIPT );

#define	BCF_NO_ANIMATION_SKIP	( 1 << 0 )	// Do not allow PVS animation skipping (mostly for attachments being critical to an entity)
#define	BCF_IS_IN_SPAWN			( 1 << 1 )	// Is currently inside of spawn, always evaluate animations

struct BoneList;
struct inputdata_t;

class CBaseAnimating : public CBaseEntity
{
public:
	DECLARE_CLASS( CBaseAnimating, CBaseEntity );

	CBaseAnimating() = delete;
	CBaseAnimating(const CBaseAnimating&) = delete;
	enum
	{
		NUM_POSEPAREMETERS = 24,
		NUM_BONECTRLS = 4
	};

	DECLARE_DATADESC();

	CBaseAnimating*	GetBaseAnimating() override { return this; }
	CBaseAnimating& operator=(const CBaseAnimating&) = delete;

	virtual void SetModel( const char *szModelName ) override;
	virtual void Activate() override;
	virtual void Spawn() override;
	virtual void Precache() override;
	virtual void SetTransmit( CCheckTransmitInfo *pInfo, bool bAlways ) override;
	virtual int Restore( IRestore &restore ) override;
	virtual void OnRestore() override;

	//-----------------------------------------------------------------------------
	// Purpose: return a pointer to an updated studiomdl cache cache
	//-----------------------------------------------------------------------------
	CStudioHdr *GetModelPtr( void );
	void InvalidateMdlCache();

	// Cycle access
	void SetCycle( float flCycle );
	float GetCycle() const;

	float	GetAnimTimeInterval( void ) const;

	// Call this in your constructor to tell it that you will not use animtime. Then the
	// interpolation will be done correctly on the client.
	// This defaults to off.
	void	UseClientSideAnimation();

	// Tells whether or not we're using client-side animation. Used for controlling
	// the transmission of animtime.
	bool	IsUsingClientSideAnimation();

	// Basic NPC Animation functions
	void StudioFrameAdvanceManual( float flInterval );
	bool	IsValidSequence( int iSequence );
	float	GetPlaybackRate();
	void	SetPlaybackRate( float rate );
	int GetSequence();
	//-----------------------------------------------------------------------------
	// Purpose: Serves the 90% case of calling SetSequence / ResetSequenceInfo.
	//-----------------------------------------------------------------------------
	void ResetSequence( int nSequence );
	// FIXME: push transitions support down into CBaseAnimating?
	bool IsSequenceFinished();
	bool SequenceLoops();

	bool		 IsSequenceLooping( CStudioHdr *pStudioHdr, int iSequence );
	inline bool	 IsSequenceLooping( int iSequence ) { return IsSequenceLooping(GetModelPtr(),iSequence); }
	float SequenceDuration( void );
	float	SequenceDuration( CStudioHdr *pStudioHdr, int iSequence );
	inline float SequenceDuration( int iSequence ) { return SequenceDuration(GetModelPtr(), iSequence); }
	float	ScriptGetSequenceDuration( int iSequence );
	float	GetSequenceCycleRate( CStudioHdr *pStudioHdr, int iSequence );
	inline float	GetSequenceCycleRate( int iSequence ) { return GetSequenceCycleRate(GetModelPtr(),iSequence); }
	float	GetLastVisibleCycle( CStudioHdr *pStudioHdr, int iSequence );
	virtual float	GetIdealSpeed( ) const;
	virtual float	GetIdealAccel( ) const;
	virtual void	StudioFrameAdvance(); // advance animation frame to some time in the future
	virtual void ResetSequenceInfo();
	virtual bool IsActivityFinished();
	virtual float	GetSequenceGroundSpeed( CStudioHdr *pStudioHdr, int iSequence );
	virtual bool BecomeRagdollOnClient( const Vector &force );
	virtual bool IsRagdoll();
	virtual bool CanBecomeRagdoll( void ); //Check if this entity will ragdoll when dead.
	virtual bool BecomeRagdoll( const CTakeDamageInfo& info, const Vector& force );
	virtual void GetSkeleton( CStudioHdr *pStudioHdr, Vector *pos, Quaternion *q, Vector *scales, BoneList *boneList );
	virtual void GetBoneTransform( int iBone, matrix3x4_t &pBoneToWorld );
	virtual void SetupBones( matrix3x4_t *pBoneToWorld, int boneMask, int boneMergeMask );
	virtual void DispatchAnimEvents( CBaseAnimating *eventHandler ); // Handle events that have happend since last time called up until X seconds into the future
	virtual void HandleAnimEvent( animevent_t *pEvent );
	virtual bool HandleScriptedAnimEvent( animevent_t *event );
	virtual bool HandleBehaviorAnimEvent( animevent_t *event );
	virtual void AnimEventScriptCallback( const char *name );
	// The modus operandi for pose parameters is that you should not use the const char * version of the functions
	// in general code -- it causes many many string comparisons, which is slower than you think. Better is to
	// save off your pose parameters in member variables in your derivation of this function:
	virtual void	PopulatePoseParameters( void );
	// These return the attachment in world space
	virtual bool GetAttachment( int iAttachment, matrix3x4_t &attachmentToWorld );
	virtual void OnScriptAnimStart( int sequence );
	virtual void OnScriptAnimStop();
	virtual void UpdateAnimation();
// Controllers.
	virtual void InitBoneControllers( void );
	virtual Vector GetGroundSpeedVelocity( void );
	virtual void InvalidateBoneCache();
	virtual bool IsViewModel() const;
	virtual bool IsViewModelOrWeaponClone() const;
	virtual bool IsFirstPersonProxy() const;
	// Fire
	virtual void Ignite( float flFlameLifetime, bool bNPCOnly = true, float flSize = 0.0f, bool bCalledByLevelDesigner = false );
	virtual void IgniteLifetime( float flFlameLifetime );
	virtual void IgniteUseCheapEffect( bool useCheapEffect );
	virtual void Extinguish();
	virtual bool IsFrozen();
	virtual void Freeze( float freezeAmount, CBaseEntity *freezer, Ray_t *freezeRay );
	virtual void Unfreeze();
	// Dissolve, returns true if the ragdoll has been created
	virtual bool Dissolve( const char *pMaterialName, float flStartTime, bool bNPCOnly = true, int nDissolveType = 0, Vector vDissolverOrigin = vec3_origin, int iMagnitude = 0 );
	virtual void SetLightingOriginRelative( CBaseEntity *pLightingOriginRelative );
	virtual void SetLightingOrigin( CBaseEntity *pLightingOrigin );
	inline float GetSequenceGroundSpeed( int iSequence ) { return GetSequenceGroundSpeed(GetModelPtr(), iSequence); }
	void	ResetActivityIndexes ( void );
	void    ResetEventIndexes ( void );
	int		SelectWeightedSequence ( Activity activity );
	int		SelectWeightedSequence ( Activity activity, int curSequence );
	int		SelectWeightedSequenceFromModifiers( Activity activity, CUtlSymbol *pActivityModifiers, int iModifierCount );
	int		SelectHeaviestSequence ( Activity activity );
	int		LookupActivity( const char *label );
	int		LookupSequence ( const char *label );
	inline int ScriptLookupSequence( const char *label ) { return LookupSequence( label ); }
	KeyValues *GetSequenceKeyValues( int iSequence );

	float GetSequenceMoveYaw( int iSequence );
	float GetSequenceMoveDist( CStudioHdr *pStudioHdr, int iSequence );
	inline float GetSequenceMoveDist( int iSequence ) { return GetSequenceMoveDist(GetModelPtr(),iSequence);}
	void  GetSequenceLinearMotion( int iSequence, Vector *pVec );
	const char *GetSequenceName( int iSequence );
	const char *GetSequenceActivityName( int iSequence );
	Activity GetSequenceActivity( int iSequence );

	// This will stop animation until you call ResetSequenceInfo() at some point in the future
	void StopAnimation( void );

	bool HasAnimEvent( int nSequence, int nEvent );
	void ScriptDispatchAnimEvents( HSCRIPT hScript );

	int		LookupPoseParameter( CStudioHdr *pStudioHdr, const char *szName );
	inline int	LookupPoseParameter( const char *szName ) { return LookupPoseParameter(GetModelPtr(), szName); }
	int ScriptLookupPoseParameter( const char *szName ) { return LookupPoseParameter( szName ); }

	float	SetPoseParameter( CStudioHdr *pStudioHdr, const char *szName, float flValue );
	inline float SetPoseParameter( const char *szName, float flValue ) { return SetPoseParameter( GetModelPtr(), szName, flValue ); }
	float	SetPoseParameter( CStudioHdr *pStudioHdr, int iParameter, float flValue );
	inline float SetPoseParameter( int iParameter, float flValue ) { return SetPoseParameter( GetModelPtr(), iParameter, flValue ); }
	inline float ScriptSetPoseParameter( int iParameter, float flValue ) { return SetPoseParameter( iParameter, flValue ); }

	float	GetPoseParameter( const char *szName );
	float	GetPoseParameter( int iParameter );
	bool	GetPoseParameterRange( int index, float &minValue, float &maxValue );
	bool	HasPoseParameter( int iSequence, const char *szName );
	bool	HasPoseParameter( int iSequence, int iParameter );
	float	EdgeLimitPoseParameter( int iParameter, float flValue, float flBase = 0.0f );


	int  LookupBone( const char *szName );
	void GetBonePosition( const char *szName, Vector &origin, QAngle &angles );
	void GetBonePosition( int iBone, Vector &origin, QAngle &angles );
	int	GetPhysicsBone( int boneIndex );

	int GetNumBones ( void );

	int  FindTransitionSequence( int iCurrentSequence, int iGoalSequence, int *piDir );
	bool GotoSequence( int iCurrentSequence, float flCurrentCycle, float flCurrentRate, int iGoalSequence, int &iNextSequence, float &flCycle, int &iDir );
	int  GetEntryNode( int iSequence );
	int  GetExitNode( int iSequence );

	void GetEyeballs( Vector &origin, QAngle &angles ); // ?? remove ??

	int LookupAttachment( const char *szName );

	// These return the attachment in world space
	bool GetAttachment( const char *szName, Vector &absOrigin, QAngle &absAngles );
	bool GetAttachment( int iAttachment, Vector &absOrigin, QAngle &absAngles );
	int GetAttachmentBone( int iAttachment );

	// These return the attachment in the space of the entity
	bool GetAttachmentLocal( const char *szName, Vector &origin, QAngle &angles );
	bool GetAttachmentLocal( int iAttachment, Vector &origin, QAngle &angles );
	bool GetAttachmentLocal( int iAttachment, matrix3x4_t &attachmentToLocal );

	// Non-angle versions of the attachments in world space
	bool GetAttachment( const char *szName, Vector &absOrigin, Vector *forward = NULL, Vector *right = NULL, Vector *up = NULL );
	bool GetAttachment( int iAttachment, Vector &absOrigin, Vector *forward = NULL, Vector *right = NULL, Vector *up = NULL );

	Vector ScriptGetAttachmentOrigin( int iAttachment );
	QAngle ScriptGetAttachmentAngles( int iAttachment );
	Vector ScriptGetBoneOrigin( int iBone );
	QAngle ScriptGetBoneAngles( int iBone );

	void SetBodygroup( int iGroup, int iValue );
	int GetBodygroup( int iGroup );
	int GetSkin() const;
	void SetSkin( int nSkin );

	const char *GetBodygroupName( int iGroup );
	const char *GetBodygroupPartName( int iGroup, int iPart );
	int FindBodygroupByName( const char *name );
	int GetBodygroupCount( int iGroup );
	int GetNumBodyGroups( void );

	void	SetHitboxSet( int setnum );
	void	SetHitboxSetByName( const char *setname );
	int		GetHitboxSet( void );
	char const *GetHitboxSetName( void );
	int		GetHitboxSetCount( void );
	int		GetHitboxBone( int hitboxIndex );
	bool	LookupHitbox( const char *szName, int& outSet, int& outBox );

	// Computes a box that surrounds all hitboxes
	bool ComputeHitboxSurroundingBox( Vector *pVecWorldMins, Vector *pVecWorldMaxs );
	bool ComputeEntitySpaceHitboxSurroundingBox( Vector *pVecWorldMins, Vector *pVecWorldMaxs );

	// Clone a CBaseAnimating from another (copies model & sequence data)
	void CopyAnimationDataFrom( CBaseAnimating *pSource );

	int ExtractBbox( int sequence, Vector& mins, Vector& maxs );
	void SetSequenceBox( void );
	int RegisterPrivateActivity( const char *pszActivityName );

	void	ResetClientsideFrame( void );

	// Return's the controller's angle/position in bone space.
	float	GetBoneController( int iController );

	// Maps the angle/position value you specify into the bone's start/end and sets the specified controller to the value.
	float	SetBoneController( int iController, float flValue );
	void	GetVelocity( Vector *vVelocity, AngularImpulse *vAngVelocity );

	// these two need to move somewhere else
	LocalFlexController_t GetNumFlexControllers( void );
	const char *GetFlexDescFacs( int iFlexDesc );
	const char *GetFlexControllerName( LocalFlexController_t iFlexController );
	const char *GetFlexControllerType( LocalFlexController_t iFlexController );

	bool GetIntervalMovement( float flIntervalUsed, bool &bMoveSeqFinished, Vector &newPosition, QAngle &newAngles );
	bool GetSequenceMovement( int nSequence, float fromCycle, float toCycle, Vector &deltaPosition, QAngle &deltaAngles );
	float GetInstantaneousVelocity( float flInterval = 0.0 );
	float GetEntryVelocity( int iSequence );
	float GetExitVelocity( int iSequence );
	float GetMovementFrame( float flDist );
	bool HasMovement( int iSequence );

	void ReportMissingActivity( int iActivity );
	virtual bool TestCollision( const Ray_t &ray, unsigned int fContentsMask, trace_t& tr ) override;
	virtual bool TestHitboxes( const Ray_t &ray, unsigned int fContentsMask, trace_t& tr ) override;
	class CBoneCache *GetBoneCache( void );
	void InvalidateBoneCacheIfOlderThan( float deltaTime );
	virtual int DrawDebugTextOverlays( void ) override;

	// See note in code re: bandwidth usage!!!
	void DrawServerHitboxes( float duration = 0.0f, bool monocolor = false );
	void DrawRawSkeleton( matrix3x4_t boneToWorld[], int boneMask, bool noDepthTest = true, float duration = 0.0f, bool monocolor = false );

	void SetModelScale( float scale, float change_duration = 0.0f );
	inline void ScriptSetModelScale( float scale, float change_duration = 0.0f ) { SetModelScale( scale, change_duration ); }
	float GetModelScale() const;
	void UpdateModelScale();

	// also calculate IK on server? (always done on client)
	void EnableServerIK();
	void DisableServerIK();

	// for ragdoll vs. car
	int GetHitboxesFrontside( int *boxList, int boxMax, const Vector &normal, float dist );
	void GetInputDispatchEffectPosition( const char *sInputString, Vector &pOrigin, QAngle &pAngles );

	// Send a muzzle flash event to the client for this entity.
	void DoMuzzleFlash();

	bool IsOnFire();
	void Scorch( int rate, int floor );
	void InputIgnite( inputdata_t &inputdata );
	void InputIgniteLifetime( inputdata_t &inputdata );
	void InputIgniteNumHitboxFires( inputdata_t &inputdata );
	void InputIgniteHitboxFireScale( inputdata_t &inputdata );
	void InputBecomeRagdoll( inputdata_t &inputdata );

	bool IsDissolving();
	void TransferDissolveFrom( CBaseAnimating *pAnim );

	void SetLightingOriginRelative( string_t strLightingOriginRelative );
	CBaseEntity *GetLightingOriginRelative();
	void SetLightingOrigin( string_t strLightingOrigin );
	CBaseEntity *GetLightingOrigin();

	const float* GetPoseParameterArray();
	const float* GetEncodedControllerArray();

	void BuildMatricesWithBoneMerge( const CStudioHdr *pStudioHdr, const QAngle& angles,
		const Vector& origin, const Vector pos[MAXSTUDIOBONES],
		const Quaternion q[MAXSTUDIOBONES], matrix3x4_t bonetoworld[MAXSTUDIOBONES],
		CBaseAnimating *pParent, CBoneCache *pParentCache );

	void SetFadeDistance( float minFadeDist, float maxFadeDist );

	int GetBoneCacheFlags( void );
	void SetBoneCacheFlags( unsigned short fFlag );
	void ClearBoneCacheFlags( unsigned short fFlag );
	bool PrefetchSequence( int iSequence );

	void InitStepHeightAdjust( void );
	void SetIKGroundContactInfo( float minHeight, float maxHeight );
	void UpdateStepOrigin( void );
	Vector GetStepOrigin( void ) const;
	QAngle GetStepAngles( void ) const;
	void ScriptSetModel( const char *pszModel );


	static void** SetupBones(void* thisptr, void* pBoneToWorldOut, unsigned int nBoneMask, unsigned int nBoneMergeMask);
	static void* GetBoneCache(void* thisptr, bool bForceRebuild, unsigned int nBoneMask);

private:
	void LockStudioHdr();
	void UnlockStudioHdr();

	void StudioFrameAdvanceInternal( CStudioHdr *pStudioHdr, float flInterval );
	void InputSetLightingOriginRelative( inputdata_t &inputdata );
	void InputSetLightingOrigin( inputdata_t &inputdata );
	void InputSetModelScale( inputdata_t &inputdata );
	void InputSetModel( inputdata_t &inputdata );
	void InputSetCycle( inputdata_t &inputdata );
	void InputSetPlaybackRate( inputdata_t &inputdata );
	bool CanSkipAnimation( void );

	// FIXME: necessary so that cyclers can hack m_bSequenceFinished
	friend class CFlexCycler;
	friend class CCycler;
	friend class CBlendingCycler;
protected:
	~CBaseAnimating() override;
};

EXTERN_SEND_TABLE(DT_BaseAnimating);





#define ANIMATION_SEQUENCE_BITS			12	// 4096 sequences
#define ANIMATION_SKIN_BITS				10	// 1024 body skin selections FIXME: this seems way high
#define ANIMATION_BODY_BITS				32	// body combinations
#define ANIMATION_HITBOXSET_BITS		2	// hit box sets 
#if defined( TF_DLL )
#define ANIMATION_POSEPARAMETER_BITS	8	// pose parameter resolution
#else
#define ANIMATION_POSEPARAMETER_BITS	11	// pose parameter resolution
#endif
#define ANIMATION_PLAYBACKRATE_BITS		8	// default playback rate, only used on leading edge detect sequence changes

#endif // BASEANIMATING_H
