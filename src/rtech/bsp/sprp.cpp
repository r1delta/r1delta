// Origin: C:\Users\r3muxd\tmp\r2port\bspdown. Bundled in r1delta under GPL-3.0.
// Rule 5: static prop game lump (0x23), sprp v13 (R2, 64 byte props) -> v12 (R1, 84 byte props).
//
// Layouts (bsp_tool respawn/titanfall.py StaticPropv12, respawn/titanfall2.py
// StaticPropv13, bsp_regen titanfall.hpp / titanfall2.hpp; R1 reader checked in
// the engine: sub_18018FD90 reads three ints then 84 byte records, the model
// index is the uint16 at +0x18).
//
//   game lump:  int32 count; count * GameLumpHeader{id, flags:u16, version:u16, offset, length};
//               offsets are absolute file offsets.
//   sprp v12:   u32 numModels; numModels * char[128]; u32 numLeaves; u16 leaves[numLeaves];
//               u32 numProps; u32 unknown1; u32 unknown2; numProps * StaticPropV12 (84)
//   sprp v13:   u32 numModels; numModels * char[128];
//               u32 numProps; u32 unknown1; u32 unknown2; numProps * StaticPropV13 (64);
//               u32 numUnknown3; numUnknown3 * 64 bytes (R2 only, dropped)
#include "tier0/platform.h"
#include "bsp_convert_internal.h"
#include "sprp.h"
#include "bspfile.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <tuple>

