#ifndef ISTATICCLASSSYSTEM_H
#define ISTATICCLASSSYSTEM_H
#include "tier0/platform.h"

//-----------------------------------------------------------------------------
// The engine's std::string (MSVC x64, release layout): inline buffer or heap
// pointer, then length and capacity. Zero-filled storage is a valid empty
// string for the engine's std::string::assign. Declared by hand because the
// SDK's own std::string has a different layout in debug builds.
//-----------------------------------------------------------------------------
struct EngineStdString_t
{
	union
	{
		char m_szInline[16];
		char* m_pszHeap;
	};
	size_t m_nSize;
	size_t m_nCapacity;

	inline bool IsEmpty() const { return m_nSize == 0; }
	inline const char* String() const { return m_nCapacity >= sizeof(m_szInline) ? m_pszHeap : m_szInline; }
};
static_assert(sizeof(EngineStdString_t) == 32);

//-----------------------------------------------------------------------------
// A model named by a player class's set file and its optional ":skin" suffix.
//-----------------------------------------------------------------------------
struct StaticClassModel_t
{
	EngineStdString_t m_Name;
	int m_nSkin;
};
static_assert(sizeof(StaticClassModel_t) == 40);

// Player class records: a static array in the engine, one per set file.
// Record stride is asserted against the native vector constructor below.
constexpr size_t STATIC_CLASS_RECORD_COUNT = 100;

// Field type the class system reports for std::string fields ("bodymodel").
constexpr int STATIC_CLASS_FIELD_STD_STRING = 0x21;

// Native reflection tables engine+0x6CE4C0/+0x6CF670 supply every common
// field's name, type and offset. The four movement states use +0x6CF8A0.
// These names are serialized .set keys, not claimed recovered C++ symbols.
struct StaticClassMovementState_t
{
	float viewheight[3];
	float firstpersonproxyoffset[3];
	float hull_min[3];
	float hull_max[3];
	int footstepInterval;
	int footstepIntervalSprint;
	int footstepRunSoundRadius;
	int footstepWalkSoundRadius;
	float footstepMinSpeed;
	float speed;
	float sprintSpeed;
	float lowSpeed;
	float acceleration;
	float deceleration;
	float lowAcceleration;
	float sprintAcceleration;
	float sprintDeceleration;
	float stepDipTime;
	float stepDipDist;
	float stepShakeStartTime;
	float stepShakeEndTime;
	float stepShakeMagnitude;
	float stepShakeFrequencyHorz;
	float stepShakeFrequencyVert;
};
static_assert(offsetof(StaticClassMovementState_t, hull_min) == 24);
static_assert(offsetof(StaticClassMovementState_t, footstepInterval) == 48);
static_assert(offsetof(StaticClassMovementState_t, speed) == 68);
static_assert(sizeof(StaticClassMovementState_t) == 128);

enum class StaticClassStance_t : int
{
	STAND = 0,
	CROUCH = 1,
	DEAD = 2,
	OBSERVE = 3,
};

// +0xF7450 parses these values; +0xF7180 applies operations to a 56-byte copy.
struct StaticClassModValues_t
{
	float health;
	float powerRegenRate;
	float dodgeDuration;
	float dodgeSpeed;
	float dodgePowerDrain;
	float smartAmmoLockTimeModifier;
	float wallrun_timeLimit;
	float wallrun_hangTimeLimit;
	bool wallrun;
	bool doubleJump;
	bool dodge;
	bool sprint;
	bool stealthSounds;
	float meleeDamage;
	float meleePushback;
	float meleeLungeSpeed;
	float meleeSpreadAngle;
};
static_assert(offsetof(StaticClassModValues_t, wallrun) == 32);
static_assert(offsetof(StaticClassModValues_t, meleeDamage) == 40);
static_assert(sizeof(StaticClassModValues_t) == 56);

