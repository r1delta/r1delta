//=============================================================================//
//
// Purpose: Module-specific native queries used by the predicted movement VM.
//          Player storage and virtual dispatch belong to the recovered client
//          and server player classes, never a parallel movement ABI layout.
//
//=============================================================================//
#ifndef MOVEMENT_NATIVE_H
#define MOVEMENT_NATIVE_H
#include "tier0/platform.h"
#include <cmath>

#include "game/shared/movement/movement_types.h"
#include "game/shared/igamemovement.h"
#include "public/gametrace.h"

constexpr uint8 MOVEMENT_MOVETYPE_TRAVERSE = 13;  // wall climb and mantle


// usercmd fields the movement reads (the command being simulated).
constexpr ptrdiff_t USERCMD_COMMANDNUMBER_OFFSET = 0x0;
constexpr ptrdiff_t USERCMD_TICKCOUNT_OFFSET = 0x4;


// Entity handles: 16 bit index, serial above. The network sends a ten bit
// serial, so the program sees handles with only those bits.
constexpr unsigned MOVEMENT_ENTITY_ENTRY_BITS = 16;
constexpr unsigned MOVEMENT_NETWORK_SERIAL_BITS = 10;
constexpr uint32 MOVEMENT_NETWORK_SERIAL_MASK = (1u << MOVEMENT_NETWORK_SERIAL_BITS) - 1;
constexpr uint32 MOVEMENT_NETWORK_HANDLE_MASK = (MOVEMENT_NETWORK_SERIAL_MASK << MOVEMENT_ENTITY_ENTRY_BITS) | 0xFFFFu;
constexpr unsigned MOVEMENT_NETWORK_ENTITY_LIMIT = 4096;
constexpr uint32 MOVEMENT_INVALID_HANDLE = 0xFFFFFFFFu;

// The weapon permission word: bit 0 is the lock this VM owns, the rest belongs
// to the game.
constexpr uint32 MOVEMENT_WEAPON_LOCK_BIT = 1u;
constexpr uint32 MOVEMENT_WEAPON_LOCK_UNAVAILABLE = 0xFFFFFFFFu;

// Semantic fields backed by the owning player's named native accessors.
enum class MovementPlayerField_t
{
	JUMP_COUNT, JUMP_POWER, WEAPON_PERMISSION,
	DUCK_STATE, DUCK_TIMER, CROUCH_TOGGLE, STANCE, GRAVITY_UP,
	SURFACE_FRICTION, WALL_NORMAL, WATER_JUMP
};

enum class MovementWeaponTransition_t { HOLSTER, DEPLOY, ENABLE };

// A module's own functions, called with a player or the movement object. They
// are the module's, not the SDK's: a failing byte check at hook time already
// refused any other build.
struct MovementNative_t
{
	MovementDomain_t domain;
	const char* name;             // "client" or "authority"
	void* (*PlayerField)(uintp player, MovementPlayerField_t field);
	MoveVector_t (*PlayerVector)(uintp player, MovementPlayerField_t field);
	uintp (*CurrentCommand)(uintp player);
	uint32 (*Handle)(uintp entity);
	uint32 (*Flags)(uintp player);
	uint8 (*MoveType)(uintp player);
	void* (*ScriptInstance)(uintp player);
	uintp (*ActiveWeapon)(uintp player);
	void (*WeaponTransition)(uintp player, MovementWeaponTransition_t transition);
	void (*SetJumpState)(uintp player, int nCount, float flPower);

	bool (*IsAlive)(uintp player);
	bool (*IsTitan)(uintp player);
	bool (*IsOnGround)(uintp player);
	bool (*IsWallRunning)(uintp player);
	bool (*IsZiplining)(uintp player);
	void (*ReadHull)(uintp movement, uintp player, MoveVector_t& mins, MoveVector_t& maxs);
	void (*ReadEyeOffset)(uintp player, MoveVector_t& offset);
	bool (*ReadEntityOrigin)(uintp entity, MoveVector_t& origin);
	// Both the serial and slot must agree before a cached entity is dereferenced.
	uintp (*ResolveEntity)(uint32 nHandle);
	void (*ReadTimes)(float& flTime, float& flFrameTime);
	void (*TraceHull)(const MoveVector_t& start, const MoveVector_t& end, const MoveVector_t& mins, const MoveVector_t& maxs,
		uint32 nMask, uintp player, int nCollisionGroup, CGameTrace* pTrace);
	const char* (*SurfaceName)(int nIndex);
	bool (*Ready)();
};

// The native tables of both modules (movement_authority.cpp, movement_client.cpp);
// Ready() is true once the module's hooks attached.
extern const MovementNative_t g_MovementAuthorityNative;
extern const MovementNative_t g_MovementClientNative;

inline const MovementNative_t& Movement_Native(const MovementDomain_t domain)
{
	return domain == MovementDomain_t::CLIENT ? g_MovementClientNative : g_MovementAuthorityNative;
}

//-----------------------------------------------------------------------------
// Field access
//-----------------------------------------------------------------------------
template<class T>
inline T& MoveField(const uintp base, const ptrdiff_t nOffset)
{
	return *reinterpret_cast<T*>(base + nOffset);
}

template<class T>
inline T& Movement_PlayerField(const MovementNative_t& native, const uintp player, const MovementPlayerField_t field)
{
	return *static_cast<T*>(native.PlayerField(player, field));
}

template<class Player>
inline void* Movement_NativePlayerField(Player* const player, const MovementPlayerField_t field)
{
	switch (field)
	{
	case MovementPlayerField_t::JUMP_COUNT: return &player->GetMovementJumpCount();
	case MovementPlayerField_t::JUMP_POWER: return &player->GetMovementJumpPower();
	case MovementPlayerField_t::WEAPON_PERMISSION: return &player->GetMovementWeaponPermission();
	case MovementPlayerField_t::DUCK_STATE: return &player->GetMovementDuckState();
	case MovementPlayerField_t::DUCK_TIMER: return &player->GetMovementDuckTimer();
	case MovementPlayerField_t::CROUCH_TOGGLE: return &player->GetMovementCrouchToggle();
	case MovementPlayerField_t::STANCE: return &player->GetMovementStance();
	case MovementPlayerField_t::SURFACE_FRICTION: return &player->GetMovementSurfaceFriction();
	case MovementPlayerField_t::WATER_JUMP: return &player->GetMovementWaterJump();
	default: break;
	}
	return nullptr;
}

template<class VectorType>
inline MoveVector_t Movement_ReadVector(const VectorType& value)
{
	return { value.x, value.y, value.z };
}

template<class VectorType>
inline void Movement_WriteVector(VectorType& output, const MoveVector_t& value)
{
	output.x = value.x;
	output.y = value.y;
	output.z = value.z;
}

inline uint32 Movement_NativeHandle(const MovementNative_t& native, const uintp entity)
{
	return entity ? native.Handle(entity) : MOVEMENT_INVALID_HANDLE;
}

// The identity of an entity the program sees: the game keeps a longer serial.
inline uint32 Movement_NetworkHandle(const uint32 nNativeHandle)
{
	if (nNativeHandle == MOVEMENT_INVALID_HANDLE || (nNativeHandle & 0xFFFFu) >= MOVEMENT_NETWORK_ENTITY_LIMIT)
		return MOVEMENT_INVALID_HANDLE;

	return nNativeHandle & MOVEMENT_NETWORK_HANDLE_MASK;
}

inline bool Movement_IsFinite(const MoveVector_t& v)
{
	return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

#endif // MOVEMENT_NATIVE_H
