//=============================================================================//
//
// Purpose: The weapon lock of the movement VM (Move_SetWeaponLock): holsters
//          the player's active weapon while a program needs both hands (the
//          grapple) and gives it back through the game's own weapon
//          transitions. The permission word is only read here; every change
//          goes through the player's holster, deploy or enable function.
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/shared/movement/movement_eval.h"
#include "game/shared/movement/movement_recovery.h"

namespace
{

MovementRateLimiter_t s_WeaponLockWarn[MOVEMENT_DOMAIN_COUNT];

void WarnWeaponLock(const MovementDomain_t domain, const char* const pszReason, const uint32 nPermission)
{
	uint32 nSuppressed = 0;

	if (!s_WeaponLockWarn[static_cast<size_t>(domain)].ShouldWarn(GetTickCount64(), MOVEMENT_WARN_INTERVAL_MS, nSuppressed))
		return;

	const eDLL_T logContext = domain == MovementDomain_t::CLIENT ? eDLL_T::CLIENT : eDLL_T::SERVER;

	if (nSuppressed)
		DevWarning(logContext, "Movement weapon lock: %s (permission=0x%x; %u suppressed)\n", pszReason, nPermission, nSuppressed);
	else
		DevWarning(logContext, "Movement weapon lock: %s (permission=0x%x)\n", pszReason, nPermission);
}

uint32 PermissionValue(const MovementNative_t& native, const uintp player)
{
	return player ? Movement_PlayerField<uint32>(native, player, MovementPlayerField_t::WEAPON_PERMISSION) : 0;
}

bool HasPermission(const MovementNative_t& native, const uintp player)
{
	return (PermissionValue(native, player) & MOVEMENT_WEAPON_LOCK_BIT) != 0;
}

uintp ActiveWeapon(const MovementNative_t& native, const uintp player)
{
	return native.ActiveWeapon(player);
}

bool CallTransition(const MovementNative_t& native, const uintp player, const MovementWeaponTransition_t transition)
{
	const bool bHolster = transition == MovementWeaponTransition_t::HOLSTER;
	native.WeaponTransition(player, transition);
	return HasPermission(native, player) == bHolster;
}

uint32 ActiveWeaponHandle(const MovementNative_t& native, const uintp player)
{
	return Movement_NetworkHandle(Movement_NativeHandle(native, ActiveWeapon(native, player)));
}
}

bool MovementWeaponLock_HasHandle(const uint32 nHandle)
{
	const uint32 nIndex = nHandle & 0xFFFFu;
	return nHandle && nHandle != MOVEMENT_WEAPON_LOCK_UNAVAILABLE && nIndex && nIndex < MOVEMENT_NETWORK_ENTITY_LIMIT;
}

//-----------------------------------------------------------------------------
// Purpose: gives the weapon back when this VM holds the lock
// Input  : nOwnedHandle - the weapon this VM holstered
//          bAllowSlowDeploy - DeployWeapon plays the (slow) deploy animation;
//          without it, or when the owner is no longer active, the weapon is enabled at once
// Output : false when the permission word holds more than this VM's bit or the transition failed
//-----------------------------------------------------------------------------
bool MovementWeaponLock_Release(const MovementNative_t& native, const uintp player, const uint32 nOwnedHandle, const bool bAllowSlowDeploy)
{
	if (!player || !MovementWeaponLock_HasHandle(nOwnedHandle))
		return true;

	const uint32 nPermission = PermissionValue(native, player);

	if (!(nPermission & MOVEMENT_WEAPON_LOCK_BIT))
		return true;

	if (nPermission & ~MOVEMENT_WEAPON_LOCK_BIT)
		return false;

	const MovementWeaponTransition_t transition = ActiveWeaponHandle(native, player) == nOwnedHandle && bAllowSlowDeploy
		? MovementWeaponTransition_t::DEPLOY : MovementWeaponTransition_t::ENABLE;

	return CallTransition(native, player, transition);
}

