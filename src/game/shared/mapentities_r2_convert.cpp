#include "tier0/platform.h"
#include "mapentities_r2_convert.h"
#include "mapentities_r1_classes.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <cmath>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace r2port::entity_rewrite {
namespace {

constexpr std::array<SpawnModeRule, static_cast<size_t>(SpawnMode::Count)> kSpawnModeRules = {{
    {"CTF", "gamemode_ctf", false, false, false, true, true},
    {"AT", "gamemode_at", true, true, true, true, false},
    {"FFA", "gamemode_ffa", true, true, false, false, false},
    {"TDM", "gamemode_tdm", true, true, true, true, false},
    {"PH", "gamemode_tdm", true, true, false, false, false},
}};

struct Span {
    size_t begin = 0;
    size_t end = 0;
};

struct ModeTag {
    bool present = false;
    std::string_view value;
};

struct KeyRef {
    bool present = false;
    std::string_view value;
    Span span;
};

// The light_environment keys the R1 server keeps in one global per key (see CollectSunStateFix).
constexpr std::array<std::string_view, 3> kSunKeys = {"cloudoffset", "pitch", "angles"};

size_t SunKeyIndex(std::string_view key)
{
    for (size_t index = 0; index < kSunKeys.size(); ++index)
        if (key == kSunKeys[index])
            return index;
    return kSunKeys.size();
}

struct EntityView {
    size_t begin = 0;
    size_t end = 0;
    std::string_view classname;
    std::string_view targetname;
    std::string_view ropeMaterial;
    std::string_view editorClass;
    std::string_view scriptName;
    std::string_view effectName;
    Span classnameSpan;
    Span targetnameSpan;
    Span ropeMaterialSpan;
    Span teamNumberAliasKeySpan;
    Span effectNameSpan;
    std::array<ModeTag, 4> modeTags{};
    uint64 skyKeys = 0;
    uint64 fogKeys = 0;
    bool hasClassname = false;
    bool hasTargetname = false;
    bool hasRopeMaterial = false;
    bool hasTeamNum = false;
    bool hasTeamNumberAlias = false;
    bool duplicateTeamNum = false;
    bool duplicateTeamNumberAlias = false;
    size_t duplicateTeamNumOffset = 0;
    size_t duplicateTeamNumberAliasOffset = 0;
    bool hasEditorClass = false;
    bool hasScriptName = false;
    bool hasDefaultAnim = false;
    bool hasOrigin = false;
    bool hasEffectName = false;
    bool hasLinkGuid = false;
    bool hasCloudMask = false;
    bool isSpawner = false;
    int lightEnvironment = -1; // "lightEnvironmentIndex" "*<n>" of light_environment / light_environment_volume
    std::string_view linkGuid;
    std::array<KeyRef, 3> sunKeys{};
    std::string_view origin;
    Span originSpan;
};

enum class TokenKind {
    Quoted,
    Bare,
    Open,
    Close,
    End,
    Invalid
};

struct Token {
    TokenKind kind = TokenKind::End;
    Span whole;
    Span text;
};

struct ParseFailure {
    size_t offset = 0;
    const char* message = "invalid entity-lump syntax";
};

class Scanner {
public:
    explicit Scanner(std::string_view input)
        : m_input(input)
    {
    }

    bool Next(Token& token, ParseFailure& failure)
    {
        if (!SkipTrivia(failure))
            return false;
        if (m_position >= m_input.size()) {
            token = {};
            token.kind = TokenKind::End;
            token.whole = {m_position, m_position};
            token.text = token.whole;
            return true;
        }

        const size_t begin = m_position;
        const char ch = m_input[m_position];
        if (ch == '{' || ch == '}') {
            ++m_position;
            token.kind = ch == '{' ? TokenKind::Open : TokenKind::Close;
            token.whole = {begin, m_position};
            token.text = token.whole;
            return true;
        }

        if (ch == '"') {
            ++m_position;
            const size_t textBegin = m_position;
            while (m_position < m_input.size()) {
                const char current = m_input[m_position];
                if (current == '\0') {
                    failure = {m_position, "embedded null in quoted token"};
                    return false;
                }
                if (current == '"') {
                    token.kind = TokenKind::Quoted;
                    token.whole = {begin, m_position + 1};
                    token.text = {textBegin, m_position};
                    ++m_position;
                    return true;
                }
                if (current == '\\') {
                    if (m_position + 1 >= m_input.size()) {
                        failure = {begin, "unterminated escape in quoted token"};
                        return false;
                    }
                    m_position += 2;
                    continue;
                }
                ++m_position;
            }
            failure = {begin, "unterminated quoted token"};
            return false;
        }

        while (m_position < m_input.size()) {
            const char current = m_input[m_position];
            if (IsSpace(current) || current == '{' || current == '}' || StartsComment(m_position))
                break;
            ++m_position;
        }
        if (m_position == begin) {
            failure = {begin, "unexpected token"};
            return false;
        }
        token.kind = TokenKind::Bare;
        token.whole = {begin, m_position};
        token.text = token.whole;
        return true;
    }

private:
    static bool IsSpace(char ch)
    {
        return std::isspace(static_cast<unsigned char>(ch)) != 0;
    }

    bool StartsComment(size_t position) const
    {
        return position + 1 < m_input.size()
            && m_input[position] == '/'
            && (m_input[position + 1] == '/' || m_input[position + 1] == '*');
    }

    bool SkipTrivia(ParseFailure& failure)
    {
        for (;;) {
            while (m_position < m_input.size() && IsSpace(m_input[m_position]))
                ++m_position;

            if (m_position == 0 && m_input.size() >= 3
                && static_cast<unsigned char>(m_input[0]) == 0xEF
                && static_cast<unsigned char>(m_input[1]) == 0xBB
                && static_cast<unsigned char>(m_input[2]) == 0xBF) {
                m_position = 3;
                continue;
            }
            if (m_position < m_input.size() && m_input[m_position] == '\0') {
                for (size_t index = m_position + 1; index < m_input.size(); ++index) {
                    if (m_input[index] != '\0' && !IsSpace(m_input[index])) {
                        failure = {m_position, "embedded null byte"};
                        return false;
                    }
                }
                m_position = m_input.size();
                return true;
            }

            if (!StartsComment(m_position))
                return true;

            const size_t commentBegin = m_position;
            if (m_input[m_position + 1] == '/') {
                m_position += 2;
                while (m_position < m_input.size() && m_input[m_position] != '\n')
                    ++m_position;
                continue;
            }

            m_position += 2;
            while (m_position + 1 < m_input.size()
                && !(m_input[m_position] == '*' && m_input[m_position + 1] == '/'))
                ++m_position;
            if (m_position + 1 >= m_input.size()) {
                failure = {commentBegin, "unterminated block comment"};
                return false;
            }
            m_position += 2;
        }
    }