// Reconstructed enum spellings. Native +0xF6CF0/+0xF6F70 establish values.
enum class StaticClassModValueType_t : int
{
	NONE = 0,
	INTEGER = 1,
	FLOAT = 2,
	BOOLEAN = 3,
	QUAD_WORD = 4, // Native assignment copies eight bytes; semantic name unknown.
};
enum class StaticClassModOperationType_t : int
{
	NONE = 0,
	ASSIGN = 1,
	ADD_PREFIX = 2, // "++value"/"--value"
	MULTIPLY = 3, // "*value" or reciprocal "/value"
	ADD_SUFFIX = 4, // "value++"/"value--"
};
struct StaticClassModOperation_t
{
	StaticClassModValueType_t m_ValueType;
	StaticClassModOperationType_t m_Operation;
	union
	{
		float m_flValue;
		bool m_bValue;
		uint64 m_nQuadWordValue;
	};
};
static_assert(offsetof(StaticClassModOperation_t, m_flValue) == 8);
static_assert(sizeof(StaticClassModOperation_t) == 16);

struct StaticClassMod_t
{
	uint64 m_nNameSymbol;
	StaticClassModOperation_t health;
	StaticClassModOperation_t powerRegenRate;
	StaticClassModOperation_t dodgeDuration;
	StaticClassModOperation_t dodgeSpeed;
	StaticClassModOperation_t dodgePowerDrain;
	StaticClassModOperation_t smartAmmoLockTimeModifier;
	StaticClassModOperation_t wallrun_timeLimit;
	StaticClassModOperation_t wallrun_hangTimeLimit;
	StaticClassModOperation_t wallrun;
	StaticClassModOperation_t doubleJump;
	StaticClassModOperation_t dodge;
	StaticClassModOperation_t sprint;
	StaticClassModOperation_t stealthSounds;
	StaticClassModOperation_t meleeDamage;
	StaticClassModOperation_t meleePushback;
	StaticClassModOperation_t meleeLungeSpeed;
	StaticClassModOperation_t meleeSpreadAngle;
};
static_assert(offsetof(StaticClassMod_t, health) == 8);
static_assert(offsetof(StaticClassMod_t, wallrun) == 136);
static_assert(offsetof(StaticClassMod_t, meleeSpreadAngle) == 264);
static_assert(sizeof(StaticClassMod_t) == 280);

// Complete engine-owned record. Constructor +0xF51F0 initializes the native
// strings; +0x1D950 constructs 100 records with stride 10064. +0xF7880 proves
// the thirty 280-byte ClassMods and the 64-bit count at the end.
class CStaticClassRecord
{
public:
	CStaticClassRecord() = delete;
	CStaticClassRecord(const CStaticClassRecord&) = delete;
	CStaticClassRecord& operator=(const CStaticClassRecord&) = delete;
	int64 SetPreCache(void* pKeyValues, char bUnknown);

