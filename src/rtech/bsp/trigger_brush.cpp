#include "tier0/platform.h"
#include "trigger_brush.h"
#include "bspfile.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <utility>

namespace r2port::trigger_brush {
namespace {

constexpr size_t kHeaderSize = sizeof(rtech::bsp::HeaderDisk);
constexpr uint32 kRBspIdent = 0x50534272u;  // 'rBSP'
constexpr uint32 kR1Version = 29;

constexpr int kLumpEntities = 0x00;
constexpr int kLumpPlanes = 0x01;
constexpr int kLumpTexData = 0x02;
constexpr int kLumpModels = 0x0E;
constexpr int kLumpTexDataStrings = 0x2B;
constexpr int kLumpTexDataOffsets = 0x2C;
constexpr int kLumpGrid = 0x55;
constexpr int kLumpCells = 0x56;
constexpr int kLumpGeosets = 0x57;
constexpr int kLumpGeosetBounds = 0x58;
constexpr int kLumpUniqueContents = 0x5B;
constexpr int kLumpBrushes = 0x5C;
constexpr int kLumpSideOffsets = 0x5D;
constexpr int kLumpSideProps = 0x5E;

constexpr uint32 kContentsSolid = 0x1;
constexpr size_t kMaxUniqueContents = 256;
constexpr size_t kMaxPoolIndex = 65535;  // geoset index and brush index fields are 16 bit

#pragma pack(push, 1)
struct BrushRecord {
    float origin[3];
    uint8 numNonAxial;
    uint8 numNonAxialCopy;  // stock R1 data stores a value >= numNonAxial here; the plane reader ignores it
    uint16 index;           // the record's own index
    float extents[3];
    uint32 sideStart;       // start in the side offset lump; the side property run starts at 6 * index + sideStart
};
struct PlaneRecord {
    float normal[3];
    float dist;
};
#pragma pack(pop)

static_assert(sizeof(BrushRecord) == 32, "brush record");
static_assert(sizeof(PlaneRecord) == 16, "plane record");

struct Vec3 {
    double v[3];
};

struct Plane {
    double n[3];
    double d;
};

// --- entity text scanning ---------------------------------------------------------------------------

struct Span {
    size_t begin = 0;
    size_t end = 0;
};

struct Pair {
    std::string_view key;
    std::string_view value;
    Span span;  // key opening quote .. value closing quote, extended over indentation and one line break
};

struct EntityBlock {
    Span span;  // '{' .. '}' inclusive
    size_t closeBrace = 0;
    std::vector<Pair> pairs;
};

bool IsBlank(char c) { return c == ' ' || c == '\t'; }

// Scans R2/R1 entity text: blocks of quoted key/value pairs. Comments (//) are only recognised outside
// quotes. Returns false when the structure is not balanced.
bool ScanEntities(std::string_view text, std::vector<EntityBlock>& blocks)
{
    size_t i = 0;
    const size_t n = text.size();
    while (i < n) {
        const char c = text[i];
        if (c == '/' && i + 1 < n && text[i + 1] == '/') {
            while (i < n && text[i] != '\n')
                ++i;
            continue;
        }
        if (c == '\0')
            break;
        if (c != '{') {
            ++i;
            continue;
        }

        EntityBlock block;
        block.span.begin = i;
        ++i;
        bool closed = false;
        while (i < n) {
            const char d = text[i];
            if (d == '}') {
                block.closeBrace = i;
                block.span.end = i + 1;
                ++i;
                closed = true;
                break;
            }
            if (d == '/' && i + 1 < n && text[i + 1] == '/') {
                while (i < n && text[i] != '\n')
                    ++i;
                continue;
            }
            if (d != '"') {
                if (d == '{')
                    return false;
                ++i;
                continue;
            }
            // key
            const size_t keyOpen = i;
            const size_t keyBegin = ++i;
            while (i < n && text[i] != '"')
                ++i;
            if (i >= n)
                return false;
            const std::string_view key = text.substr(keyBegin, i - keyBegin);
            ++i;
            while (i < n && (IsBlank(text[i]) || text[i] == '\r' || text[i] == '\n'))
                ++i;
            if (i >= n || text[i] != '"')
                return false;
            const size_t valueBegin = ++i;
            while (i < n && text[i] != '"')
                ++i;
            if (i >= n)
                return false;
            const std::string_view value = text.substr(valueBegin, i - valueBegin);
            ++i;

            Pair pair;
            pair.key = key;
            pair.value = value;
            size_t spanBegin = keyOpen;
            while (spanBegin > 0 && IsBlank(text[spanBegin - 1]))
                --spanBegin;
            size_t spanEnd = i;
            while (spanEnd < n && IsBlank(text[spanEnd]))
                ++spanEnd;
            if (spanEnd < n && text[spanEnd] == '\r')
                ++spanEnd;
            if (spanEnd < n && text[spanEnd] == '\n')
                ++spanEnd;
            pair.span = { spanBegin, spanEnd };
            block.pairs.push_back(pair);
        }
        if (!closed)
            return false;
        blocks.push_back(std::move(block));
    }
    return true;
}

const Pair* FindPair(const EntityBlock& block, std::string_view key)
{
    for (const Pair& pair : block.pairs) {
        if (pair.key == key)
            return &pair;
    }
    return nullptr;
}

bool StartsWith(std::string_view text, std::string_view prefix)
{
    return text.size() >= prefix.size() && text.compare(0, prefix.size(), prefix) == 0;
}

bool ParseDouble(std::string_view text, double& out)
{
    while (!text.empty() && IsBlank(text.front()))
        text.remove_prefix(1);
    const char* first = text.data();
    const char* last = text.data() + text.size();
    const auto result = std::from_chars(first, last, out);
    if (result.ec != std::errc())
        return false;
    return result.ptr != first;
}

bool ParsePlane(std::string_view value, Plane& plane)
{
    double parsed[4];
    for (int i = 0; i < 4; ++i) {
        while (!value.empty() && IsBlank(value.front()))
            value.remove_prefix(1);
        const char* first = value.data();
        const char* last = value.data() + value.size();
        const auto result = std::from_chars(first, last, parsed[i]);
        if (result.ec != std::errc() || result.ptr == first)
            return false;
        value.remove_prefix(static_cast<size_t>(result.ptr - first));
    }
    for (int i = 0; i < 3; ++i)
        plane.n[i] = parsed[i];
    plane.d = parsed[3];
    return std::isfinite(plane.n[0]) && std::isfinite(plane.n[1]) && std::isfinite(plane.n[2]) && std::isfinite(plane.d);
}

// "*trigger_brush_<b>_plane_<p>"
bool ParseBrushKey(std::string_view key, int& brush, int& plane)
{
    constexpr std::string_view prefix = "*trigger_brush_";
    constexpr std::string_view middle = "_plane_";
    if (!StartsWith(key, prefix))
        return false;
    key.remove_prefix(prefix.size());
    const size_t split = key.find(middle);
    if (split == std::string_view::npos)
        return false;
    const std::string_view b = key.substr(0, split);
    const std::string_view p = key.substr(split + middle.size());
    if (b.empty() || p.empty())
        return false;
    auto toInt = [](std::string_view s, int& out) {
        if (s.size() > 6)
            return false;
        int value = 0;
        for (char c : s) {
            if (c < '0' || c > '9')
                return false;
            value = value * 10 + (c - '0');
        }
        out = value;
        return true;
    };
    return toInt(b, brush) && toInt(p, plane);
}

bool IsTriggerBrushKey(std::string_view key)
{
    return StartsWith(key, "*trigger_brush_") || key == "*trigger_bounds_mins" || key == "*trigger_bounds_maxs";
}

// --- brush building ---------------------------------------------------------------------------------

struct Brush {
    double mins[3];
    double maxs[3];
    std::vector<Plane> nonAxial;
};

// Polytope vertices from all plane triples (planes are few: a trigger has at most a few dozen).
bool HullAabb(const std::vector<Plane>& planes, double mins[3], double maxs[3])
{
    bool any = false;
    const size_t count = planes.size();
    for (size_t i = 0; i + 2 < count; ++i) {
        for (size_t j = i + 1; j + 1 < count; ++j) {
            const double* a = planes[i].n;
            const double* b = planes[j].n;
            for (size_t k = j + 1; k < count; ++k) {
                const double* c = planes[k].n;
                const double det = a[0] * (b[1] * c[2] - b[2] * c[1]) - a[1] * (b[0] * c[2] - b[2] * c[0])
                    + a[2] * (b[0] * c[1] - b[1] * c[0]);
                if (std::fabs(det) < 1e-6)
                    continue;
                const double bc[3] = { b[1] * c[2] - b[2] * c[1], b[2] * c[0] - b[0] * c[2], b[0] * c[1] - b[1] * c[0] };
                const double ca[3] = { c[1] * a[2] - c[2] * a[1], c[2] * a[0] - c[0] * a[2], c[0] * a[1] - c[1] * a[0] };
                const double ab[3] = { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
                double x[3];
                for (int t = 0; t < 3; ++t)
                    x[t] = (planes[i].d * bc[t] + planes[j].d * ca[t] + planes[k].d * ab[t]) / det;
                bool inside = true;
                for (const Plane& p : planes) {
                    if (p.n[0] * x[0] + p.n[1] * x[1] + p.n[2] * x[2] > p.d + 0.05) {
                        inside = false;
                        break;
                    }
                }
                if (!inside)
                    continue;
                if (!any) {
                    for (int t = 0; t < 3; ++t)
                        mins[t] = maxs[t] = x[t];
                    any = true;
                }
                else {
                    for (int t = 0; t < 3; ++t) {
                        mins[t] = std::min(mins[t], x[t]);
                        maxs[t] = std::max(maxs[t], x[t]);
                    }
                }
            }
        }
    }
    return any;
}

// Splits axial planes (they become the record AABB, which R1 turns back into 6 sides) from the rest and
// checks the polytope is a real solid. Axial planes that are not tight are kept as they are: a redundant
// bounding plane does not change the intersection.
bool MakeBrush(const std::vector<Plane>& planes, Brush& brush)
{
    if (planes.size() < 4)
        return false;
    double hullMin[3], hullMax[3];
    if (!HullAabb(planes, hullMin, hullMax))
        return false;

    bool have[6] = { false, false, false, false, false, false };
    double axial[6] = { 0, 0, 0, 0, 0, 0 };
    brush.nonAxial.clear();
    for (const Plane& p : planes) {
        bool isAxial = false;
        for (int a = 0; a < 3 && !isAxial; ++a) {
            if (std::fabs(std::fabs(p.n[a]) - 1.0) >= 1e-4)
                continue;
            bool others = true;
            for (int b = 0; b < 3; ++b) {
                if (b != a && std::fabs(p.n[b]) >= 1e-4)
                    others = false;
            }
            if (!others)
                continue;
            const int side = 2 * a + (p.n[a] > 0 ? 1 : 0);  // 2a = -axis side, 2a + 1 = +axis side
            if (!have[side] || p.d < axial[side]) {
                axial[side] = p.d;
                have[side] = true;
            }
            isAxial = true;
        }
        if (!isAxial)
            brush.nonAxial.push_back(p);
    }
    for (int a = 0; a < 3; ++a) {
        brush.mins[a] = have[2 * a] ? -axial[2 * a] : hullMin[a];
        brush.maxs[a] = have[2 * a + 1] ? axial[2 * a + 1] : hullMax[a];
        if (!(brush.maxs[a] > brush.mins[a]))
            return false;
    }
    return brush.nonAxial.size() <= 255;
}

// --- BSP access -------------------------------------------------------------------------------------

struct BspView {
    const std::vector<uint8>* bytes = nullptr;
    rtech::bsp::HeaderDisk header{};

    bool Open(const std::vector<uint8>& bsp, std::string& why)
    {
        bytes = &bsp;
        if (bsp.size() < kHeaderSize) {
            why = "BSP smaller than its header";
            return false;
        }
        std::memcpy(&header, bsp.data(), sizeof(header));
        if (header.ident != kRBspIdent || header.version != kR1Version) {
            why = "not a converted R1 (rBSP 29) image";
            return false;
        }
        for (size_t i = 0; i < kBspLumpCount; ++i) {
            const rtech::bsp::LumpHeaderDisk& h = header.lumps[i];
            if (h.offset > bsp.size() || h.length > bsp.size() - h.offset) {
                why = "lump outside the file";
                return false;
            }
        }
        return true;
    }

    const uint8* Data(int lump) const { return bytes->data() + header.lumps[lump].offset; }
    size_t Size(int lump) const { return header.lumps[lump].length; }
};

template <typename T>
T ReadAt(const uint8* base, size_t index)
{
    T value;
    std::memcpy(&value, base + index * sizeof(T), sizeof(T));
    return value;
}

template <typename T>
void Append(std::vector<uint8>& lump, const T& record)
{
    const size_t at = lump.size();
    lump.resize(at + sizeof(T));
    std::memcpy(lump.data() + at, &record, sizeof(T));
}

std::vector<uint8> Copy(const BspView& view, int lump)
{
    return std::vector<uint8>(view.Data(lump), view.Data(lump) + view.Size(lump));
}

bool EqualsNoCase(std::string_view a, std::string_view b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    }
    return true;
}

// Index of the texdata entry whose material name is `name`, or -1.
int FindTexData(const BspView& view, std::string_view name)
{
    const size_t count = view.Size(kLumpTexDataOffsets) / 4;
    const size_t strings = view.Size(kLumpTexDataStrings);
    const char* data = reinterpret_cast<const char*>(view.Data(kLumpTexDataStrings));
    for (size_t i = 0; i < count; ++i) {
        const uint32 offset = ReadAt<uint32>(view.Data(kLumpTexDataOffsets), i);
        if (offset >= strings)
            continue;
        const size_t length = strnlen(data + offset, strings - offset);
        if (EqualsNoCase(std::string_view(data + offset, length), name))
            return static_cast<int>(i);
    }
    return -1;
}

int16 ClampS16(double v)
{
    return static_cast<int16>(std::max(-32768.0, std::min(32767.0, v)));
}

} // namespace

Result Bake(const std::vector<uint8>& bsp, const std::vector<std::string_view>& partitions)
{
    Result result;
    result.texts.reserve(partitions.size());
    for (const std::string_view text : partitions)
        result.texts.emplace_back(text);

    BspView view;
    std::string why;
    auto fail = [&](const std::string& reason) {
        result.baked = false;
        result.report.failure = reason;
        result.texts.clear();
        for (const std::string_view text : partitions)
            result.texts.emplace_back(text);
        for (auto& lump : result.lumps)
            lump.clear();
        return std::move(result);
    };

    // Which entities need a model? Scan first so a map without trigger brushes costs almost nothing.
    struct Planned {
        size_t partition;
        size_t block;
        std::vector<Brush> brushes;
        int texture;  // 0 trigger, 1 out of bounds, 2 capture point
    };
    std::vector<std::vector<EntityBlock>> scanned(partitions.size());
    std::vector<Planned> planned;
    for (size_t p = 0; p < partitions.size(); ++p) {
        if (!ScanEntities(partitions[p], scanned[p])) {
            return fail("entity text of partition " + std::to_string(p) + " is not balanced");
        }
        for (size_t b = 0; b < scanned[p].size(); ++b) {
            const EntityBlock& block = scanned[p][b];
            const Pair* classname = FindPair(block, "classname");
            if (!classname || !StartsWith(classname->value, "trigger_"))
                continue;
            if (!FindPair(block, "*trigger_bounds_mins"))
                continue;
            if (FindPair(block, "model")) {
                ++result.report.entitiesSkippedHasModel;
                continue;
            }

            std::map<int, std::map<int, Plane>> byBrush;
            for (const Pair& pair : block.pairs) {
                int brushIndex, planeIndex;
                if (!ParseBrushKey(pair.key, brushIndex, planeIndex))
                    continue;
                Plane plane;
                if (!ParsePlane(pair.value, plane))
                    continue;
                byBrush[brushIndex][planeIndex] = plane;
            }
            Planned plan;
            plan.partition = p;
            plan.block = b;
            plan.texture = classname->value == "trigger_out_of_bounds" ? 1 : (classname->value == "trigger_capture_point" ? 2 : 0);
            for (const auto& entry : byBrush) {
                std::vector<Plane> planes;
                for (const auto& planeEntry : entry.second)
                    planes.push_back(planeEntry.second);
                Brush brush;
                if (MakeBrush(planes, brush))
                    plan.brushes.push_back(std::move(brush));
            }
            if (plan.brushes.empty()) {
                ++result.report.entitiesSkippedNoBrush;
                continue;
            }
            planned.push_back(std::move(plan));
        }
    }
    if (planned.empty())
        return result;

    if (!view.Open(bsp, why))
        return fail(why);

    for (int lump : { kLumpPlanes, kLumpModels, kLumpGrid, kLumpCells, kLumpGeosets, kLumpGeosetBounds, kLumpUniqueContents,
             kLumpBrushes, kLumpSideOffsets, kLumpSideProps }) {
        if (!view.Size(lump))
            return fail("lump " + std::to_string(lump) + " is missing");
    }
    if (view.Size(kLumpGrid) != sizeof(rtech::bsp::GridDisk) || view.Size(kLumpPlanes) % sizeof(PlaneRecord)
        || view.Size(kLumpModels) % sizeof(rtech::bsp::ModelDisk) || view.Size(kLumpCells) % sizeof(rtech::bsp::GridCellDisk)
        || view.Size(kLumpGeosets) % sizeof(rtech::bsp::GeoSetDisk) || view.Size(kLumpGeosetBounds) % sizeof(rtech::bsp::Bounds16Disk)
        || view.Size(kLumpBrushes) % sizeof(BrushRecord) || view.Size(kLumpSideOffsets) % 2
        || view.Size(kLumpSideProps) % 2 || view.Size(kLumpUniqueContents) % 4)
        return fail("a collision lump has an unexpected size");

    const rtech::bsp::GridDisk grid = ReadAt<rtech::bsp::GridDisk>(view.Data(kLumpGrid), 0);
    const size_t modelCount = view.Size(kLumpModels) / sizeof(rtech::bsp::ModelDisk);
    const size_t brushCount = view.Size(kLumpBrushes) / sizeof(BrushRecord);
    const size_t geosetCount = view.Size(kLumpGeosets) / sizeof(rtech::bsp::GeoSetDisk);
    const size_t planeCount = view.Size(kLumpPlanes) / sizeof(PlaneRecord);
    const size_t offsetCount = view.Size(kLumpSideOffsets) / 2;
    const size_t propCount = view.Size(kLumpSideProps) / 2;
    if (modelCount == 0 || grid.firstBrushPlane < 0 || static_cast<size_t>(grid.firstBrushPlane) > planeCount)
        return fail("collision grid header is inconsistent");
    if (view.Size(kLumpCells) / sizeof(rtech::bsp::GridCellDisk) != static_cast<size_t>(grid.numCells[0]) * grid.numCells[1] + modelCount)
        return fail("collision cell count is not grid + models");
    if (view.Size(kLumpGeosetBounds) / sizeof(rtech::bsp::Bounds16Disk) != geosetCount)
        return fail("geoset and geoset bounds counts differ");
    if (propCount != 6 * brushCount + offsetCount)
        return fail("side property count is not 6 * brushes + side offsets");

    // Contents index of CONTENTS_SOLID (the value stock R1 trigger brushes use).
    std::vector<uint8> uniqueContents = Copy(view, kLumpUniqueContents);
    size_t contentsIndex = kMaxUniqueContents;
    const size_t contentsCount = uniqueContents.size() / 4;
    for (size_t i = 0; i < contentsCount; ++i) {
        if (ReadAt<uint32>(uniqueContents.data(), i) == kContentsSolid) {
            contentsIndex = i;
            break;
        }
    }
    bool contentsChanged = false;
    if (contentsIndex == kMaxUniqueContents) {
        if (contentsCount >= kMaxUniqueContents)
            return fail("unique contents table is full");
        Append(uniqueContents, kContentsSolid);
        contentsIndex = contentsCount;
        contentsChanged = true;
    }

    // Side textures: the tool materials stock R1 uses for these volumes, else texdata 0.
    int textureIds[3];
    const char* const textureNames[3] = { "TOOLS\\TOOLSTRIGGER", "TOOLS\\TOOLSOUT_OF_BOUNDS", "TOOLS\\TOOLSTRIGGER_CAPTUREPOINT" };
    for (int i = 0; i < 3; ++i) {
        textureIds[i] = FindTexData(view, textureNames[i]);
        if (textureIds[i] < 0)
            textureIds[i] = i == 0 ? 0 : textureIds[0];
        if (textureIds[i] >= 0x4000)
            textureIds[i] = 0;
    }

    std::vector<uint8> planes = Copy(view, kLumpPlanes);
    std::vector<uint8> models = Copy(view, kLumpModels);
    std::vector<uint8> cells = Copy(view, kLumpCells);
    std::vector<uint8> geosets = Copy(view, kLumpGeosets);
    std::vector<uint8> geosetBounds = Copy(view, kLumpGeosetBounds);
    std::vector<uint8> brushes = Copy(view, kLumpBrushes);
    std::vector<uint8> sideOffsets = Copy(view, kLumpSideOffsets);
    std::vector<uint8> sideProps = Copy(view, kLumpSideProps);

    // R1 reads a non-axial side as plane (firstBrushPlane + sideStart + k - offset). Every new plane is
    // appended in step with its offset entry, so one constant offset serves all of them. Pad both side
    // arrays (keeping props = 6 * brushes + offsets) when that constant would be negative.
    const int64 planeBase = static_cast<int64>(planeCount) - grid.firstBrushPlane;
    int64 offsetValue = static_cast<int64>(offsetCount) - planeBase;
    size_t padding = 0;
    if (offsetValue < 0) {
        padding = static_cast<size_t>(-offsetValue);
        offsetValue = 0;
    }
    if (offsetValue > 65535)
        return fail("side plane offset does not fit 16 bits");
    for (size_t i = 0; i < padding; ++i) {
        Append<uint16>(sideOffsets, 0);
        Append<uint16>(sideProps, 0);
    }

    size_t newBrushes = 0, newGeosets = 0;
    for (const Planned& plan : planned) {
        newBrushes += plan.brushes.size();
        newGeosets += plan.brushes.size();
    }
    if (brushCount + newBrushes > kMaxPoolIndex || geosetCount + newGeosets >= kMaxPoolIndex || modelCount + planned.size() >= 0x1000)
        return fail("brush, geoset or model index would overflow its 16 bit field");

    const rtech::bsp::ModelDisk lastModel = ReadAt<rtech::bsp::ModelDisk>(models.data(), modelCount - 1);
    const uint32 meshEnd = lastModel.firstMesh + lastModel.numMeshes;

    std::vector<std::vector<size_t>> modelOfBlock(partitions.size());
    for (size_t p = 0; p < partitions.size(); ++p)
        modelOfBlock[p].assign(scanned[p].size(), static_cast<size_t>(-1));

    Report& report = result.report;
    report.firstModel = static_cast<uint32>(modelCount);
    for (const Planned& plan : planned) {
        const size_t firstGeoset = geosets.size() / sizeof(rtech::bsp::GeoSetDisk);
        double extent[3] = { 0, 0, 0 };
        for (const Brush& brush : plan.brushes) {
            float origin[3], half[3];
            for (int a = 0; a < 3; ++a) {
                origin[a] = static_cast<float>((brush.mins[a] + brush.maxs[a]) * 0.5);
                half[a] = static_cast<float>((brush.maxs[a] - brush.mins[a]) * 0.5);
                extent[a] = std::max(extent[a], std::fabs(static_cast<double>(origin[a])) + half[a]);
            }
            const size_t brushIndex = brushes.size() / sizeof(BrushRecord);
            const size_t sideStart = sideOffsets.size() / 2;
            if (sideProps.size() / 2 != 6 * brushIndex + sideOffsets.size() / 2)
                return fail("internal side array accounting error");

            BrushRecord record{};
            std::memcpy(record.origin, origin, sizeof(origin));
            record.numNonAxial = static_cast<uint8>(brush.nonAxial.size());
            record.numNonAxialCopy = record.numNonAxial;
            record.index = static_cast<uint16>(brushIndex);
            std::memcpy(record.extents, half, sizeof(half));
            record.sideStart = static_cast<uint32>(sideStart);
            Append(brushes, record);

            const uint16 texture = static_cast<uint16>(textureIds[plan.texture]);
            for (int side = 0; side < 6; ++side)
                Append(sideProps, texture);
            for (const Plane& plane : brush.nonAxial) {
                PlaneRecord record2{};
                for (int a = 0; a < 3; ++a)
                    record2.normal[a] = static_cast<float>(plane.n[a]);
                record2.dist = static_cast<float>(plane.d);
                Append(planes, record2);
                Append(sideOffsets, static_cast<uint16>(offsetValue));
                Append(sideProps, texture);
                ++report.nonAxialPlanes;
            }

            rtech::bsp::GeoSetDisk geoset{};
            geoset.straddleGroup = 0;
            geoset.numPrimitives = 1;
            geoset.primitive = (static_cast<uint32>(brushIndex & 0x1FFFFF) << 8) | static_cast<uint32>(contentsIndex);
            Append(geosets, geoset);

            rtech::bsp::Bounds16Disk bounds{};
            for (int a = 0; a < 3; ++a)
                bounds.origin[a] = ClampS16(std::floor(origin[a] + 0.5));
            bounds.negCos = -32768;
            bounds.sin = 0;
            bounds.extents[0] = ClampS16(std::ceil(half[0]) + 1);
            bounds.extents[1] = ClampS16(std::ceil(half[1]) + 1);
            bounds.extents[2] = ClampS16(std::ceil(half[2]));
            Append(geosetBounds, bounds);
            ++report.brushes;
        }

        rtech::bsp::GridCellDisk cell{};
        cell.firstGeoSet = static_cast<uint16>(firstGeoset);
        cell.numGeoSets = static_cast<uint16>(plan.brushes.size());
        Append(cells, cell);

        rtech::bsp::ModelDisk model{};
        for (int a = 0; a < 3; ++a) {
            model.mins[a] = static_cast<float>(-extent[a]);
            model.maxs[a] = static_cast<float>(extent[a]);
        }
        model.firstMesh = meshEnd;
        model.numMeshes = 0;
        Append(models, model);

        modelOfBlock[plan.partition][plan.block] = modelCount + report.entitiesBaked;
        ++report.entitiesBaked;
    }
    report.modelsAdded = static_cast<uint32>(report.entitiesBaked);

    // Entity text: drop the R2 plane/bounds keys, reference the new model.
    for (size_t p = 0; p < partitions.size(); ++p) {
        const std::string_view text = partitions[p];
        std::string out;
        size_t cursor = 0;
        bool changed = false;
        for (size_t b = 0; b < scanned[p].size(); ++b) {
            if (modelOfBlock[p][b] == static_cast<size_t>(-1))
                continue;
            const EntityBlock& block = scanned[p][b];
            if (!changed) {
                out.reserve(text.size());
                changed = true;
            }
            for (const Pair& pair : block.pairs) {
                if (!IsTriggerBrushKey(pair.key))
                    continue;
                out.append(text.substr(cursor, pair.span.begin - cursor));
                cursor = pair.span.end;
            }
            out.append(text.substr(cursor, block.closeBrace - cursor));
            cursor = block.closeBrace;
            if (!out.empty() && out.back() != '\n')
                out.push_back('\n');
            out.append("\"model\" \"*");
            out.append(std::to_string(modelOfBlock[p][b]));
            out.append("\"\n");
        }
        if (changed) {
            out.append(text.substr(cursor));
            result.texts[p] = std::move(out);
        }
    }

    result.lumps[kLumpEntities] = std::vector<uint8>(result.texts[0].begin(), result.texts[0].end());
    result.lumps[kLumpPlanes] = std::move(planes);
    result.lumps[kLumpModels] = std::move(models);
    result.lumps[kLumpCells] = std::move(cells);
    result.lumps[kLumpGeosets] = std::move(geosets);
    result.lumps[kLumpGeosetBounds] = std::move(geosetBounds);
    result.lumps[kLumpBrushes] = std::move(brushes);
    result.lumps[kLumpSideOffsets] = std::move(sideOffsets);
    result.lumps[kLumpSideProps] = std::move(sideProps);
    if (contentsChanged)
        result.lumps[kLumpUniqueContents] = std::move(uniqueContents);
    result.baked = true;
    return result;
}

} // namespace r2port::trigger_brush