    std::string_view m_input;
    size_t m_position = 0;
};


bool StartsWith(std::string_view value, std::string_view prefix)
{
    return value.size() >= prefix.size() && value.substr(0, prefix.size()) == prefix;
}

size_t ModeTagIndex(std::string_view key)
{
    if (key == "gamemode_ctf")
        return 0;
    if (key == "gamemode_at")
        return 1;
    if (key == "gamemode_ffa")
        return 2;
    if (key == "gamemode_tdm")
        return 3;
    return 4;
}

bool IsActiveForMode(const EntityView& entity, const SpawnModeRule& rule)
{
    const size_t tagIndex = ModeTagIndex(rule.gameModeKey);
    if (tagIndex >= entity.modeTags.size())
        return true;
    const ModeTag& tag = entity.modeTags[tagIndex];
    return !tag.present || (!tag.value.empty() && tag.value != "0");
}

bool IsSpawnClass(std::string_view classname)
{
    return classname == "info_spawnpoint_human"
        || classname == "info_spawnpoint_human_start"
        || classname == "info_spawnpoint_titan"
        || classname == "info_spawnpoint_titan_start"
        || classname == "info_spawnpoint_flag";
}

void CountSpawnMode(const EntityView& entity,
                    const SpawnModeRule& rule,
                    SpawnModeCounts& counts)
{
    if (!IsActiveForMode(entity, rule))
        return;

    const std::string_view classname = entity.classname;
    bool counted = false;
    if (rule.countHuman && classname == "info_spawnpoint_human") {
        ++counts.human;
        counted = true;
    } else if (rule.countHumanStart && classname == "info_spawnpoint_human_start") {
        ++counts.humanStart;
        counted = true;
    } else if (rule.countTitan && classname == "info_spawnpoint_titan") {
        ++counts.titan;
        counted = true;
    } else if (rule.countTitanStart && classname == "info_spawnpoint_titan_start") {
        ++counts.titanStart;
        counted = true;
    } else if (rule.countFlag && classname == "info_spawnpoint_flag") {
        ++counts.flag;
        counted = true;
    }
    if (counted)
        ++counts.activeSpawnEntities;
}

template <typename PairCallback, typename EntityCallback>
bool ScanEntityLump(std::string_view input,
                    bool strict,
                    PairCallback&& onPair,
                    EntityCallback&& onEntity,
                    ParseFailure& failure)
{
    Scanner scanner(input);
    Token token;
    if (!scanner.Next(token, failure))
        return false;

    if (token.kind == TokenKind::Bare) {
        if (input.substr(token.text.begin, token.text.end - token.text.begin) != "ENTITIES01") {
            failure = {token.whole.begin, "unknown entity-lump header"};
            return false;
        }
        if (!scanner.Next(token, failure))
            return false;
    }

    while (token.kind != TokenKind::End) {
        if (token.kind != TokenKind::Open) {
            failure = {token.whole.begin, "expected entity opening brace"};
            return false;
        }

        EntityView entity;
        entity.begin = token.whole.begin;
        bool closed = false;
        for (;;) {
            Token key;
            if (!scanner.Next(key, failure))
                return false;
            if (key.kind == TokenKind::End) {
                failure = {entity.begin, "unterminated entity block"};
                return false;
            }
            if (key.kind == TokenKind::Close) {
                entity.end = key.whole.end;
                closed = true;
                break;
            }
            if (key.kind == TokenKind::Open) {
                failure = {key.whole.begin, "nested entity block"};
                return false;
            }
            if (strict && key.kind != TokenKind::Quoted) {
                failure = {key.whole.begin, "strict mode requires quoted key tokens"};
                return false;
            }

            Token value;
            if (!scanner.Next(value, failure))
                return false;
            if (value.kind == TokenKind::End || value.kind == TokenKind::Open || value.kind == TokenKind::Close) {
                failure = {key.whole.begin, "key has no scalar value"};
                return false;
            }
            if (strict && value.kind != TokenKind::Quoted) {
                failure = {value.whole.begin, "strict mode requires quoted value tokens"};
                return false;
            }

            const std::string_view keyText = input.substr(key.text.begin, key.text.end - key.text.begin);
            const std::string_view valueText = input.substr(value.text.begin, value.text.end - value.text.begin);
            onPair(entity, keyText, valueText);

            if (keyText == "classname") {
                if (strict && entity.hasClassname) {
                    failure = {key.whole.begin, "duplicate classname key"};
                    return false;
                }
                entity.hasClassname = true;
                entity.classname = valueText;
                entity.classnameSpan = value.text;
            } else if (keyText == "targetname") {
                if (strict && entity.hasTargetname) {
                    failure = {key.whole.begin, "duplicate targetname key"};
                    return false;
                }
                entity.hasTargetname = true;
                entity.targetname = valueText;
                entity.targetnameSpan = value.text;
            } else if (keyText == "RopeMaterial") {
                if (strict && entity.hasRopeMaterial) {
                    failure = {key.whole.begin, "duplicate RopeMaterial key"};
                    return false;
                }
                entity.hasRopeMaterial = true;
                entity.ropeMaterial = valueText;
                entity.ropeMaterialSpan = value.text;
            } else if (keyText == "TeamNum") {
                if (entity.hasTeamNum && !entity.duplicateTeamNum)
                    entity.duplicateTeamNumOffset = key.whole.begin;
                entity.duplicateTeamNum = entity.duplicateTeamNum || entity.hasTeamNum;
                entity.hasTeamNum = true;
            } else if (keyText == "teamnumber") {
                if (entity.hasTeamNumberAlias && !entity.duplicateTeamNumberAlias)
                    entity.duplicateTeamNumberAliasOffset = key.whole.begin;
                entity.duplicateTeamNumberAlias = entity.duplicateTeamNumberAlias || entity.hasTeamNumberAlias;
                if (!entity.hasTeamNumberAlias)
                    entity.teamNumberAliasKeySpan = key.text;
                entity.hasTeamNumberAlias = true;
            } else if (keyText == "origin") {
                entity.hasOrigin = true;
                entity.origin = valueText;
                entity.originSpan = value.text;
            } else if (keyText == "editorclass") {
                entity.hasEditorClass = true;
                entity.editorClass = valueText;
            } else if (keyText == "script_name") {
                entity.hasScriptName = true;
                entity.scriptName = valueText;
            } else if (keyText == "link_guid") {
                entity.hasLinkGuid = true;
                entity.linkGuid = valueText;
            } else if (keyText == "DefaultAnim" || keyText == "defaultanim") {
                entity.hasDefaultAnim = true;
            } else if (keyText == "effect_name") {
                entity.hasEffectName = true;
                entity.effectName = valueText;
                entity.effectNameSpan = value.text;
            } else if (keyText == "cloudmask") {
                entity.hasCloudMask = true;
            } else if (keyText == "spawner") {
                entity.isSpawner = valueText == "1";
            } else if (keyText == "lightEnvironmentIndex") {
                if (valueText.size() > 1 && valueText.front() == '*' && valueText.size() <= 4
                    && std::all_of(valueText.begin() + 1, valueText.end(), [](char c) { return c >= '0' && c <= '9'; })) {
                    int index = 0;
                    for (size_t at = 1; at < valueText.size(); ++at)
                        index = index * 10 + (valueText[at] - '0');
                    entity.lightEnvironment = index;
                }
            } else if (SunKeyIndex(keyText) < kSunKeys.size()) {
                entity.sunKeys[SunKeyIndex(keyText)] = {true, valueText, value.text};
            } else {
                const size_t modeIndex = ModeTagIndex(keyText);
                if (modeIndex < entity.modeTags.size()) {
                    entity.modeTags[modeIndex].present = true;
                    entity.modeTags[modeIndex].value = valueText;
                }
            }

            if (StartsWith(keyText, "sky"))
                ++entity.skyKeys;
            if (StartsWith(keyText, "fog"))
                ++entity.fogKeys;
        }

        if (!closed)
            return false;
        if (strict && !entity.hasClassname) {
            failure = {entity.begin, "entity has no classname key"};
            return false;
        }
        if (strict && entity.classname == "info_spawnpoint_flag") {
            if (entity.duplicateTeamNum) {
                failure = {entity.duplicateTeamNumOffset, "duplicate TeamNum key"};
                return false;
            }
            if (entity.duplicateTeamNumberAlias) {
                failure = {entity.duplicateTeamNumberAliasOffset, "duplicate teamnumber key"};
                return false;
            }
        }
        onEntity(entity);

        if (!scanner.Next(token, failure))
            return false;
    }
    return true;
}

std::string ErrorMessage(size_t offset, const char* message)
{
    return "entity lump parse error at byte " + std::to_string(offset) + ": " + message;
}

void AppendRange(std::string& output, std::string_view input, size_t begin, size_t end)
{
    if (end > begin)
        output.append(input.data() + begin, end - begin);
}

struct ValuePatch {
    Span span;
    std::string_view replacement;
};

void SortPatches(std::array<ValuePatch, 6>& patches, size_t count)
{
    for (size_t i = 1; i < count; ++i) {
        ValuePatch value = patches[i];
        size_t j = i;
        while (j > 0 && patches[j - 1].span.begin > value.span.begin) {
            patches[j] = patches[j - 1];
            --j;
        }
        patches[j] = value;
    }
}

bool IsEdenSpaceNode(const EntityView& entity, std::string_view mapName)
{
    return mapName == "mp_eden"
        && entity.classname == "info_target"
        && entity.hasTargetname
        && entity.targetname == "spacenode";
}

// R2 level scripts start animations on named props through server script (mp_complex3.nut: thread PlayAnim( rings_pristine,
// "animated_slow" ) on the timeshift ring gyroscope). R1 never runs those scripts, so the same sequence is requested as the
// entity's own DefaultAnim, which R1 plays and loops on spawn. The converted model keeps the real R2 sequence of that name.
struct KeyInsertRule {
    std::string_view map;
    std::string_view classname;   // "prop_dynamic" also matches prop_dynamic_lightweight
    std::string_view scriptName;
    std::string_view key;
    std::string_view value;
};

constexpr std::array<KeyInsertRule, 1> kKeyInsertRules = {{
    {"mp_complex3", "prop_dynamic", "rings_pristine", "DefaultAnim", "animated_slow"},
}};

const KeyInsertRule* FindKeyInsertRule(const EntityView& entity, std::string_view mapName)
{
    if (!entity.hasScriptName)
        return nullptr;
    for (const KeyInsertRule& rule : kKeyInsertRules) {
        if (rule.map != mapName || entity.scriptName != rule.scriptName)
            continue;
        if (entity.classname == rule.classname
            || (rule.classname == "prop_dynamic" && entity.classname == "prop_dynamic_lightweight"))
            return &rule;
    }
    return nullptr;
}

// R2 spins props with script_mover_lightweight rotators: the mover rotates forever about its local X axis at
// rotate_forever_speed degrees per second and drags the props named by its link_to_guid_N keys (their link_guid).
// R1 has no such entity (the mover record is dropped), so each linked prop gets DefaultAnim naming a looping
// rotation sequence that modelconv adds to the converted model (r2spin_<p|n><x|y|z>_<speed>, axis in model space).
// The label is built here and in modelconv's table from the same data; a mover whose axis is not a principal model
// axis, or whose speed is not positive, is ignored.
struct Vec3d {
    double x = 0, y = 0, z = 0;
};

bool ParseVec3(std::string_view text, Vec3d& out)
{
    const std::string copy(text);
    const char* cursor = copy.c_str();
    double values[3];
    for (double& value : values) {
        char* next = nullptr;
        value = std::strtod(cursor, &next);
        if (next == cursor)
            return false;
        cursor = next;
    }
    out = {values[0], values[1], values[2]};
    return true;
}

// Source AngleMatrix columns: forward (x), left (y), up (z); angles are pitch, yaw, roll in degrees.
void AngleAxes(const Vec3d& angles, Vec3d axes[3])
{
    constexpr double kDegToRad = 3.14159265358979323846 / 180.0;
    const double sp = std::sin(angles.x * kDegToRad), cp = std::cos(angles.x * kDegToRad);
    const double sy = std::sin(angles.y * kDegToRad), cy = std::cos(angles.y * kDegToRad);
    const double sr = std::sin(angles.z * kDegToRad), cr = std::cos(angles.z * kDegToRad);
    axes[0] = {cp * cy, cp * sy, -sp};
    axes[1] = {sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, sr * cp};
    axes[2] = {cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp};
}

double Dot(const Vec3d& a, const Vec3d& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

std::string SpinSequenceName(const Vec3d& moverAngles, const Vec3d& propAngles, double speed)
{
    if (!(speed > 0.0))
        return {};
    Vec3d moverAxes[3], propAxes[3];
    AngleAxes(moverAngles, moverAxes);
    AngleAxes(propAngles, propAxes);
    const double local[3] = {Dot(moverAxes[0], propAxes[0]), Dot(moverAxes[0], propAxes[1]), Dot(moverAxes[0], propAxes[2])};
    int principal = -1;
    for (int k = 0; k < 3; ++k)
        if (std::fabs(std::fabs(local[k]) - 1.0) < 1e-3)
            principal = k;
    if (principal < 0)
        return {};
    char speedText[32];
    std::snprintf(speedText, sizeof(speedText), "%g", speed);
    std::string label = "r2spin_";
    label += local[principal] > 0.0 ? 'p' : 'n';
    label += "xyz"[principal];
    label += '_';
    for (const char* c = speedText; *c; ++c)
        label += *c == '.' ? 'p' : *c;
    return label;
}

// link_guid -> rotation sequence label for every prop linked to a rotator in this lump (the movers may come before or
// after their props).
std::map<std::string, std::string> CollectSpinSequences(std::string_view input)
{
    struct Pending {
        std::string guid;
        std::string angles;
        std::string speed;
        std::vector<std::string> targets;
    } pending;
    struct Mover {
        Vec3d angles;
        double speed = 0;
        std::vector<std::string> targets;
    };
    std::map<std::string, Vec3d> propAngles;
    std::vector<Mover> movers;
    size_t pendingBegin = static_cast<size_t>(-1);
    ParseFailure failure;
    ScanEntityLump(
        input,
        false,
        [&](const EntityView& entity, std::string_view key, std::string_view value) {
            if (entity.begin != pendingBegin) {
                pending = {};
                pendingBegin = entity.begin;
            }
            if (key == "link_guid")
                pending.guid = value;
            else if (key == "angles")
                pending.angles = value;
            else if (key == "rotate_forever_speed")
                pending.speed = value;
            else if (StartsWith(key, "link_to_guid_"))
                pending.targets.emplace_back(value);
        },
        [&](const EntityView& entity) {
            if (entity.begin != pendingBegin)
                pending = {};
            pendingBegin = static_cast<size_t>(-1);
            Vec3d angles;
            const bool hasAngles = !pending.angles.empty() && ParseVec3(pending.angles, angles);
            if (entity.classname == "script_mover_lightweight") {
                if (!pending.speed.empty() && !pending.targets.empty()) {
                    Mover mover;
                    mover.angles = hasAngles ? angles : Vec3d{};
                    mover.speed = std::atof(pending.speed.c_str());
                    mover.targets = pending.targets;
                    movers.push_back(std::move(mover));
                }
            } else if (!pending.guid.empty()) {
                propAngles[pending.guid] = hasAngles ? angles : Vec3d{};
            }
            pending = {};
        },
        failure);
    std::map<std::string, std::string> result;
    for (const Mover& mover : movers) {
        for (const std::string& target : mover.targets) {
            const auto prop = propAngles.find(target);
            if (prop == propAngles.end())
                continue;
            std::string label = SpinSequenceName(mover.angles, prop->second, mover.speed);
            if (!label.empty())
                result[target] = std::move(label);
        }
    }
    return result;
}

// The R1 server parses every light_environment through CEnvLight::KeyValue (sub_180172FC0), which copies a key into one
// global per key the moment it is read and never resets between blocks: cloudmask into the cloud mask name, cloudoffset
// into the 4 floats m_cloudOffset (x y z) and m_cloudScale (w) of the networked CascadeLight, pitch into the sun
// elevation; CEnvLight::Spawn (sub_1801731F0) takes the sun yaw from the entity's angles. The cascade sun direction, the
// cloud mask projection and the cloud offset/scale are therefore the last values seen over all light_environment blocks.
// R2 lists a dummy skybox light_environment (cloudoffset "0 0 0 0", angles 51.4284 122.548 1.30448, no cloudmask) next to
// the real one. On the maps where the dummy comes AFTER the real block (mp_black_water_canal) R1 kept the real cloud mask
// but got offset 0 and scale 0 (vertical streaks on walls, a tiny repeating pattern on flat props; both vanish with
// mat_cloudmask 0) and the dummy sun direction (cloud shadows projected the wrong way, cascades cast from the wrong side).
// Each key gets one owner block, and every light_environment after the owner that sets the key itself gets the owner's
// value, so the state R1 ends with is the owner's:
//   pitch, angles: the default environment, the one no light_environment_volume names (the environment the converter
//     keeps the sun of, bspdown rule 20a / rtech/bsp/bsp_entity_lighting.cpp), so the cascades are cast along the sun that lights
//     the map. Without exactly one such block: the last block with a cloudmask.
//   cloudoffset: the last block with a cloudmask (the projection belongs to the mask R1 ends with); without a cloudmask,
//     the default environment.
// mp_coliseum / mp_coliseum_column list the default block first and the dummy last with no cloudmask anywhere: before
// the default owner R1 cast the cascades along the dummy's steep sun while the converted map was shaded by the default
// environment's low sun, and the arena got no sun at all (docs/R2_LIGHTING.md). On the other multiplayer maps both rules
// name the same block or the default block is last.
struct SunStateFix {
    std::array<std::string_view, 3> values{};
    std::array<bool, 3> has{};
    std::array<std::vector<size_t>, 3> targets; // per key: entity.begin of every light_environment to replace it in

    bool Replaces(const EntityView& entity, size_t key) const
    {
        return has[key] && entity.sunKeys[key].present && entity.sunKeys[key].value != values[key]
            && std::find(targets[key].begin(), targets[key].end(), entity.begin) != targets[key].end();
    }
};

SunStateFix CollectSunStateFix(std::string_view input)
{
    struct Block {
        size_t begin;
        bool hasMask;
        int environment;
        std::array<KeyRef, 3> keys;
    };
    std::vector<Block> blocks;
    std::vector<int> volumeEnvironments;
    ParseFailure failure;
    ScanEntityLump(
        input,
        false,
        [](const EntityView&, std::string_view, std::string_view) {},
        [&](const EntityView& entity) {
            if (entity.classname == "light_environment")
                blocks.push_back({entity.begin, entity.hasCloudMask, entity.lightEnvironment, entity.sunKeys});
            else if (entity.classname == "light_environment_volume" && entity.lightEnvironment >= 0)
                volumeEnvironments.push_back(entity.lightEnvironment);
        },
        failure);

    const size_t none = blocks.size();
    size_t maskOwner = none, defaultOwner = none, defaults = 0;
    for (size_t index = 0; index < blocks.size(); ++index) {
        if (blocks[index].hasMask)
            maskOwner = index;
        if (blocks[index].environment >= 0
            && std::find(volumeEnvironments.begin(), volumeEnvironments.end(), blocks[index].environment) == volumeEnvironments.end()) {
            defaultOwner = index;
            ++defaults;
        }
    }
    if (defaults != 1)
        defaultOwner = none;

    SunStateFix fix;
    for (size_t key = 0; key < kSunKeys.size(); ++key) {
        const bool cloudKey = kSunKeys[key] == "cloudoffset";
        const size_t first = cloudKey ? maskOwner : defaultOwner;
        const size_t owner = first != none ? first : (cloudKey ? defaultOwner : maskOwner);
        if (owner == none || !blocks[owner].keys[key].present)
            continue;
        fix.has[key] = true;
        fix.values[key] = blocks[owner].keys[key].value;
        for (size_t index = owner + 1; index < blocks.size(); ++index)
            if (blocks[index].keys[key].present && blocks[index].keys[key].value != fix.values[key])
                fix.targets[key].push_back(blocks[index].begin);
    }
    return fix;
}

void AnalyzeFeatures(const EntityView& entity, MapFeatures& features)
{
    const std::string_view classname = entity.classname;
    if (classname == "worldspawn") {
        ++features.worldspawn;
        features.worldspawnSkyKeys += entity.skyKeys;
        features.worldspawnFogKeys += entity.fogKeys;
    } else if (classname == "env_fog_controller") {
        ++features.fogControllers;
    } else if (classname == "light_environment") {
        ++features.lightEnvironments;
    } else if (classname == "light_environment_volume") {
        ++features.lightEnvironmentVolumes;
    } else if (classname == "sky_camera") {
        ++features.skyCameras;
    } else if (classname == "info_player_start") {
        ++features.infoPlayerStarts;
    } else if (classname == "info_hardpoint") {
        ++features.infoHardpoints;
    } else if (classname == "assault_assaultpoint") {
        ++features.assaultPoints;
    }
    if (classname == "trigger_multiple" && entity.hasEditorClass
        && entity.editorClass == "trigger_mp_spawn_zone")
        ++features.spawnZones;
    if (StartsWith(classname, "trigger_"))
        ++features.triggerEntities;

    if (entity.hasScriptName) {
        if (entity.scriptName == "menu_camera_target")
            ++features.menuCameraTargets;
        else if (entity.scriptName == "menu_scene_ref")
            ++features.menuSceneRefs;
    }
    if (!entity.hasTargetname)
        return;
    if (StartsWith(entity.targetname, "spec_cam"))
        ++features.introCameraTargets;
    if (entity.targetname == "spacenode" || entity.targetname == "intro_SpaceNode")
        ++features.spaceNodeTargets;
    if (StartsWith(entity.targetname, "escape_node"))
        ++features.evacuationNodeTargets;
    if (entity.targetname == "skybox_cam_intro")
        ++features.skyboxIntroCameras;
    else if (entity.targetname == "skybox_cam_level")
        ++features.skyboxLevelCameras;
    else if (entity.targetname == "skybox_cam_day")
        ++features.skyboxDayCameras;
}

void CountSpawnModes(const EntityView& entity,
                     std::array<SpawnModeCounts, static_cast<size_t>(SpawnMode::Count)>& counts)
{
    if (!IsSpawnClass(entity.classname))
        return;
    for (size_t index = 0; index < kSpawnModeRules.size(); ++index)
        CountSpawnMode(entity, kSpawnModeRules[index], counts[index]);
}

// R2 script_ref entities carry keys such as "NPC_Titan" (editor class info_pve_guard_spawn / info_atcoop_*). The R1
// engine pools key strings case-insensitively, so the first spelling wins and every later npc_titan/npc_spectre reports
// GetClassname() == "NPC_Titan": level.SpawnActions["npc_titan"] (case-sensitive) misses, titans get no soul and no spawn
// callbacks. R1 never reads these keys, so they are lowered in place (same length) in the entity text just appended
// to `output` starting at `entityBegin`.
bool IsNpcKey(std::string_view key)
{
    if (key.size() <= 4 || key.compare(0, 4, "NPC_") != 0)
        return false;
    for (size_t index = 4; index < key.size(); ++index) {
        const unsigned char ch = static_cast<unsigned char>(key[index]);
        if (!(std::isalnum(ch) || ch == '_'))
            return false;
    }
    return true;
}

uint64 LowerNpcKeys(std::string& output, size_t entityBegin)
{
    const std::string_view text(output.data() + entityBegin, output.size() - entityBegin);
    if (text.find("\"NPC_") == std::string_view::npos)
        return 0;

    uint64 lowered = 0;
    Scanner scanner(text);
    Token token;
    ParseFailure failure;
    if (!scanner.Next(token, failure) || token.kind != TokenKind::Open)
        return 0;
    for (;;) {
        if (!scanner.Next(token, failure) || token.kind != TokenKind::Quoted)
            return lowered;
        const Span key = token.text;
        if (!scanner.Next(token, failure) || (token.kind != TokenKind::Quoted && token.kind != TokenKind::Bare))
            return lowered;
        if (!IsNpcKey(text.substr(key.begin, key.end - key.begin)))
            continue;
        for (size_t index = key.begin; index < key.end; ++index)
            output[entityBegin + index] = static_cast<char>(std::tolower(static_cast<unsigned char>(output[entityBegin + index])));
        ++lowered;
    }
}

} // namespace

Error::Error(size_t offset, const std::string& message)
    : std::runtime_error(message)
    , m_offset(offset)
{
}

size_t Error::offset() const noexcept
{
    return m_offset;
}

const SpawnModeRule& GetSpawnModeRule(SpawnMode mode) noexcept
{
    const size_t index = static_cast<size_t>(mode);
    return kSpawnModeRules[index < kSpawnModeRules.size() ? index : 0];
}

bool EndsWithIgnoreCase(std::string_view text, std::string_view suffix)
{
    if (text.size() < suffix.size())
        return false;
    const size_t offset = text.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(text[offset + i]))
            != std::tolower(static_cast<unsigned char>(suffix[i])))
            return false;
    }
    return true;
}