	char m_szName[32];
	EngineStdString_t footstep_type;
	bool automantle;
	bool healthpacks;
	bool jump;
	float fov;
	float viewmodelfov;
	float jumpHeight;
	float speedScaleSide;
	float speedScaleBack;
	float waterFriction;
	float stepHeight;
	float stepTestDist;
	float physicsMass;
	float physicsIgnoreBelowMass;
	float physicsSoftBelowMass;
	float physicsPushMassLimit;
	float physicsPushSpeedLimit;
	float airSpeed;
	float airAcceleration;
	float footstepAccelReduce;
	float impactSpeed;
	float hardFallDist;
	float viewkickFallDistMin;
	float viewkickFallDistMax;
	float viewkickFallDistMaxScale;
	float sprinttiltMaxRoll;
	float dodgeAnimDuration;
	float dodgeInterval;
	float dodgeStopSpeed;
	float dodgeHeight;
	float dodgeHeightMax;
	float dodgeVerticalHeight;
	float dodgePowerDelay;
	float deathcamRotateSpeed;
	float deathcamDistanceMin;
	float deathcamDistanceMax;
	float deathcamDistanceGrowRate;
	float deathcamExtraHeight;
	float deathcamMinHeight;
	float deathcamLookdownTime;
	float deathcamLookdownPitch;
	float chasecamDistanceMax;
	float chasecamMaxOrbitDepth;
	float chasecamMaxPitchUp;
	bool context_action_can_melee;
	float leech_range;
	bool context_action_can_use;
	float mountZiplineTime;
	float useZiplineCooldown;
	float ziplineSpeed;
	float ziplineAcceleration;
	float ziplineJumpOffSpeed;
	float magneticRange;
	float rodeoCooldownTime;
	float rodeoViewdriftMinTitanSpeed;
	float rodeoViewdriftMaxTitanSpeed;
	float rodeoViewdriftPitchScaleMin;
	float rodeoViewdriftPitchScaleMax;
	float rodeoViewdriftPitchSpeedMin;
	float rodeoViewdriftPitchSpeedMax;
	float rodeoViewdriftYawScaleMin;
	float rodeoViewdriftYawScaleMax;
	float rodeoViewdriftYawSpeedMin;
	float rodeoViewdriftYawSpeedMax;
	float aimAngleBackwardEnd;
	float aimAngleForwardStart;
	float aimAngleForwardEnd;
	float aimAngleBackwardStart;
	float cockpitSwayGain;
	float cockpitSwayMinOriginX;
	float cockpitSwayMinOriginY;
	float cockpitSwayMinOriginZ;
	float cockpitSwayMaxOriginX;
	float cockpitSwayMaxOriginY;
	float cockpitSwayMaxOriginZ;
	float cockpitSwayMinAnglePitch;
	float cockpitSwayMinAngleYaw;
	float cockpitSwayMinAngleRoll;
	float cockpitSwayMaxAnglePitch;
	float cockpitSwayMaxAngleYaw;
	float cockpitSwayMaxAngleRoll;
	float cockpitSwayTurnAngleFactor;
	float cockpitSwayTurnAngleRollFactor;
	float cockpitSwayTurnOriginFactor;
	float cockpitSwayMoveAngleFactor;
	float cockpitSwayMoveAngleRollFactor;
	float cockpitSwayMoveOriginFactor;
	float damageImpulseScale;
	float damageImpulseScaleAir;
	float damageImpulseSpeedBoostLimit;
	float damageImpulseSpeedLossLimit;
	float doomStateMoveSpeedScale;
	float doomStateAccelScale;
	bool doFaceAnim;
	StaticClassModel_t m_BodyModel;
	StaticClassModel_t m_ArmsModel;
	EngineStdString_t m_CockpitModel; // No precache-index field: class starts next.
	EngineStdString_t m_Class;
	EngineStdString_t m_WeaponClass;
	EngineStdString_t sound_superJump;
	EngineStdString_t sound_superJumpFail;
	EngineStdString_t sound_dodge;
	EngineStdString_t sound_dodgeFail;
	EngineStdString_t sound_groundImpact;
	EngineStdString_t sound_wallrunImpact;
	EngineStdString_t sound_wallHangStart;
	EngineStdString_t sound_wallHangComplete;
	EngineStdString_t sound_wallrunSlip;
	EngineStdString_t sound_wallHangSlip;
	EngineStdString_t sound_wallrunFall;
	EngineStdString_t sound_wallHangFall;
	EngineStdString_t sound_standToCrouch;
	EngineStdString_t sound_crouchToStand;
	int aiEnemy_priority;
	int viewPunchSpring;
	float titan_footstep_damage;
	float titan_footstep_damage_min_speed;
	float titan_footstep_damage_height_check_ratio;
	float titan_footstep_damage_interval;
	int m_nArmorType;
	int m_nClassType;
	StaticClassMovementState_t m_MovementStates[4];
	StaticClassModValues_t m_ModValues;
	StaticClassMod_t m_ClassMods[30];
	uint64 m_nClassModCount;

private:
	~CStaticClassRecord() = delete;
};
static_assert(offsetof(CStaticClassRecord, footstep_type) == 32);
static_assert(offsetof(CStaticClassRecord, jump) == 66);
static_assert(offsetof(CStaticClassRecord, fov) == 68);
static_assert(offsetof(CStaticClassRecord, context_action_can_melee) == 228);
static_assert(offsetof(CStaticClassRecord, context_action_can_use) == 236);
static_assert(offsetof(CStaticClassRecord, doFaceAnim) == 424);
static_assert(offsetof(CStaticClassRecord, m_BodyModel) == 432);
static_assert(offsetof(CStaticClassRecord, m_ArmsModel) == 472);
static_assert(offsetof(CStaticClassRecord, m_CockpitModel) == 512);
static_assert(offsetof(CStaticClassRecord, m_Class) == 544);
static_assert(offsetof(CStaticClassRecord, m_WeaponClass) == 576);
static_assert(offsetof(CStaticClassRecord, sound_superJump) == 608);
static_assert(offsetof(CStaticClassRecord, aiEnemy_priority) == 1056);
static_assert(offsetof(CStaticClassRecord, m_nArmorType) == 1080);
static_assert(offsetof(CStaticClassRecord, m_MovementStates) == 1088);
static_assert(offsetof(CStaticClassRecord, m_ModValues) == 1600);
static_assert(offsetof(CStaticClassRecord, m_ClassMods) == 1656);
static_assert(offsetof(CStaticClassRecord, m_nClassModCount) == 10056);
static_assert(sizeof(CStaticClassRecord) == 10064);
constexpr size_t STATIC_CLASS_RECORD_SIZE = sizeof(CStaticClassRecord);