//-----------------------------------------------------------------------------
// Purpose: Move_SetWeaponLock: holsters or releases the active weapon. The
//          owner's handle is state word MOVEMENT_WEAPON_LOCK_STATE_SLOT so the
//          lock follows prediction and rollback.
// Output : true when the lock is held after the call
//-----------------------------------------------------------------------------
bool MovementWeaponLock_Apply(MovementEvaluation_t& sample, const bool bEnabled)
{
	const MovementNative_t& native = Movement_Native(sample.domain);
	uint32& nOwnedHandle = sample.state[MOVEMENT_WEAPON_LOCK_STATE_SLOT];

	if (!bEnabled)
	{
		if (MovementWeaponLock_HasHandle(nOwnedHandle) && !MovementWeaponLock_Release(native, sample.player, nOwnedHandle, sample.alive))
		{
			WarnWeaponLock(sample.domain, "deferred release while another system holds weapon permission", PermissionValue(native, sample.player));

			if (!HasPermission(native, sample.player))
				nOwnedHandle = 0;

			return false;
		}

		nOwnedHandle = 0;
		return true;
	}

	if (!sample.player || !sample.alive)
	{
		if (MovementWeaponLock_HasHandle(nOwnedHandle) && !MovementWeaponLock_Release(native, sample.player, nOwnedHandle, false))
		{
			WarnWeaponLock(sample.domain, "deferred release on inactive player", PermissionValue(native, sample.player));

			if (!HasPermission(native, sample.player))
				nOwnedHandle = 0;

			return false;
		}

		nOwnedHandle = 0;
		return false;
	}

	if (nOwnedHandle == MOVEMENT_WEAPON_LOCK_UNAVAILABLE)
		return false;

	const uint32 nCurrentHandle = ActiveWeaponHandle(native, sample.player);

	if (!MovementWeaponLock_HasHandle(nCurrentHandle))
	{
		if (MovementWeaponLock_HasHandle(nOwnedHandle) && !MovementWeaponLock_Release(native, sample.player, nOwnedHandle, false))
		{
			WarnWeaponLock(sample.domain, "deferred release without active weapon", PermissionValue(native, sample.player));

			if (!HasPermission(native, sample.player))
				nOwnedHandle = MOVEMENT_WEAPON_LOCK_UNAVAILABLE;

			return false;
		}

		nOwnedHandle = MOVEMENT_WEAPON_LOCK_UNAVAILABLE;
		return false;
	}

	if (MovementWeaponLock_HasHandle(nOwnedHandle))
	{
		if (nOwnedHandle != nCurrentHandle)
		{
			if (!MovementWeaponLock_Release(native, sample.player, nOwnedHandle, false))
			{
				WarnWeaponLock(sample.domain, "deferred release after weapon switch", PermissionValue(native, sample.player));

				if (!HasPermission(native, sample.player))
					nOwnedHandle = MOVEMENT_WEAPON_LOCK_UNAVAILABLE;

				return false;
			}

			nOwnedHandle = MOVEMENT_WEAPON_LOCK_UNAVAILABLE;
			return false;
		}

		if (!HasPermission(native, sample.player))
		{
			nOwnedHandle = MOVEMENT_WEAPON_LOCK_UNAVAILABLE;
			return false;
		}

		return true;
	}

	// Native IsWeaponDisabled also checks independent player and weapon flags: only
	// take the lock when nothing else holds the permission word.
	if (nOwnedHandle != 0 || PermissionValue(native, sample.player) != 0)
	{
		nOwnedHandle = MOVEMENT_WEAPON_LOCK_UNAVAILABLE;
		return false;
	}

	if (!CallTransition(native, sample.player, MovementWeaponTransition_t::HOLSTER))
	{
		WarnWeaponLock(sample.domain, "holster transition refused", PermissionValue(native, sample.player));
		nOwnedHandle = MOVEMENT_WEAPON_LOCK_UNAVAILABLE;
		return false;
	}

	nOwnedHandle = nCurrentHandle;
	return true;
}