// Campaign maps place script-swapped LOD / alternate-state func_brush copies at the exact
// same world coordinates as their active geometry (e.g. sp_s2s GEO_CHUNK_*_FAKE /
// DRACONIS_CHUNK_LOWDEF / GIBRALTAR_CHUNK_INTERIOR / bridgeBackShield overlapping the real
// ship chunks, sp_beacon PipeCollisionConnected / SatDishHatch, sp_hub_timeshift and
// sp_timeshift_spoke02 init-hidden blockers). Maps with ported SP campaign scripts
// (sp_crashsite, sp_training) manage their own alternate-state brushes dynamically on
// EntitiesDidLoad().
bool IsHiddenOrProxyCampaignBrush(const EntityView& entity, std::string_view mapName)
{
    if (mapName.size() < 3 || mapName.compare(0, 3, "sp_") != 0)
        return false;
    if (entity.classname != "func_brush" || !entity.hasScriptName)
        return false;
    const std::string_view name = entity.scriptName;
    if (EndsWithIgnoreCase(name, "_fake") || EndsWithIgnoreCase(name, "_lowdef"))
        return true;
    if (mapName == "sp_beacon"
        && (name == "PipeCollisionConnected" || name == "SatDishHatch"))
        return true;
    if (mapName == "sp_s2s"
        && (name == "GIBRALTAR_CHUNK_INTERIOR" || name == "bridgeBackShield"))
        return true;
    if (mapName == "sp_hub_timeshift"
        && (name == "blocker_fan_start" || name == "blocker_fan_intro"
            || name == "blocker_overgrown_start_vista"
            || name == "blockers_startlab_backtrack"
            || name == "blockers_lecture_backtrack"
            || name == "seat_blocker_overgrown_lecturehall"))
        return true;
    if (mapName == "sp_timeshift_spoke02"
        && (name == "human_bridge_overgrown"
            || name == "elevator_doors_upper_overgrown"
            || name == "blocker_fandrop_pristine"
            || name == "blocker_fandrop_overgrown"))
        return true;
    return false;
}

