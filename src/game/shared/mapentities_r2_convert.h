#pragma once

#include <array>
#include "tier0/platform.h"
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace r2port::entity_rewrite {

// Bump whenever RewriteEntityLump can produce different output for the same input. The R2 map
// provider folds it into its on-disk cache fingerprint so cached entity files and BSPs are rebuilt.
inline constexpr uint32 kRewriteVersion = 15;

enum class SpawnMode : size_t {
    CaptureTheFlag,
    AttritionTitanMode,
    FreeForAll,
    TeamDeathmatch,
    PilotHunter,
    Count
};

struct SpawnModeRule {
    std::string_view name;
    std::string_view gameModeKey;
    bool countHuman;
    bool countHumanStart;
    bool countTitan;
    bool countTitanStart;
    bool countFlag;
};

struct SpawnModeCounts {
    uint64 activeSpawnEntities = 0;
    uint64 human = 0;
    uint64 humanStart = 0;
    uint64 titan = 0;
    uint64 titanStart = 0;
    uint64 flag = 0;
};

const SpawnModeRule& GetSpawnModeRule(SpawnMode mode) noexcept;

// Maps an R2 particle system name to the converted system name; returns false to leave the name alone.
using EffectNameMapper = bool (*)(std::string_view system, std::string& target);

struct RewriteOptions {
    std::string_view mapName;
    bool strict = false;
    // When set, effect_name of info_particle_system and prop_dynamic entities is rewritten through it.
    EffectNameMapper effectNameMapper = nullptr;
};

struct ClassCount {
    std::string name;
    uint64 occurrences = 0;
};

struct RewriteReport {
    uint64 entitiesIn = 0;
    uint64 entitiesOut = 0;
    uint64 renamedClassnames = 0;
    uint64 rewrittenValues = 0;
    uint64 preservedZiplineMaterials = 0;
    uint64 renamedEdenSpaceNodes = 0;
    uint64 renamedCtfTeamKeys = 0;
    uint64 droppedScriptMoverLightweight = 0;
    uint64 droppedLightEnvironmentVolume = 0;
    // R2 spawner templates ("spawner" "1": campaign NPCs and triggers that only script spawns; R1 has no such key and would
    // spawn them at map load: an npc_soldier template faults in server_local's NPC spawn on sp_training) and the placed npc_*
    // of campaign (sp_) maps.
    uint64 droppedSpawners = 0;
    // A campaign (sp_) map has no info_intermission, the observer view point the R1 game mode puts a connecting player at
    // (SetPlayerToDefaultViewPoint asserts on a missing one); one is added after each info_player_start.
    uint64 addedViewPoints = 0;
    uint64 unknownConstructs = 0;
    uint64 renamedEffectNames = 0;
    uint64 insertedKeys = 0;
    uint64 loweredNpcKeys = 0;
    // Output entities whose class R1 does not register (mapentities_r1_classes.h); R1 skips them at spawn.
    std::vector<ClassCount> unsupportedClasses;
    std::array<SpawnModeCounts, static_cast<size_t>(SpawnMode::Count)> spawnModes{};
};

struct HistogramEntry {
    std::string name;
    uint64 occurrences = 0;
};

struct MapFeatures {
    uint64 worldspawn = 0;
    uint64 worldspawnSkyKeys = 0;
    uint64 worldspawnFogKeys = 0;
    uint64 fogControllers = 0;
    uint64 lightEnvironments = 0;
    uint64 lightEnvironmentVolumes = 0;
    uint64 skyCameras = 0;
    uint64 spawnZones = 0;
    uint64 menuCameraTargets = 0;
    uint64 menuSceneRefs = 0;
    uint64 skyboxIntroCameras = 0;
    uint64 skyboxLevelCameras = 0;
    uint64 skyboxDayCameras = 0;
    uint64 infoPlayerStarts = 0;
    uint64 infoHardpoints = 0;
    uint64 assaultPoints = 0;
    uint64 triggerEntities = 0;
    uint64 introCameraTargets = 0;
    uint64 spaceNodeTargets = 0;
    uint64 evacuationNodeTargets = 0;
};

struct EntityLumpAnalysis {
    uint64 entities = 0;
    uint64 keyValuePairs = 0;
    std::vector<HistogramEntry> classnames;
    std::vector<HistogramEntry> keys;
    std::array<SpawnModeCounts, static_cast<size_t>(SpawnMode::Count)> spawnModes{};
    MapFeatures features;
};

struct Error : std::runtime_error {
    Error(size_t offset, const std::string& message);

    size_t offset() const noexcept;

private:
    size_t m_offset;
};

// Parses the Valve entity-lump text used by both R2 ENTITIES01 files and R1 .ent files.
// Unknown keys and classname values are opaque and preserved. Strict mode rejects
// non-quoted tokens, duplicate rewrite-sensitive keys, and malformed block structure.
std::string RewriteEntityLump(std::string_view input,
                              const RewriteOptions& options,
                              RewriteReport* report = nullptr);

bool ValidateEntityLump(std::string_view input,
                        bool strict = true,
                        std::string* error = nullptr);

// Offline analysis helper for the CLI. Histograms contain one entry per distinct
// classname/key, sorted lexicographically; no per-key data is exposed to runtime callers.
bool AnalyzeEntityLump(std::string_view input,
                       EntityLumpAnalysis& analysis,
                       bool strict = true,
                       std::string* error = nullptr);

// R2 authors info_spawnpoint_flag / human / human_start / titan / titan_start origins on the floor (z within a unit of it). The R1 server drops
// such a spawnpoint to the floor but removes one whose origin is already inside solid, and the converted
// collision can put the floor a unit above the R2 origin (mp_lf_stacks: flag z 0.0006 against a floor at 1.03,
// so one of its two flags disappeared; 14 of its 40 human spawns with z -0.0016..-0.0025 were dropped the same way). This raises the z of every
// origin of those classes by `units`; the engine snaps the spawnpoint back down. Unlike RewriteEntityLump it is NOT idempotent:
// apply it once to the R2 source text. Text it cannot parse is returned unchanged. `raised`, when
// given, receives the number of origins changed.
std::string RaiseSpawnpointOrigins(std::string_view input, double units, uint64* raised = nullptr);

} // namespace r2port::entity_rewrite
