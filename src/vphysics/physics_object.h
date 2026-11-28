//========= Copyright Valve Corporation, All rights reserved. ============//
#ifndef VPHYSICS_PHYSICS_OBJECT_H
#define VPHYSICS_PHYSICS_OBJECT_H

#include "tier0/platform.h"
#include "mathlib/vector.h"

class CPhysCollide;
class IPhysicsShadowController;
class IPhysicsFrictionSnapshot;
class IPredictedPhysicsObject;
struct hlshadowcontrol_params_t;
struct matrix3x4_t;

// Original cstrike15 public/vphysics_interface.h API, in the complete TFO order.
// Native table: vphysics.dll+0x133640 (90 entries), concrete +0x133910.
// The extra +0x30 word accessors at 24/25 are descriptively named: no Source name
// has been established for this field. No SDK construction or deletion is supported.
class IPhysicsObject
{
protected:
	virtual ~IPhysicsObject() = 0;

public:
	virtual bool IsStatic() const = 0;
	virtual bool IsAsleep() const = 0;
	virtual bool IsTrigger() const = 0;
	virtual bool IsFluid() const = 0;
	virtual bool IsHinged() const = 0;
	virtual bool IsCollisionEnabled() const = 0;
	virtual bool IsGravityEnabled() const = 0;
	virtual bool IsDragEnabled() const = 0;
	virtual bool IsMotionEnabled() const = 0;
	virtual bool IsMoveable() const = 0;
	virtual bool IsAttachedToConstraint(bool bExternalOnly) const = 0;
	virtual void EnableCollisions(bool enable) = 0;
	virtual void EnableGravity(bool enable) = 0;
	virtual void EnableDrag(bool enable) = 0;
	virtual void EnableMotion(bool enable) = 0;
	virtual void SetGameData(void* pGameData) = 0;
	virtual void* GetGameData() const = 0;
	virtual void SetGameFlags(uint16 userFlags) = 0;
	virtual uint16 GetGameFlags() const = 0;
	virtual void SetGameIndex(uint16 gameIndex) = 0;
	virtual uint16 GetGameIndex() const = 0;
	virtual void SetCallbackFlags(uint16 callbackflags) = 0;
	virtual uint16 GetCallbackFlags() const = 0;
	virtual void SetNativeObjectFlags(uint16 flags) = 0;
	virtual uint16 GetNativeObjectFlags() const = 0;
	virtual void Wake() = 0;
	virtual void Sleep() = 0;
	virtual void RecheckCollisionFilter() = 0;
	virtual void RecheckContactPoints(bool bSearchForNewContacts = false) = 0;
	virtual void SetMass(float mass) = 0;
	virtual float GetMass() const = 0;
	virtual float GetInvMass() const = 0;
	virtual Vector GetInertia() const = 0;
	virtual Vector GetInvInertia() const = 0;
	virtual void SetInertia(const Vector& inertia) = 0;
	virtual void SetDamping(const float* speed, const float* rot) = 0;
	virtual void GetDamping(float* speed, float* rot) const = 0;
	virtual void SetDragCoefficient(float* pDrag, float* pAngularDrag) = 0;
	virtual void SetBuoyancyRatio(float ratio) = 0;
	virtual int GetMaterialIndex() const = 0;
	virtual void SetMaterialIndex(int materialIndex) = 0;
	virtual uint GetContents() const = 0;
	virtual void SetContents(uint contents) = 0;
	virtual float GetSphereRadius() const = 0;
	virtual void SetSphereRadius(float radius) = 0;
	virtual float GetEnergy() const = 0;
	virtual Vector GetMassCenterLocalSpace() const = 0;
	virtual void SetPosition(const Vector& worldPosition, const QAngle& angles, bool isTeleport) = 0;
	virtual void SetPositionMatrix(const matrix3x4_t& matrix, bool isTeleport) = 0;
	virtual void GetPosition(Vector* worldPosition, QAngle* angles) const = 0;
	virtual void GetPositionMatrix(matrix3x4_t* positionMatrix) const = 0;
	virtual void SetVelocity(const Vector* velocity, const AngularImpulse* angularVelocity) = 0;
	virtual void SetVelocityInstantaneous(const Vector* velocity, const AngularImpulse* angularVelocity) = 0;
	virtual void GetVelocity(Vector* velocity, AngularImpulse* angularVelocity) const = 0;
	virtual void AddVelocity(const Vector* velocity, const AngularImpulse* angularVelocity) = 0;
	virtual void GetVelocityAtPoint(const Vector& worldPosition, Vector* pVelocity) const = 0;
	virtual void GetImplicitVelocity(Vector* velocity, AngularImpulse* angularVelocity) const = 0;
	virtual void LocalToWorld(Vector* worldPosition, const Vector& localPosition) const = 0;
	virtual void WorldToLocal(Vector* localPosition, const Vector& worldPosition) const = 0;
	virtual void LocalToWorldVector(Vector* worldVector, const Vector& localVector) const = 0;
	virtual void WorldToLocalVector(Vector* localVector, const Vector& worldVector) const = 0;
	virtual void ApplyForceCenter(const Vector& forceVector) = 0;
	virtual void ApplyForceOffset(const Vector& forceVector, const Vector& worldPosition) = 0;
	virtual void ApplyTorqueCenter(const AngularImpulse& torque) = 0;
	virtual void CalculateForceOffset(const Vector& forceVector, const Vector& worldPosition, Vector* centerForce, AngularImpulse* centerTorque) const = 0;
	virtual void CalculateVelocityOffset(const Vector& forceVector, const Vector& worldPosition, Vector* centerVelocity, AngularImpulse* centerAngularVelocity) const = 0;
	virtual float CalculateLinearDrag(const Vector& unitDirection) const = 0;
	virtual float CalculateAngularDrag(const Vector& objectSpaceRotationAxis) const = 0;
	virtual bool GetContactPoint(Vector* contactPoint, IPhysicsObject** contactObject) const = 0;
	virtual void SetShadow(float maxSpeed, float maxAngularSpeed, bool allowPhysicsMovement, bool allowPhysicsRotation) = 0;
	virtual void UpdateShadow(const Vector& targetPosition, const QAngle& targetAngles, bool tempDisableGravity, float timeOffset) = 0;
	virtual int GetShadowPosition(Vector* position, QAngle* angles) const = 0;
	virtual IPhysicsShadowController* GetShadowController() const = 0;
	virtual void RemoveShadowController() = 0;
	virtual float ComputeShadowControl(const hlshadowcontrol_params_t& params, float secondsToArrival, float dt) = 0;
	virtual const CPhysCollide* GetCollide() const = 0;
	virtual const char* GetName() const = 0;
	virtual void BecomeTrigger() = 0;
	virtual void RemoveTrigger() = 0;
	virtual void BecomeHinged(int localAxis) = 0;
	virtual void RemoveHinged() = 0;
	virtual IPhysicsFrictionSnapshot* CreateFrictionSnapshot() = 0;
	virtual void DestroyFrictionSnapshot(IPhysicsFrictionSnapshot* pSnapshot) = 0;
	virtual void OutputDebugInfo() const = 0;
	virtual void SetUseAlternateGravity(bool bSet) = 0;
	virtual void SetCollisionHints(uint32 collisionHints) = 0;
	virtual uint32 GetCollisionHints() const = 0;
	virtual IPredictedPhysicsObject* GetPredictedInterface() const = 0;
	virtual void SyncWith(IPhysicsObject* pOther) = 0;

	bool IsPredicted() const { return GetPredictedInterface() != nullptr; }

protected:
	IPhysicsObject() = delete;
	IPhysicsObject(const IPhysicsObject&) = delete;
	IPhysicsObject& operator=(const IPhysicsObject&) = delete;
};

#endif // VPHYSICS_PHYSICS_OBJECT_H