std::string RewriteEntityLump(std::string_view input,
                              const RewriteOptions& options,
                              RewriteReport* report)
{
    RewriteReport localReport;
    RewriteReport& result = report ? *report : localReport;
    result = {};

    std::string output;
    output.reserve(input.size());
    size_t appendCursor = 0;
    ParseFailure failure;
    const std::map<std::string, std::string> spinSequences = CollectSpinSequences(input);
    std::map<std::string, uint64> unsupportedClasses;
    const SunStateFix sunStateFix = CollectSunStateFix(input);
    uint64 unnamedSpParticlesKept = 0;
    uint64 unnamedSpAmbientsKept = 0;
    constexpr uint64 kMaxUnnamedSpParticles = 200;
    constexpr uint64 kMaxUnnamedSpAmbients = 120;

    const bool parsed = ScanEntityLump(
        input,
        options.strict,
        [](const EntityView&, std::string_view, std::string_view) {},
        [&](const EntityView& entity) {
            ++result.entitiesIn;
            CountSpawnModes(entity, result.spawnModes);

            const bool isSpMap = options.mapName.size() >= 3 && options.mapName.compare(0, 3, "sp_") == 0;
            const bool isReferenced = entity.hasScriptName || entity.hasTargetname || entity.hasLinkGuid;
            const bool preserveSpSpawner = isSpMap && entity.isSpawner && (entity.hasScriptName || entity.hasTargetname);
            const bool dropScriptMover = entity.classname == "script_mover_lightweight";
            const bool dropLightVolume = entity.classname == "light_environment_volume";
            // Placed (non-spawner) campaign NPCs on sp_ maps exist for campaign scripts;
            // keep dropping them so unscripted SP maps never trigger GAMEOVER_ALLY, while
            // named spawner="1" entities on sp_ maps are preserved below as inert info_target
            // markers carrying "r2_spawner_class" for the ported SP scripts to spawn on demand.
            const bool dropCampaignNpc = isSpMap && !entity.isSpawner && entity.classname.substr(0, 4) == "npc_";
            const bool dropProxyBrush = IsHiddenOrProxyCampaignBrush(entity, options.mapName);
            // Large TF2 campaign maps (e.g. sp_sewers1: 1,563 info_particle_system + 1,204
            // ambient_generic) exceed Titanfall 1's 2,048 networked edict cap (ED_Alloc: no
            // free edicts). Keep all script/target-named FX/audio emitters and cap excess
            // unnamed decorative emitters so SP maps load with ample headroom for Titans/NPCs.
            bool dropSpEdictOverflow = false;
            if (isSpMap && !isReferenced) {
                if (entity.classname == "info_particle_system") {
                    if (unnamedSpParticlesKept >= kMaxUnnamedSpParticles)
                        dropSpEdictOverflow = true;
                    else
                        ++unnamedSpParticlesKept;
                } else if (entity.classname == "ambient_generic") {
                    if (unnamedSpAmbientsKept >= kMaxUnnamedSpAmbients)
                        dropSpEdictOverflow = true;
                    else
                        ++unnamedSpAmbientsKept;
                } else if (entity.classname == "info_target") {
                    dropSpEdictOverflow = true;
                }
            }
            if (dropScriptMover || dropLightVolume || (entity.isSpawner && !preserveSpSpawner) || dropCampaignNpc || dropProxyBrush || dropSpEdictOverflow) {
                AppendRange(output, input, appendCursor, entity.begin);
                appendCursor = entity.end;
                if (dropScriptMover)
                    ++result.droppedScriptMoverLightweight;
                else if (dropLightVolume)
                    ++result.droppedLightEnvironmentVolume;
                else if (entity.isSpawner || dropCampaignNpc)
                    ++result.droppedSpawners;
                return;
            }

            std::array<ValuePatch, 6> patches{};
            std::string renamedEffect;
            std::string insertedKey;
            std::string spawnerClassKey;
            size_t patchCount = 0;
            AppendRange(output, input, appendCursor, entity.begin);
            const size_t entityOutputBegin = output.size();

            if (preserveSpSpawner) {
                const bool crlf = entity.end >= 3 && input[entity.end - 2] == '\n' && input[entity.end - 3] == '\r';
                patches[patchCount++] = {entity.classnameSpan, "info_target"};
                spawnerClassKey.assign("\"r2_spawner_class\" \"").append(entity.classname).append("\"");
                spawnerClassKey.append(crlf ? "\r\n" : "\n");
                patches[patchCount++] = {{entity.end - 1, entity.end - 1}, spawnerClassKey};
                ++result.renamedClassnames;
                ++result.insertedKeys;
            } else if (entity.classname == "prop_dynamic_lightweight") {
                patches[patchCount++] = {entity.classnameSpan, "prop_dynamic"};
                ++result.renamedClassnames;
            }
            // Campaign maps have one info_player_start and no multiplayer spawn points; the R1 game mode finds no spawn and the
            // player never spawns. It becomes the map's one human spawn point.
            if (entity.classname == "info_player_start" && options.mapName.substr(0, 3) == "sp_") {
                patches[patchCount++] = {entity.classnameSpan, "info_spawnpoint_human"};
                ++result.renamedClassnames;
            }
            if (entity.classname == "light_environment") {
                for (size_t key = 0; key < kSunKeys.size(); ++key) {
                    if (sunStateFix.Replaces(entity, key)) {
                        patches[patchCount++] = {entity.sunKeys[key].span, sunStateFix.values[key]};
                        ++result.rewrittenValues;
                    }
                }
            }
            if (entity.classname == "move_rope"
                && entity.hasRopeMaterial
                && entity.ropeMaterial == "cable/zipline.vmt")
                ++result.preservedZiplineMaterials;
            if (IsEdenSpaceNode(entity, options.mapName)) {
                patches[patchCount++] = {entity.targetnameSpan, "intro_SpaceNode"};
                ++result.rewrittenValues;
                ++result.renamedEdenSpaceNodes;
            }
            // Stock R1 flag-spawn entities use TeamNum; preserve it when present.
            if (entity.classname == "info_spawnpoint_flag"
                && !entity.hasTeamNum
                && entity.hasTeamNumberAlias
                && !entity.duplicateTeamNumberAlias) {
                patches[patchCount++] = {entity.teamNumberAliasKeySpan, "TeamNum"};
                ++result.renamedCtfTeamKeys;
            }
            if (options.effectNameMapper
                && entity.hasEffectName
                && (entity.classname == "info_particle_system"
                    || entity.classname == "prop_dynamic"
                    || entity.classname == "prop_dynamic_lightweight")
                && options.effectNameMapper(entity.effectName, renamedEffect)) {
                patches[patchCount++] = {entity.effectNameSpan, renamedEffect};
                ++result.renamedEffectNames;
            }
            if (const KeyInsertRule* insertRule = FindKeyInsertRule(entity, options.mapName);
                insertRule && !(insertRule->key == "DefaultAnim" && entity.hasDefaultAnim)) {
                // The record ends with its closing brace; the new key line goes in front of it and copies the line ending.
                const bool crlf = entity.end >= 3 && input[entity.end - 2] == '\n' && input[entity.end - 3] == '\r';
                insertedKey.assign("\"").append(insertRule->key).append("\" \"").append(insertRule->value).append("\"");
                insertedKey.append(crlf ? "\r\n" : "\n");
                patches[patchCount++] = {{entity.end - 1, entity.end - 1}, insertedKey};
                ++result.insertedKeys;
            } else if (entity.hasLinkGuid && !entity.hasDefaultAnim
                       && (entity.classname == "prop_dynamic" || entity.classname == "prop_dynamic_lightweight")) {
                const auto spin = spinSequences.find(std::string(entity.linkGuid));
                if (spin != spinSequences.end()) {
                    const bool crlf = entity.end >= 3 && input[entity.end - 2] == '\n' && input[entity.end - 3] == '\r';
                    insertedKey.assign("\"DefaultAnim\" \"").append(spin->second).append("\"").append(crlf ? "\r\n" : "\n");
                    patches[patchCount++] = {{entity.end - 1, entity.end - 1}, insertedKey};
                    ++result.insertedKeys;
                }
            }
            SortPatches(patches, patchCount);

            size_t patchCursor = entity.begin;
            for (size_t index = 0; index < patchCount; ++index) {
                const ValuePatch& patch = patches[index];
                AppendRange(output, input, patchCursor, patch.span.begin);
                output.append(patch.replacement.data(), patch.replacement.size());
                patchCursor = patch.span.end;
            }
            AppendRange(output, input, patchCursor, entity.end);
            appendCursor = entity.end;
            result.loweredNpcKeys += LowerNpcKeys(output, entityOutputBegin);
            ++result.entitiesOut;
            // Campaign maps carry no info_intermission either; the R1 game mode puts a connecting player at one before it spawns
            // and asserts when there is none ("cannot index null with 'GetOrigin'" in SetPlayerToDefaultViewPoint). The player start
            // is as good a camera as any: the player is spawned within the same frame.
            if (entity.classname == "info_player_start" && options.mapName.substr(0, 3) == "sp_" && entity.hasOrigin) {
                const bool crlf = entity.end >= 3 && input[entity.end - 2] == '\n' && input[entity.end - 3] == '\r';
                const char* newline = crlf ? "\r\n" : "\n";
                output.append(newline).append("{").append(newline);
                output.append("\"classname\" \"info_intermission\"").append(newline);
                output.append("\"origin\" \"").append(entity.origin).append("\"").append(newline);
                output.append("}");
                ++result.addedViewPoints;
            }
            {
                const std::string_view outClass = entity.classname == "prop_dynamic_lightweight" ? std::string_view("prop_dynamic") : entity.classname;
                if (!outClass.empty() && !IsR1EntityClass(outClass))
                    ++unsupportedClasses[std::string(outClass)];
            }
        },
        failure);

    if (!parsed) {
        result = {};
        result.unknownConstructs = 1;
        if (options.strict)
            throw Error(failure.offset, ErrorMessage(failure.offset, failure.message));
        return std::string(input);
    }

    AppendRange(output, input, appendCursor, input.size());
    for (const auto& entry : unsupportedClasses)
        result.unsupportedClasses.push_back({ entry.first, entry.second });
    return output;
}