namespace bspdown {
namespace detail {

namespace {

// Rule 23: a prop whose origin is farther than half-diagonal + this from its cell-reference bounds counts as far-origin.
constexpr float kFarOriginMargin = 256.0f;
// Rule 23: fade distance for far-origin props whose R2 fade distance is -1 (never fades in R2). R1 culls at about 0.9 * fade
// (sub_18018C890, wide view zoom 2.1x), so 65536 covers any map extent.
constexpr float kNoFadeDistance = 65536.0f;

#pragma pack(push, 1)
struct PropR2 {
    float origin[3];           // 0x00
    float angles[3];           // 0x0C
    float scale;               // 0x18
    uint16 modelName;        // 0x1C
    uint8 solidType;         // 0x1E
    uint8 flags;             // 0x1F
    uint16 skin;             // 0x20
    uint16 cubemap;          // 0x22
    float fadeDistance;        // 0x24 (named forced_fade_scale in bsp_regen; holds -1 or a distance in the data)
    float lightingOrigin[3];   // 0x28
    uint8 diffuse[4];        // 0x34
    uint32 collisionAdd;     // 0x38
    uint32 collisionRemove;  // 0x3C
};
static_assert(sizeof(PropR2) == 64, "PropR2");

struct PropR1 {
    float origin[3];                        // 0x00
    float angles[3];                        // 0x0C
    uint16 modelName;                     // 0x18
    uint16 firstLeaf;                     // 0x1A
    uint16 numLeaves;                     // 0x1C
    uint8 solidType;                      // 0x1E
    uint8 flags;                          // 0x1F
    uint16 skin;                          // 0x20
    uint16 cubemap;                       // 0x22
    float fadeMin;                          // 0x24
    float fadeMax;                          // 0x28
    float lightingOrigin[3];                // 0x2C
    float forcedFadeScale;                  // 0x38
    int8 cpuMin, cpuMax, gpuMin, gpuMax;  // 0x3C
    uint8 diffuse[4];                     // 0x40
    uint32 disableX360;                   // 0x44
    float scale;                            // 0x48
    uint32 collisionAdd;                  // 0x4C
    uint32 collisionRemove;               // 0x50
};
static_assert(sizeof(PropR1) == 84, "PropR1");
#pragma pack(pop)

// R1 builds a solid prop's contents as (model contents & ~remove) | add (engine.dll sub_18018B710, record +0x4C add / +0x50 remove).
// R2's u32 at +0x38 is not collision_flags_add (it holds lighting data: indices, -1, floats) and used to be OR'd into R1's add, which put
// garbage bits on every prop. Only collision_flags_remove (record +0x3C) is a collision field; it is copied unchanged and R1's add is 0.
// Measured on mp_lf_stacks: translating remove into explicit class bits (clearing SOLID) changed nothing for pilot/titan/shot traces and made
// the props pass MASK_SOLID, so that translation was dropped; the pilot/titan blocking seen at clutter props there comes from R2 clip brushes.
void translateCollisionFlags(uint8, uint32 r2Remove, uint32& r1Add, uint32& r1Remove) {
    r1Add = 0;
    r1Remove = r2Remove;
}

uint32 rd32(const Bytes& b, size_t o) {
    if (o + 4 > b.size()) throw Error("game lump (0x23): truncated at offset " + std::to_string(o));
    uint32 v;
    std::memcpy(&v, &b[o], 4);
    return v;
}

// R1 aborts a map with more static props than this (engine.dll sub_1801BD260: "Too many static props in map"). Other engine
// functions size stack arrays with the same constant (0xA000 at 0x1BEA97, 0x1BF614, 0x1BFEE6), so the limit cannot be lifted.
constexpr uint32 kMaxStaticProps = 40960;

#pragma pack(push, 1)
// Node of an object AABB tree (cell tree 0x77, CSM tree 0x63).
struct ObjNode {
    float mins[3];
    uint8 numChildren, numRefs;
    uint16 totalRefs;
    float maxs[3];
    uint16 firstChild, firstRef;
};
static_assert(sizeof(ObjNode) == 32, "ObjNode");
#pragma pack(pop)

struct ObjTree {
    std::vector<ObjNode> nodes;
    std::vector<uint16> refs;
    Bytes bounds;  // 32 bytes per reference, empty when the tree has none (CSM)
};

// Rebuilds the reference array of an object tree in the stock layout (the references of a subtree are contiguous: a node's own
// references, then its children's subtrees in child order; roots in node order) with remap applied to every id (-1 drops the
// reference). Node fields firstRef, numRefs and totalRefs follow; nodes, children and bounds are kept.
template <class F>
ObjTree rebuildObjTree(const ObjTree& in, F remap, size_t& dropped) {
    ObjTree out;
    out.nodes = in.nodes;
    out.refs.reserve(in.refs.size());
    const bool hasBounds = !in.bounds.empty();
    std::vector<uint8> isChild(in.nodes.size(), 0);
    for (const ObjNode& nd : in.nodes) {
        if ((size_t)nd.firstChild + nd.numChildren > in.nodes.size() && nd.numChildren) throw Error("object tree: child range leaves the node array");
        for (uint32 k = 0; k < nd.numChildren; k++) isChild[nd.firstChild + k] = 1;
    }
    struct Walker {
        const ObjTree& in;
        ObjTree& out;
        F& remap;
        size_t& dropped;
        bool hasBounds;
        void walk(size_t idx, int depth) {
            if (depth > 64) throw Error("object tree: deeper than 64 levels");
            ObjNode nd = in.nodes[idx];
            if ((size_t)nd.firstRef + nd.numRefs > in.refs.size()) throw Error("object tree: reference range leaves the reference array");
            const size_t start = out.refs.size();
            uint32 kept = 0;
            for (uint32 j = 0; j < nd.numRefs; j++) {
                const int32 id = remap(in.refs[nd.firstRef + j]);
                if (id < 0) {
                    dropped++;
                    continue;
                }
                out.refs.push_back((uint16)id);
                if (hasBounds) out.bounds.insert(out.bounds.end(), in.bounds.begin() + (size_t)(nd.firstRef + j) * 32, in.bounds.begin() + (size_t)(nd.firstRef + j + 1) * 32);
                kept++;
            }
            for (uint32 k = 0; k < nd.numChildren; k++) walk(nd.firstChild + k, depth + 1);
            nd.firstRef = (uint16)start;
            nd.numRefs = (uint8)kept;
            nd.totalRefs = (uint16)(out.refs.size() - start);
            out.nodes[idx] = nd;
        }
    } walker{in, out, remap, dropped, hasBounds};
    for (size_t i = 0; i < in.nodes.size(); i++)
        if (!isChild[i]) walker.walk(i, 0);
    return out;
}

ObjTree loadObjTree(const Bytes& nodes, const Bytes& refs, const Bytes* bounds, const char* what) {
    if (nodes.size() % sizeof(ObjNode) || refs.size() % 2) throw Error(std::string(what) + ": node or reference lump has a bad size");
    ObjTree t;
    t.nodes = view<ObjNode>(nodes, what);
    t.refs = view<uint16>(refs, what);
    if (bounds) {
        if (bounds->size() != t.refs.size() * 32) throw Error(std::string(what) + ": reference bounds lump does not hold 32 bytes per reference");
        t.bounds = *bounds;
    }
    return t;
}

// Drops and renumbers the prop ids of one object tree. Refuses a tree whose layout is not the stock one: a rebuild that drops
// nothing must reproduce the reference array and the bounds exactly.
void remapObjTree(Ctx& c, uint32 nodeLump, uint32 refLump, uint32 boundsLump, const std::function<int32(uint16)>& remap, size_t& dropped) {
    const ObjTree in = loadObjTree(c.lump[nodeLump], c.lump[refLump], boundsLump ? &c.lump[boundsLump] : nullptr, "object tree");
    size_t none = 0;
    const ObjTree same = rebuildObjTree(in, [](uint16 id) { return (int32)id; }, none);
    if (same.refs != in.refs || same.bounds != in.bounds)
        throw Error("object tree of lump " + std::to_string(nodeLump) + " does not have the stock layout (subtree references contiguous in node order), cannot drop props from it");
    const ObjTree out = rebuildObjTree(in, remap, dropped);
    c.lump[nodeLump] = pack(out.nodes);
    c.lump[refLump] = pack(out.refs);
    if (boundsLump) c.lump[boundsLump] = out.bounds;
    if (nodeLump == L_CSMAABB && !c.lump[L_R2_SHADOWENV].empty()) {
        // R2's shadow environments (lump 0x05: int32 first[3], last[3], float sun[3]) cut the shared CSM reference pool by position;
        // the new pool is a subsequence of the old one, so a position maps to the number of kept references before it.
        std::vector<uint32> prefix(in.refs.size() + 1, 0);
        for (size_t i = 0; i < in.refs.size(); i++) prefix[i + 1] = prefix[i] + (remap(in.refs[i]) >= 0 ? 1u : 0u);
        Bytes& envB = c.lump[L_R2_SHADOWENV];
        if (envB.size() % 36) throw Error("shadow environments (0x05): size is not a multiple of 36");
        for (size_t at = 0; at < envB.size(); at += 36) {
            for (size_t field : {size_t(4), size_t(16)}) {  // first[1], last[1]
                int32 v;
                std::memcpy(&v, &envB[at + field], 4);
                if (v < 0 || (size_t)v > in.refs.size()) throw Error("shadow environment reference range outside the CSM reference pool");
                v = (int32)prefix[(size_t)v];
                std::memcpy(&envB[at + field], &v, 4);
            }
        }
    }
}

// Convert the payload of one sprp v13 sub-lump to v12.
Bytes convertSprp(Ctx& c, const Bytes& payload) {
    size_t o = 0;
    uint32 numModels = rd32(payload, o);
    o += 4;
    if (o + (size_t)numModels * 128 > payload.size()) throw Error("sprp: model name table exceeds the sub-lump");
    Bytes res;
    appendRaw(res, numModels);
    res.insert(res.end(), payload.begin() + o, payload.begin() + o + (size_t)numModels * 128);
    o += (size_t)numModels * 128;
    uint32 numProps = rd32(payload, o);
    uint32 unk1 = rd32(payload, o + 4), unk2 = rd32(payload, o + 8);
    o += 12;
    if (o + (size_t)numProps * sizeof(PropR2) > payload.size()) throw Error("sprp: prop array exceeds the sub-lump");
    size_t propsEnd = o + (size_t)numProps * sizeof(PropR2);
    size_t tail = payload.size() - propsEnd;
    uint32 numUnk3 = 0;
    if (tail >= 4) {
        numUnk3 = rd32(payload, propsEnd);
        if (tail != 4 + (size_t)numUnk3 * 64)
            throw Error("sprp: " + std::to_string(tail) + " trailing bytes after the props do not match a count of " + std::to_string(numUnk3) + " 64 byte records");
    } else if (tail != 0) {
        throw Error("sprp: " + std::to_string(tail) + " unexplained trailing bytes");
    }
    uint32 zero = 0;
    appendRaw(res, zero);  // numLeaves
    const size_t countAt = res.size();
    appendRaw(res, numProps);
    appendRaw(res, unk1);
    appendRaw(res, unk2);
    std::vector<uint32> modelCount(numModels ? numModels : 1, 0);
    for (uint32 k = 0; k < numProps; k++) {
        uint16 mn;
        std::memcpy(&mn, &payload[o + (size_t)k * sizeof(PropR2) + 0x1C], 2);
        if (mn < numModels) modelCount[mn]++;
    }
    const auto pm = c.opt.props;
    size_t hidden = 0, flag10Cleared = 0;
    size_t badScale = 0, modelOob = 0;
    // Rule 23 input: world bounds of every prop = union of its cell object-reference bounds (lumps 0x78 refs, 0x79 bounds). A reference
    // id >= propBase = (levelinfo word 2 + 63) & ~63 names prop (id - propBase); the cell data is what R2 culls with, so the bounds
    // are the real geometry location whatever the origin is.
    std::vector<float> pbMin((size_t)numProps * 3, 0.0f), pbMax((size_t)numProps * 3, 0.0f);
    std::vector<uint8> hasBounds(numProps, 0);
    size_t farOrigin = 0, noRefs = 0;
    {
        const Bytes& li = c.lump[L_LEVELINFO];
        const Bytes& rf = c.lump[0x78];
        const Bytes& rb = c.lump[L_OBJREFBOUNDS];
        if (li.size() >= 12 && rf.size() % 2 == 0 && rb.size() == (rf.size() / 2) * 32) {
            int32 word2;
            std::memcpy(&word2, &li[8], 4);
            const uint64 propBase = ((uint64)(uint32)word2 + 63) & ~63ull;
            const size_t nRefs = rf.size() / 2;
            for (size_t j = 0; j < nRefs; j++) {
                uint16 id;
                std::memcpy(&id, &rf[j * 2], 2);
                if (id < propBase || id - propBase >= numProps) continue;
                const uint32 k = (uint32)(id - propBase);
                float b[8];
                std::memcpy(b, &rb[j * 32], 32);
                for (int a = 0; a < 3; a++) {
                    const float lo = b[a], hi = b[4 + a];
                    if (!hasBounds[k]) {
                        pbMin[(size_t)k * 3 + a] = lo;
                        pbMax[(size_t)k * 3 + a] = hi;
                    } else {
                        pbMin[(size_t)k * 3 + a] = std::min(pbMin[(size_t)k * 3 + a], lo);
                        pbMax[(size_t)k * 3 + a] = std::max(pbMax[(size_t)k * 3 + a], hi);
                    }
                }
                hasBounds[k] = 1;
            }
            for (uint32 k = 0; k < numProps; k++) {
                if (!hasBounds[k]) { noRefs++; continue; }
                for (int a = 0; a < 3; a++)
                    if (!std::isfinite(pbMin[(size_t)k * 3 + a]) || !std::isfinite(pbMax[(size_t)k * 3 + a]) ||
                        std::fabs(pbMin[(size_t)k * 3 + a]) > 1e6f || std::fabs(pbMax[(size_t)k * 3 + a]) > 1e6f) { hasBounds[k] = 0; noRefs++; break; }
            }
        } else {
            noRefs = numProps;
            c.say("[rule 23] cell object-reference lumps unusable (levelinfo %zu bytes, 0x78 %zu bytes, 0x79 %zu bytes); prop fade distance left as R2", li.size(), rf.size(), rb.size());
        }
    }
    // R1 aborts above kMaxStaticProps props. The smallest props (diagonal of their cell reference bounds), non-solid ones first, are
    // dropped; props without cell references are never chosen.
    std::vector<uint8> drop(numProps, 0);
    std::vector<uint32> newIndex(numProps, 0);
    size_t droppedProps = 0, droppedSolid = 0;
    uint64 propBase = 0;
    if (numProps > kMaxStaticProps) {
        const Bytes& li = c.lump[L_LEVELINFO];
        if (li.size() < 16) throw Error("sprp: " + std::to_string(numProps) + " props and no level info to renumber their object ids");
        int32 word2;
        std::memcpy(&word2, &li[8], 4);
        if (word2 < 0) throw Error("sprp: level info word 2 is negative");
        propBase = ((uint64)(uint32)word2 + 63) & ~63ull;
        const size_t excess = numProps - kMaxStaticProps;
        std::vector<std::pair<std::pair<int, double>, uint32>> order;
        for (uint32 k = 0; k < numProps; k++) {
            if (!hasBounds[k]) continue;
            double d2 = 0;
            for (int a = 0; a < 3; a++) {
                const double e = (double)pbMax[(size_t)k * 3 + a] - (double)pbMin[(size_t)k * 3 + a];
                d2 += e * e;
            }
            const bool solid = payload[o + (size_t)k * sizeof(PropR2) + 0x1E] != 0;
            order.push_back({{solid ? 1 : 0, d2}, k});
        }
        if (order.size() < excess) throw Error("sprp: " + std::to_string(numProps) + " props, R1 aborts above " + std::to_string(kMaxStaticProps) + ", and only " + std::to_string(order.size()) + " props have cell references to choose from");
        std::sort(order.begin(), order.end());
        for (size_t i = 0; i < excess; i++) {
            drop[order[i].second] = 1;
            if (order[i].first.first) droppedSolid++;
        }
        droppedProps = excess;
        uint32 next = 0;
        for (uint32 k = 0; k < numProps; k++)
            if (!drop[k]) newIndex[k] = next++;
    }
    res.reserve(res.size() + (size_t)numProps * sizeof(PropR1));
    for (uint32 k = 0; k < numProps; k++) {
        if (drop[k]) continue;
        PropR2 p;
        std::memcpy(&p, &payload[o + (size_t)k * sizeof(PropR2)], sizeof(p));
        PropR1 q;
        std::memset(&q, 0, sizeof(q));
        std::memcpy(q.origin, p.origin, 12);
        std::memcpy(q.angles, p.angles, 12);
        q.modelName = p.modelName;
        q.solidType = p.solidType;
        q.flags = p.flags;
        q.skin = p.skin;
        q.cubemap = p.cubemap;
        q.fadeMin = p.fadeDistance;
        q.fadeMax = p.fadeDistance;
        std::memcpy(q.lightingOrigin, p.lightingOrigin, 12);
        q.forcedFadeScale = 1.0f;
        std::memcpy(q.diffuse, p.diffuse, 4);
        q.scale = p.scale;
        translateCollisionFlags(p.solidType, p.collisionRemove, q.collisionAdd, q.collisionRemove);
        if (hasBounds[k]) {
            // Rule 23: R1 culls a prop by the distance from the view to its ORIGIN (sub_18018C890) against the fade distance
            // derived from the model hull. R2 "world space" props sit at an origin far from their geometry.
            const float* mn = &pbMin[(size_t)k * 3];
            const float* mx = &pbMax[(size_t)k * 3];
            double d2 = 0, h2 = 0;
            for (int a = 0; a < 3; a++) {
                double cen = 0.5 * ((double)mn[a] + (double)mx[a]);
                double dd = (double)p.origin[a] - cen, hh = 0.5 * ((double)mx[a] - (double)mn[a]);
                d2 += dd * dd;
                h2 += hh * hh;
            }
            const double dist = std::sqrt(d2), half = std::sqrt(h2);
            if (dist > half + kFarOriginMargin) {
                farOrigin++;
                if (!c.opt.keepPropFade) {
                    const float fade = p.fadeDistance > 0.0f ? p.fadeDistance + (float)dist : kNoFadeDistance;
                    q.fadeMin = fade;
                    q.fadeMax = fade;
                }
            }
        }
        {
            bool hide = pm == Options::PropMode::HideAll ||
                        (pm == Options::PropMode::HideScatter && p.modelName < numModels && modelCount[p.modelName] >= c.opt.scatterMinCount);
            if (hide) {
                q.scale = 0.0001f;
                hidden++;
            }
            if (!c.opt.keepPropFlag10 && (q.flags & 0x10) && !(q.flags & 0x40)) {
                q.flags &= (uint8)~0x10;
                flag10Cleared++;
            }
        }
        if (p.modelName >= numModels) modelOob++;
        if (!(p.scale > 0.0f)) badScale++;
        appendRaw(res, q);
    }
    if (modelOob) throw Error("sprp: " + std::to_string(modelOob) + " props reference a model index beyond the " + std::to_string(numModels) + " model names");
    if (droppedProps) {
        // The props went; every reference to them and every table indexed by prop goes with them.
        const uint32 kept = numProps - (uint32)droppedProps;
        auto below = [&](uint32 b) {
            uint32 n = 0;
            for (uint32 k = 0; k < std::min(b, numProps); k++) n += drop[k];
            return b - n;
        };
        const uint32 nb1 = below(unk1), nb2 = below(unk2);
        std::memcpy(&res[countAt], &kept, 4);
        std::memcpy(&res[countAt + 4], &nb1, 4);
        std::memcpy(&res[countAt + 8], &nb2, 4);
        const auto remap = [&](uint16 id) -> int32 {
            if (id < propBase || id - propBase >= numProps) return id;
            const uint32 k = id - (uint32)propBase;
            return drop[k] ? -1 : (int32)(propBase + newIndex[k]);
        };
        size_t cellRefs = 0, csmRefs = 0;
        remapObjTree(c, 0x77, 0x78, L_OBJREFBOUNDS, remap, cellRefs);
        remapObjTree(c, 0x63, 0x64, 0, remap, csmRefs);
        Bytes& probeIdx = c.lump[0x66];
        if (probeIdx.size() == (size_t)numProps * 4) {
            Bytes filtered;
            filtered.reserve((size_t)kept * 4);
            for (uint32 k = 0; k < numProps; k++)
                if (!drop[k]) filtered.insert(filtered.end(), probeIdx.begin() + (size_t)k * 4, probeIdx.begin() + (size_t)k * 4 + 4);
            probeIdx = std::move(filtered);
        } else if (!probeIdx.empty()) {
            throw Error("sprp: lump 0x66 has " + std::to_string(probeIdx.size()) + " bytes, not one u32 per prop (" + std::to_string(numProps) + ")");
        }
        Bytes& li = c.lump[L_LEVELINFO];
        uint32 word3;
        std::memcpy(&word3, &li[12], 4);
        if (word3 != numProps) throw Error("sprp: level info word 3 is " + std::to_string(word3) + ", not the prop count " + std::to_string(numProps));
        std::memcpy(&li[12], &kept, 4);
        c.say("[rule 5] static prop limit: %u props, R1 aborts above %u; the %zu smallest props (%zu of them solid) were dropped with %zu cell object references (0x78/0x79), %zu csm object references (0x64) and their probe indices (0x66); level info word 3 and the prop class boundaries (%u, %u -> %u, %u) follow",
              numProps, kMaxStaticProps, droppedProps, droppedSolid, cellRefs, csmRefs, unk1, unk2, nb1, nb2);
        numProps = kept;
    }
    c.say("[rule 5] sprp: v13 -> v12, %u model names, %u props (64 -> 84 bytes), leaf list emptied, dropped %u trailing 64-byte records; unknown ints %u / %u kept",
          numModels, numProps, numUnk3, unk1, unk2);
    c.say("[rule 5] sprp defaults for fields R2 lacks: first_leaf 0, num_leaves 0, fade_distance_max = fade_distance_min = R2 value at +0x24, forced_fade_scale 1.0, cpu/gpu level 0,0,0,0, disable_x360 0 (what every stock R1 prop has, except the fade distance: R1 stores -1 or a large value)");
    c.say("[rule 5] collision flags translated (translateCollisionFlags): R2's u32 at +0x38 is lighting data, not collision_flags_add, and is no longer copied into R1's add; %zu props have a non-positive scale", badScale);
    c.say("[rule 16] prop flag bit 0x10: %s on %zu of %u props (R1 reads it as 'not drawn in the main pass, shadow caster only'; kept on props that also carry 0x40, the stock R1 vista combination 0x54)",
          c.opt.keepPropFlag10 ? "kept (--keep-prop-flag10)" : "cleared", flag10Cleared, numProps);
    if (c.opt.keepPropFade)
        c.say("[rule 23] prop fade distance: R2 value copied for every prop (--keep-prop-fade); %zu props have an origin more than half-diagonal + %.0f units outside their cell-reference bounds", farOrigin, kFarOriginMargin);
    else
        c.say("[rule 23] prop fade distance: %zu props have an origin more than half-diagonal + %.0f units from their cell-reference bounds; fade distance raised (R2 -1 -> %.0f, R2 distance D -> D + origin-to-bounds-centre distance) so R1's origin-based distance cull no longer drops them; %zu props had no cell references",
              farOrigin, kFarOriginMargin, kNoFadeDistance, noRefs);
    if (pm != Options::PropMode::Keep)
        c.say("[rule 16] diagnostic prop variant (%s): %zu props scaled to 0.0001; prop count and order unchanged (object reference lumps index props); scatter threshold %u instances",
              pm == Options::PropMode::HideAll ? "hide-all" : "hide-scatter", hidden, c.opt.scatterMinCount);
    return res;
}

}  // namespace

void convertStaticProps(Ctx& c) {
    const Bytes& g = c.lump[L_GAME];
    if (g.empty()) {
        c.say("[rule 5] game lump (0x23) is empty, nothing to convert");
        return;
    }
    const uint32 count = rd32(g, 0);
    if (count > 64) throw Error("game lump (0x23): implausible sub-lump count " + std::to_string(count));
    if (4 + (size_t)count * 16 > g.size()) throw Error("game lump (0x23): directory exceeds the lump");
    std::vector<rtech::bsp::GameLumpHeaderDisk> dir(count);
    if (count) std::memcpy(dir.data(), &g[4], (size_t)count * 16);
    const uint64 lumpStart = c.origOffset[L_GAME];

    struct Out {
        rtech::bsp::GameLumpHeaderDisk h;
        Bytes payload;
    };
    std::vector<Out> outs;
    bool sawSprp = false;
    for (uint32 i = 0; i < count; i++) {
        rtech::bsp::GameLumpHeaderDisk h = dir[i];
        if (h.offset < lumpStart + 4 + 16ull * count)
            throw Error("game lump (0x23): sub-lump " + std::to_string(i) + " offset " + std::to_string(h.offset) + " lies before the end of the directory");
        uint64 rel = h.offset - lumpStart;
        if (rel + h.length > g.size())
            throw Error("game lump (0x23): sub-lump " + std::to_string(i) + " exceeds the lump (offset " + std::to_string(rel) + ", length " + std::to_string(h.length) + ", lump " + std::to_string(g.size()) + ")");
        Bytes payload(g.begin() + (size_t)rel, g.begin() + (size_t)rel + h.length);
        if (h.id == kIdentSprp) {
            if (h.version != 13) throw Error("sprp sub-lump has version " + std::to_string(h.version) + ", expected 13 (Titanfall 2)");
            payload = convertSprp(c, payload);
            h.version = 12;
            h.flags = 0;
            sawSprp = true;
        }
        h.length = (uint32)payload.size();
        outs.push_back({h, std::move(payload)});
    }
    if (!sawSprp) c.say("[rule 5] no sprp sub-lump found; game lump copied");

    // Directory offsets are absolute file offsets; the writer adds the lump's
    // output offset (Ctx::gameLumpNeedsRebase). Store lump-relative offsets here.
    Bytes res;
    appendRaw(res, count);
    size_t cur = 4 + (size_t)count * 16;
    for (auto& o : outs) {
        o.h.offset = (uint32)cur;
        appendRaw(res, o.h);
        cur += o.payload.size();
    }
    for (auto& o : outs) res.insert(res.end(), o.payload.begin(), o.payload.end());
    c.lump[L_GAME] = std::move(res);
    c.gameLumpNeedsRebase = true;
}

// Rule 27: static prop order (Options::orderProps). TFO's static prop draw list builder (engine.dll sub_1801BDDF0) walks the visible
// props in prop index order and opens a batch whenever (model, skin, cubemap) of the in-memory prop (+0x30 model, +0x3E skin byte,
// +0x110 cubemap word, copied by CStaticProp::Init sub_1801BBE10 from record +0x18, +0x20, +0x22) changes. The batch table has 1024
// entries and saturates at 1023, so a view with more batch changes draws the remaining props with the last batch's model. Stock R1
// files list props grouped by model; the props are stably sorted by that key here. Object ids >= propBase in the cell (0x78) and CSM
// (0x64) object references name prop (id - propBase) and are renumbered; lump 0x66 holds one u32 light probe index per prop and is
// permuted with the props.
void orderStaticProps(Ctx& c) {
    if (!c.opt.orderProps) {
        c.say("[rule 27] prop order: off (R2 order kept)");
        return;
    }
    Bytes& g = c.lump[L_GAME];
    if (g.size() < 4) {
        c.say("[rule 27] prop order: no game lump");
        return;
    }
    const uint32 count = rd32(g, 0);
    size_t sprpAt = 0, sprpLen = 0;
    for (uint32 i = 0; i < count; i++) {
        rtech::bsp::GameLumpHeaderDisk h;
        std::memcpy(&h, &g[4 + (size_t)i * 16], sizeof(h));
        if (h.id == kIdentSprp && h.version == 12) {
            sprpAt = h.offset;  // lump-relative after convertStaticProps
            sprpLen = h.length;
        }
    }
    if (!sprpLen || sprpAt + sprpLen > g.size()) {
        c.say("[rule 27] prop order: no sprp v12 sub-lump");
        return;
    }
    size_t o = sprpAt;
    const uint32 numModels = rd32(g, o);
    o += 4 + (size_t)numModels * 128;
    const uint32 numLeaves = rd32(g, o);
    o += 4 + (size_t)numLeaves * 2;
    const uint32 numProps = rd32(g, o);
    // The two ints after the count are prop index boundaries of the record order (engine.dll sub_1801BD260 stores them at
    // CStaticPropMgr +0x58 / +0x5C; the draw list builder and client.dll sub_18009A0E0 treat the props behind them as separate
    // classes). Props are only reordered inside the segments these boundaries cut.
    const uint32 boundary1 = std::min(rd32(g, o + 4), numProps), boundary2 = std::min(rd32(g, o + 8), numProps);
    o += 12;
    if (o + (size_t)numProps * sizeof(PropR1) > sprpAt + sprpLen) throw Error("rule 27: sprp prop array exceeds the sub-lump");
    if (numLeaves != 0) throw Error("rule 27: sprp leaf list is not empty (prop leaf ranges would need renumbering)");
    if (numProps < 2) return;

    std::vector<PropR1> props(numProps);
    std::memcpy(props.data(), &g[o], (size_t)numProps * sizeof(PropR1));
    auto key = [](const PropR1& p) { return std::make_tuple(p.modelName, (uint8)p.skin, p.cubemap); };
    auto countBatches = [&](const std::vector<PropR1>& v, const std::vector<uint32>* order) {
        size_t runs = 0;
        for (size_t i = 0; i < v.size(); i++) {
            const PropR1& cur = order ? v[(*order)[i]] : v[i];
            if (i == 0) { runs = 1; continue; }
            const PropR1& prev = order ? v[(*order)[i - 1]] : v[i - 1];
            if (key(cur) != key(prev)) runs++;
        }
        return runs;
    };
    std::vector<uint32> oldAt(numProps);
    for (uint32 i = 0; i < numProps; i++) oldAt[i] = i;
    uint32 segments[4] = {0, std::min(boundary1, boundary2), std::max(boundary1, boundary2), numProps};
    for (int s = 0; s < 3; s++)
        std::stable_sort(oldAt.begin() + segments[s], oldAt.begin() + segments[s + 1],
                         [&](uint32 a, uint32 b) { return key(props[a]) < key(props[b]); });
    const size_t runsBefore = countBatches(props, nullptr), runsAfter = countBatches(props, &oldAt);
    std::vector<uint32> newOf(numProps);
    size_t moved = 0;
    for (uint32 i = 0; i < numProps; i++) {
        newOf[oldAt[i]] = i;
        if (oldAt[i] != i) moved++;
    }
    if (moved == 0) {
        c.say("[rule 27] prop order: %u props already grouped (%zu batches when every prop is visible)", numProps, runsBefore);
        return;
    }

    const Bytes& li = c.lump[L_LEVELINFO];
    if (li.size() < 12) throw Error("rule 27: level info (0x7B) is too short to hold the prop base");
    int32 word2;
    std::memcpy(&word2, &li[8], 4);
    if (word2 < 0) throw Error("rule 27: level info word 2 is negative");
    const uint64 propBase = ((uint64)(uint32)word2 + 63) & ~63ull;
    if (propBase + numProps > 0x10000) throw Error("rule 27: prop ids exceed the u16 object id space");

    size_t renumbered[2] = {0, 0};
    const uint32 refLumps[2] = {0x78, 0x64};
    for (int k = 0; k < 2; k++) {
        Bytes& b = c.lump[refLumps[k]];
        if (b.size() % 2) throw Error(std::string("rule 27: object reference lump ") + (k == 0 ? "0x78" : "0x64") + " has an odd size");
        for (size_t at = 0; at + 2 <= b.size(); at += 2) {
            uint16 v;
            std::memcpy(&v, &b[at], 2);
            if (v < propBase || v - propBase >= numProps) continue;
            const uint16 nv = (uint16)(propBase + newOf[v - propBase]);
            if (nv != v) {
                std::memcpy(&b[at], &nv, 2);
                renumbered[k]++;
            }
        }
    }
    Bytes& probeIdx = c.lump[0x66];
    bool probesPermuted = false;
    if (probeIdx.size() == (size_t)numProps * 4) {
        Bytes sorted(probeIdx.size());
        for (uint32 i = 0; i < numProps; i++) std::memcpy(&sorted[(size_t)i * 4], &probeIdx[(size_t)oldAt[i] * 4], 4);
        probeIdx = std::move(sorted);
        probesPermuted = true;
    } else if (!probeIdx.empty()) {
        throw Error("rule 27: lump 0x66 has " + std::to_string(probeIdx.size()) + " bytes, not one u32 per prop (" + std::to_string(numProps) + ")");
    }
    for (uint32 i = 0; i < numProps; i++) std::memcpy(&g[o + (size_t)i * sizeof(PropR1)], &props[oldAt[i]], sizeof(PropR1));
    c.say("[rule 27] prop order: %zu of %u props moved so equal (model, skin, cubemap) are adjacent; batches when every prop is visible %zu -> %zu "
          "(TFO's draw list holds 1024 per view); renumbered %zu cell object references (0x78) and %zu csm object references (0x64); "
          "per-prop probe indices (0x66) %s",
          moved, numProps, runsBefore, runsAfter, renumbered[0], renumbered[1], probesPermuted ? "permuted" : "absent");
    if (runsAfter > 1023)
        c.say("[rule 27] warning: %zu (model, skin, cubemap) groups; a view that sees more than 1023 of them still draws the rest with the last group's model", runsAfter);
}

}  // namespace detail
}  // namespace bspdown