// Native +0xF8D80 writes the record, thirty selected mod pointers, and count.
struct StaticClassModSet_t
{
	CStaticClassRecord* record;
	const StaticClassMod_t* mods[30];
	uint64 count;
};
static_assert(sizeof(StaticClassModSet_t) == 256);

// Complete target table 0x555F48 (40 entries). This Respawn API has no
// counterpart in the Source SDK. Except GetClassRecord and
// GetFieldByName (existing SDK names), semantic method names are [INFERENCE]
// from the retained native bodies and reflected field tables.
class IStaticClassSystem
{
public:
	virtual ~IStaticClassSystem() = default;
	virtual void Initialize() = 0;
	virtual StaticClassMovementState_t* GetMovementState(int classIndex, int stance) = 0;
	virtual CStaticClassRecord* GetClassRecord(int classIndex) = 0;
	virtual int GetClassCount() = 0;
	virtual int FindClassType(const char* name) = 0;
	virtual int GetDefaultClassIndex() = 0;
	virtual int FindClassIndex(const char* name) = 0;
	virtual int FindClassIndexOrDefault(const char* name) = 0;
	virtual const char* GetClassName(int classIndex) = 0;
	virtual const char* GetStanceName(int stance) = 0;
	virtual void ParseMovementState(StaticClassMovementState_t* state, void* keyValues, bool precache) = 0;
	virtual void ParseClassRecord(CStaticClassRecord* record, void* keyValues, bool precache) = 0;
	virtual char GetMovementFieldByName(StaticClassMovementState_t* state, const char* name, int* type, void** field) = 0;
	virtual char GetModValuesFieldByName(StaticClassModValues_t* values, const char* name, int* type, void** field) = 0;
	virtual char GetModFieldByName(StaticClassMod_t* mod, const char* name, int* type, void** field) = 0;
	virtual char GetFieldByName(CStaticClassRecord* record, const char* name, int* type, void** field) = 0;
	virtual char PrecacheField(CStaticClassRecord* record, StaticClassMovementState_t* state, const char* name) = 0;
	virtual void CopyFields(CStaticClassRecord* record, StaticClassMovementState_t* state, void* destination, int size) = 0;
	virtual void BuildFieldLists() = 0;
	virtual uint64 GetPlayerModelCount() = 0;
	virtual const char* GetPlayerModelName(int index) = 0;
	virtual const char* GetPlayerArmsModelName(int index) = 0;
	virtual const char* FindPlayerArmsModel(const char* name) = 0;
	virtual const char* FindPlayerModel(const char* name) = 0;
	virtual int FindPlayerModelIndex(const char* name) = 0;
	virtual int FindPlayerArmsModelIndex(const char* name) = 0;
	virtual const void* GetPlayerModelData(int index) = 0;
	virtual uint64 GetClassSetCount() = 0;
	virtual const char* GetClassSetName(int index) = 0;
	virtual const void* GetClassSetData(int index) = 0;
	virtual const void* FindClassSetData(const char* name) = 0;
	virtual void BuildModSet(StaticClassModSet_t* result, const StaticClassMod_t* mods, uint64 count, uint32 mask, CStaticClassRecord* record) = 0;
	virtual void ApplyModSet(StaticClassModValues_t* values, const StaticClassModSet_t* mods) = 0;
	virtual bool FindModIndex(uint64* index, const char* name, const CStaticClassRecord* record) = 0;
	virtual void ClearModMask(uint32* mask) = 0;
	virtual bool IsModEnabled(const uint32* mask, int index) = 0;
	virtual void EnableMod(uint32* mask, int index) = 0;
	virtual bool AreModMasksEqual(const uint32* first, const uint32* second) = 0;
	virtual int FindClassTypeIndex(const char* name) = 0;
};

#endif // ISTATICCLASSSYSTEM_H