bool ValidateEntityLump(std::string_view input, bool strict, std::string* error)
{
    ParseFailure failure;
    const bool valid = ScanEntityLump(
        input,
        strict,
        [](const EntityView&, std::string_view, std::string_view) {},
        [](const EntityView&) {},
        failure);
    if (!valid && error)
        *error = ErrorMessage(failure.offset, failure.message);
    else if (valid && error)
        error->clear();
    return valid;
}

bool AnalyzeEntityLump(std::string_view input,
                       EntityLumpAnalysis& analysis,
                       bool strict,
                       std::string* error)
{
    analysis = {};
    std::map<std::string, uint64> classnames;
    std::map<std::string, uint64> keys;
    ParseFailure failure;

    const bool valid = ScanEntityLump(
        input,
        strict,
        [&](const EntityView&, std::string_view key, std::string_view) {
            ++analysis.keyValuePairs;
            ++keys[std::string(key)];
        },
        [&](const EntityView& entity) {
            ++analysis.entities;
            if (entity.hasClassname)
                ++classnames[std::string(entity.classname)];
            AnalyzeFeatures(entity, analysis.features);
            CountSpawnModes(entity, analysis.spawnModes);
        },
        failure);

    if (!valid) {
        analysis = {};
        if (error)
            *error = ErrorMessage(failure.offset, failure.message);
        return false;
    }

    analysis.classnames.reserve(classnames.size());
    for (const auto& entry : classnames)
        analysis.classnames.push_back({entry.first, entry.second});
    analysis.keys.reserve(keys.size());
    for (const auto& entry : keys)
        analysis.keys.push_back({entry.first, entry.second});
    if (error)
        error->clear();
    return true;
}