namespace rtech::bsp {

namespace {
constexpr uint32 R2MODEL_LUMP_GAME = 0x23;
constexpr uint32 R2MODEL_SPRP_ID = 'p' | ('r' << 8) | ('p' << 16) | ('s' << 24);
constexpr size_t R2MODEL_SPRP_NAME_LENGTH = 128;
constexpr uint32 R2MODEL_MAX_GAME_LUMPS = 64;
constexpr uint16 R2MODEL_GAME_LUMP_COMPRESSED = 1;
}

// Model names of the first uncompressed sprp sub-lump of a converted BSP.
// Like the original prefetch reader, this assumes converter-produced absolute
// offsets and a payload containing the declared dictionary; it is not an
// independent validator for arbitrary BSP input.
void StaticPropModelNames(const std::span<const uint8> vecBsp, std::vector<std::string>& vecNames)
{
	const auto read32 = [&vecBsp](const size_t nOffset, uint32& nValue)
	{
		if (nOffset > vecBsp.size() || vecBsp.size() - nOffset < sizeof(nValue))
			return false;
		memcpy(&nValue, vecBsp.data() + nOffset, sizeof(nValue));
		return true;
	};

	uint32 nLumpOffset, nLumpLength, nCount;
	constexpr size_t nGameHeader = offsetof(HeaderDisk, lumps) + R2MODEL_LUMP_GAME * sizeof(LumpHeaderDisk);
	if (!read32(nGameHeader + offsetof(LumpHeaderDisk, offset), nLumpOffset)
		|| !read32(nGameHeader + offsetof(LumpHeaderDisk, length), nLumpLength)
		|| nLumpLength < 4 || !read32(nLumpOffset, nCount) || nCount > R2MODEL_MAX_GAME_LUMPS)
		return;

	for (uint32 i = 0; i < nCount; ++i)
	{
		const size_t nEntry = nLumpOffset + 4 + static_cast<size_t>(i) * sizeof(GameLumpHeaderDisk);
		uint32 nId, nOffset, nLength;
		uint16 nFlags;
		if (!read32(nEntry + offsetof(GameLumpHeaderDisk, id), nId)
			|| !read32(nEntry + offsetof(GameLumpHeaderDisk, offset), nOffset)
			|| !read32(nEntry + offsetof(GameLumpHeaderDisk, length), nLength)
			|| nEntry + offsetof(GameLumpHeaderDisk, flags) + sizeof(nFlags) > vecBsp.size())
			return;
		memcpy(&nFlags, vecBsp.data() + nEntry + offsetof(GameLumpHeaderDisk, flags), sizeof(nFlags));
		if (nId != R2MODEL_SPRP_ID || (nFlags & R2MODEL_GAME_LUMP_COMPRESSED))
			continue;

		uint32 nModels;
		if (!read32(nOffset, nModels) || static_cast<uint64>(nModels) * R2MODEL_SPRP_NAME_LENGTH > nLength - 4)
			return;
		for (uint32 j = 0; j < nModels; ++j)
		{
			const char* const pszName = reinterpret_cast<const char*>(vecBsp.data()) + nOffset + 4 + j * R2MODEL_SPRP_NAME_LENGTH;
			const size_t nLength2 = strnlen(pszName, R2MODEL_SPRP_NAME_LENGTH);
			if (nLength2)
				vecNames.emplace_back(pszName, nLength2);
		}
		return;
	}
}

} // namespace rtech::bsp