// R2 authors spawnpoints on the floor (z 0 or slightly below it, e.g. mp_lf_stacks -0.0016 against a converted floor of 1.03). The R1 server drops a
// spawnpoint to the floor itself but removes one that starts inside solid, so these classes are lifted (see RaiseSpawnpointOrigins).
static bool IsRaisedSpawnpointClass(std::string_view classname)
{
    return classname == "info_spawnpoint_flag" || classname == "info_spawnpoint_human" || classname == "info_spawnpoint_human_start" ||
           classname == "info_spawnpoint_titan" || classname == "info_spawnpoint_titan_start";
}

std::string RaiseSpawnpointOrigins(std::string_view input, double units, uint64* raised)
{
    if (raised)
        *raised = 0;

    struct Replacement {
        Span span;
        std::string text;
    };
    std::vector<Replacement> replacements;
    ParseFailure failure;
    const bool parsed = ScanEntityLump(
        input,
        false,
        [](const EntityView&, std::string_view, std::string_view) {},
        [&](const EntityView& entity) {
            if (!IsRaisedSpawnpointClass(entity.classname) || !entity.hasOrigin)
                return;
            // "x y z": keep the x and y text as written, only z changes.
            const std::string origin(entity.origin);
            size_t tokenBegin[3]{};
            size_t tokenEnd[3]{};
            size_t position = 0;
            for (int token = 0; token < 3; ++token) {
                while (position < origin.size() && std::isspace(static_cast<unsigned char>(origin[position])))
                    ++position;
                if (position >= origin.size())
                    return;
                tokenBegin[token] = position;
                while (position < origin.size() && !std::isspace(static_cast<unsigned char>(origin[position])))
                    ++position;
                tokenEnd[token] = position;
            }
            while (position < origin.size() && std::isspace(static_cast<unsigned char>(origin[position])))
                ++position;
            if (position != origin.size())
                return;

            const std::string z = origin.substr(tokenBegin[2], tokenEnd[2] - tokenBegin[2]);
            char* parsedEnd = nullptr;
            const double value = std::strtod(z.c_str(), &parsedEnd);
            if (parsedEnd != z.c_str() + z.size())
                return;
            char formatted[64]{};
            std::snprintf(formatted, sizeof(formatted), "%.9g", value + units);
            replacements.push_back({entity.originSpan,
                origin.substr(0, tokenBegin[2]) + formatted});
        },
        failure);
    if (!parsed || replacements.empty())
        return std::string(input);

    std::string output;
    output.reserve(input.size() + replacements.size() * 8);
    size_t cursor = 0;
    for (const Replacement& replacement : replacements) {
        AppendRange(output, input, cursor, replacement.span.begin);
        output.append(replacement.text);
        cursor = replacement.span.end;
    }
    AppendRange(output, input, cursor, input.size());
    if (raised)
        *raised = replacements.size();
    return output;
}

} // namespace r2port::entity_rewrite
