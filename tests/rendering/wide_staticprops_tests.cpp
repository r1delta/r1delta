//===========================================================================//
//
// Purpose: Unit tests for the 32-bit-wide static prop core
//          (src/engine/wide_staticprops_core.h): WPRP binary parser, tag
//          encoding, fade/LOD math, 4-plane SSE frustum culling, 256-bucket
//          distance gathering, and WideSolidBvh differential testing.
//
//===========================================================================//
#include "rendering_tests.h"
#include "tier0/platform.h"
#include "engine/wide_staticprops_core.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <immintrin.h>
#include <random>
#include <vector>

using namespace wide_props;

namespace
{

bool CheckWide(const bool bCond, const char* const pszName, int& nFailures)
{
	if (bCond)
		return true;

	++nFailures;
	std::printf("FAILED [wide_staticprops]: %s\n", pszName);
	return false;
}

std::vector<uint8> BuildSyntheticWProps(
	const uint32 nModels,
	const uint32 nProps,
	const uint32 nCells,
	const std::vector<WAabbNode_t>& cellNodes,
	const std::vector<uint32>& cellRefs,
	const std::vector<WAabbNode_t>& csmNodes,
	const std::vector<uint32>& csmRefs)
{
	WPropsHeader_t hdr{};
	hdr.magic = WPROPS_MAGIC;
	hdr.version = WPROPS_VERSION;
	hdr.numModels = nModels;
	hdr.numProps = nProps;
	hdr.numSolidProps = nProps / 2;
	hdr.numCells = nCells;
	hdr.numCellNodes = static_cast<uint32>(cellNodes.size());
	hdr.numCellRefs = static_cast<uint32>(cellRefs.size());
	hdr.numCsmNodes = static_cast<uint32>(csmNodes.size());
	hdr.numCsmRefs = static_cast<uint32>(csmRefs.size());
	hdr.sunDir[0] = 0.0f;
	hdr.sunDir[1] = 0.0f;
	hdr.sunDir[2] = -1.0f;

	std::vector<uint8> blob;
	auto append = [&](const void* p, const size_t n) {
		const auto* b = static_cast<const uint8*>(p);
		blob.insert(blob.end(), b, b + n);
	};

	append(&hdr, sizeof(hdr));
	std::vector<char> names(static_cast<size_t>(nModels) * WPROPS_MODEL_NAME_BYTES, '\0');
	for (uint32 m = 0; m < nModels; ++m)
		snprintf(&names[static_cast<size_t>(m) * WPROPS_MODEL_NAME_BYTES], WPROPS_MODEL_NAME_BYTES, "models/r5/test_%u.mdl", m);
	append(names.data(), names.size());

	std::vector<WPropRecord_t> recs(nProps);
	std::vector<WPropBounds_t> bounds(nProps);
	for (uint32 i = 0; i < nProps; ++i)
	{
		recs[i].origin[0] = static_cast<float>(i) * 10.0f;
		recs[i].scale = 1.0f;
		recs[i].modelIndex = static_cast<uint16>(i % (std::max)(1u, nModels));
		recs[i].flags = 0x04;
		recs[i].solid = (i & 1u) ? 6u : 0u;
		recs[i].diffuse[0] = recs[i].diffuse[1] = recs[i].diffuse[2] = recs[i].diffuse[3] = 255;

		bounds[i].mins[0] = recs[i].origin[0] - 8.0f;
		bounds[i].mins[1] = -8.0f;
		bounds[i].mins[2] = -8.0f;
		bounds[i].maxs[0] = recs[i].origin[0] + 8.0f;
		bounds[i].maxs[1] = 8.0f;
		bounds[i].maxs[2] = 8.0f;
	}
	if (!recs.empty())
		append(recs.data(), recs.size() * sizeof(WPropRecord_t));
	if (!bounds.empty())
		append(bounds.data(), bounds.size() * sizeof(WPropBounds_t));
	if (!cellNodes.empty())
		append(cellNodes.data(), cellNodes.size() * sizeof(WAabbNode_t));
	if (!cellRefs.empty())
		append(cellRefs.data(), cellRefs.size() * sizeof(uint32));
	if (!csmNodes.empty())
		append(csmNodes.data(), csmNodes.size() * sizeof(WAabbNode_t));
	if (!csmRefs.empty())
		append(csmRefs.data(), csmRefs.size() * sizeof(uint32));
	return blob;
}

void TestParseWProps(int& nFailures)
{
	WAabbNode_t cellRoot{};
	cellRoot.mins[0] = -100.0f; cellRoot.mins[1] = -100.0f; cellRoot.mins[2] = -100.0f;
	cellRoot.maxs[0] = 200.0f;  cellRoot.maxs[1] = 100.0f;  cellRoot.maxs[2] = 100.0f;
	cellRoot.firstRef = 0;
	cellRoot.numRefs = 4;
	cellRoot.totalRefs = 4;

	WAabbNode_t csmRoot = cellRoot;
	csmRoot.numRefs = 2;
	csmRoot.totalRefs = 2;

	const std::vector<uint32> cellRefs = { 0, 1, 2, 3 };
	const std::vector<uint32> csmRefs = { 1, 3 };
	auto valid = BuildSyntheticWProps(2, 4, 1, { cellRoot }, cellRefs, { csmRoot }, csmRefs);

	WPropsView_t view{};
	const char* pszErr = nullptr;
	CheckWide(ParseWProps(valid.data(), valid.size(), view, &pszErr), "ParseWProps accepts valid WPRP blob", nFailures);
	CheckWide(view.header.numProps == 4 && view.header.numModels == 2 && view.header.numCells == 1, "ParseWProps header counts match", nFailures);
	CheckWide(strcmp(view.modelNames + WPROPS_MODEL_NAME_BYTES, "models/r5/test_1.mdl") == 0, "ParseWProps model name table aligned", nFailures);
	CheckWide(view.props[3].modelIndex == 1 && view.csmRefs[1] == 3, "ParseWProps prop and CSM sections match", nFailures);

	// Bad magic
	auto badMagic = valid;
	badMagic[0] ^= 0xFF;
	CheckWide(!ParseWProps(badMagic.data(), badMagic.size(), view, &pszErr), "ParseWProps rejects bad magic", nFailures);

	// Bad version
	auto badVer = valid;
	uint32 v2 = 2;
	memcpy(badVer.data() + 4, &v2, 4);
	CheckWide(!ParseWProps(badVer.data(), badVer.size(), view, &pszErr), "ParseWProps rejects unsupported version", nFailures);

	// Truncated & trailing bytes
	CheckWide(!ParseWProps(valid.data(), valid.size() - 1, view, &pszErr), "ParseWProps rejects truncated blob", nFailures);
	auto extra = valid;
	extra.push_back(0);
	CheckWide(!ParseWProps(extra.data(), extra.size(), view, &pszErr), "ParseWProps rejects extra trailing bytes", nFailures);

	// Out-of-range prop modelIndex
	auto badModel = valid;
	const size_t prop0ModelOff = sizeof(WPropsHeader_t) + 2 * WPROPS_MODEL_NAME_BYTES + offsetof(WPropRecord_t, modelIndex);
	uint16 oobModel = 2;
	memcpy(badModel.data() + prop0ModelOff, &oobModel, 2);
	CheckWide(!ParseWProps(badModel.data(), badModel.size(), view, &pszErr), "ParseWProps rejects out-of-range modelIndex", nFailures);

	// Out-of-range cell ref
	auto badRef = BuildSyntheticWProps(2, 4, 1, { cellRoot }, { 0, 1, 2, 99 }, { csmRoot }, csmRefs);
	CheckWide(!ParseWProps(badRef.data(), badRef.size(), view, &pszErr), "ParseWProps rejects out-of-range cell ref", nFailures);

	// Out-of-range child node
	WAabbNode_t badChildNode = cellRoot;
	badChildNode.firstChild = 1;
	badChildNode.numChildren = 1;
	auto badChild = BuildSyntheticWProps(2, 4, 1, { badChildNode }, cellRefs, { csmRoot }, csmRefs);
	CheckWide(!ParseWProps(badChild.data(), badChild.size(), view, &pszErr), "ParseWProps rejects out-of-range child node", nFailures);

	// Over WPROPS_MAX_PROPS
	auto tooMany = valid;
	uint32 hugeProps = WPROPS_MAX_PROPS + 1;
	memcpy(tooMany.data() + offsetof(WPropsHeader_t, numProps), &hugeProps, 4);
	CheckWide(!ParseWProps(tooMany.data(), tooMany.size(), view, &pszErr), "ParseWProps rejects > WPROPS_MAX_PROPS", nFailures);
}

void TestTagsFadeLodFrustumGather(int& nFailures)
{
	// Tag encoding must never collide with native 0x40000000 or normal entities.
	const uint32 tag0 = MakeWidePropTag(0);
	const uint32 tagBig = MakeWidePropTag(250000);
	CheckWide(IsWidePropTag(tag0) && DecodeWidePropTag(tag0) == 0, "wide tag roundtrip index 0", nFailures);
	CheckWide(IsWidePropTag(tagBig) && DecodeWidePropTag(tagBig) == 250000, "wide tag roundtrip index 250000", nFailures);
	CheckWide(!IsWidePropTag(0x40000000u | 123u), "native static prop tag not misclassified as wide", nFailures);
	CheckWide(!IsWidePropTag(0xFFFFFFFFu), "invalid ehandle not misclassified as wide", nFailures);
	CheckWide(!IsWidePropTag(0x00010042u), "normal entity handle not misclassified as wide", nFailures);

	// Fade math (fadeDist = 1000, fadeDistSq = 1e6, fadeRangeFraction = 0.25 -> full fade at 1250 -> 1.5625e6)
	float flAlpha = -1.0f;
	uint8 nFading = 255;
	CheckWide(ComputePropFade(500.0f * 500.0f, 1.0f, 1e6f, 0.25f, flAlpha, nFading) && nFading == 0 && flAlpha == 1.0f,
		"ComputePropFade fully opaque below fadeDist", nFailures);
	CheckWide(ComputePropFade(1125.0f * 1125.0f, 1.0f, 1e6f, 0.25f, flAlpha, nFading) && nFading == 1 && flAlpha > 0.4f && flAlpha < 0.6f,
		"ComputePropFade smoothly ramps alpha in fade band", nFailures);
	CheckWide(!ComputePropFade(1260.0f * 1260.0f, 1.0f, 1e6f, 0.25f, flAlpha, nFading),
		"ComputePropFade culls past fade end", nFailures);
	CheckWide(!ComputePropFade(10.0f, 1.0f, -1.0f, 0.25f, flAlpha, nFading),
		"ComputePropFade culls negative fadeDistSq", nFailures);

	// LOD selection
	const float lodSteps[8] = { 100.0f, 400.0f, 1600.0f, FLT_MAX, FLT_MAX, FLT_MAX, FLT_MAX, FLT_MAX };
	CheckWide(SelectPropLod(50.0f, lodSteps, 0, 4) == 0, "SelectPropLod picks LOD 0 near", nFailures);
	CheckWide(SelectPropLod(250.0f, lodSteps, 0, 4) == 1, "SelectPropLod picks LOD 1 mid", nFailures);
	CheckWide(SelectPropLod(900.0f, lodSteps, 0, 4) == 2, "SelectPropLod picks LOD 2 far", nFailures);
	CheckWide(SelectPropLod(5000.0f, lodSteps, 0, 4) == 3, "SelectPropLod picks coarsest LOD very far", nFailures);
	CheckWide(SelectPropLod(50.0f, lodSteps, 2, 4) == 2, "SelectPropLod respects rootLod floor", nFailures);

	// 4-plane SSE frustum classifier: camera at origin looking along +X with 90-degree FOV (planes +-45 deg)
	const __m128 vOrig = _mm_setr_ps(0.0f, 0.0f, 0.0f, 0.0f);
	const __m128 planes[4] = {
		_mm_setr_ps(1.0f,  1.0f,  0.0f, 0.0f), // left  (x + y >= 0)
		_mm_setr_ps(1.0f, -1.0f,  0.0f, 0.0f), // right (x - y >= 0)
		_mm_setr_ps(1.0f,  0.0f,  1.0f, 0.0f), // bottom(x + z >= 0)
		_mm_setr_ps(1.0f,  0.0f, -1.0f, 0.0f), // top   (x - z >= 0)
	};
	const float boxInMin[3] = { 50.0f, -10.0f, -10.0f };
	const float boxInMax[3] = { 60.0f,  10.0f,  10.0f };
	const float boxStraddleMin[3] = { 10.0f,  5.0f, -2.0f };
	const float boxStraddleMax[3] = { 20.0f, 25.0f,  2.0f };
	const float boxOutMin[3] = { 10.0f, 50.0f, -2.0f };
	const float boxOutMax[3] = { 20.0f, 60.0f,  2.0f };
	const float boxBehindMin[3] = { -50.0f, -5.0f, -5.0f };
	const float boxBehindMax[3] = { -10.0f,  5.0f,  5.0f };
	CheckWide(ClassifyBox4Planes(vOrig, planes, boxInMin, boxInMax) == 2, "ClassifyBox4Planes fully inside returns 2", nFailures);
	CheckWide(ClassifyBox4Planes(vOrig, planes, boxStraddleMin, boxStraddleMax) == 1, "ClassifyBox4Planes partial returns 1", nFailures);
	CheckWide(ClassifyBox4Planes(vOrig, planes, boxOutMin, boxOutMax) == 0, "ClassifyBox4Planes outside side returns 0", nFailures);
	CheckWide(ClassifyBox4Planes(vOrig, planes, boxBehindMin, boxBehindMax) == 0, "ClassifyBox4Planes behind camera returns 0", nFailures);

	// 256-bucket gather
	std::vector<GatherCandidate_t> cands;
	for (uint32 i = 0; i < 1000; ++i)
	{
		// Deliberately reversed distance vs propIndex so near props have large indices.
		cands.push_back({ i, static_cast<float>(1000 - i), static_cast<float>(1000 - i) });
	}
	GatherScratch_t scratch;
	std::vector<uint32> selected;
	GatherBucketedProps(cands, 100, 1000.0f, scratch, selected);
	CheckWide(selected.size() == 100, "GatherBucketedProps respects exact budget", nFailures);
	CheckWide(std::is_sorted(selected.begin(), selected.end()), "GatherBucketedProps outputs ascending prop indices", nFailures);
	CheckWide(selected.front() >= 890u && selected.back() == 999u, "GatherBucketedProps prioritizes closest buckets", nFailures);

	GatherBucketedProps(cands, 0, 1000.0f, scratch, selected);
	CheckWide(selected.size() == 1000 && selected.front() == 0 && selected.back() == 999,
		"GatherBucketedProps unlimited budget keeps all props sorted", nFailures);
}

void TestWideSolidBvh(int& nFailures)
{
	std::mt19937 rng(0xC0111D3u);
	std::uniform_real_distribution<float> posDist(-10000.0f, 10000.0f);
	std::uniform_real_distribution<float> extDist(1.0f, 250.0f);

	constexpr uint32 kNumBoxes = 2000;
	std::vector<WPropBounds_t> boxes(kNumBoxes);
	for (uint32 i = 0; i < kNumBoxes; ++i)
	{
		if (i < 32)
		{
			// Coincident centroids stress test (forces index-midpoint split)
			boxes[i].mins[0] = -10.0f; boxes[i].mins[1] = -10.0f; boxes[i].mins[2] = -10.0f;
			boxes[i].maxs[0] =  10.0f; boxes[i].maxs[1] =  10.0f; boxes[i].maxs[2] =  10.0f;
		}
		else
		{
			const float cx = posDist(rng);
			const float cy = posDist(rng);
			const float cz = posDist(rng);
			const float ex = extDist(rng);
			const float ey = extDist(rng);
			const float ez = extDist(rng);
			boxes[i].mins[0] = cx - ex; boxes[i].mins[1] = cy - ey; boxes[i].mins[2] = cz - ez;
			boxes[i].maxs[0] = cx + ex; boxes[i].maxs[1] = cy + ey; boxes[i].maxs[2] = cz + ez;
		}
	}

	WideSolidBvh bvh;
	bvh.Build(boxes.data(), kNumBoxes);
	CheckWide(!bvh.Empty() && bvh.ItemCount() == kNumBoxes, "WideSolidBvh built all 2000 items", nFailures);

	// 1. Box queries vs brute force
	bool bBoxOk = true;
	for (int q = 0; q < 100; ++q)
	{
		const float cx = (q == 0) ? 0.0f : posDist(rng);
		const float cy = (q == 0) ? 0.0f : posDist(rng);
		const float cz = (q == 0) ? 0.0f : posDist(rng);
		const float qMin[3] = { cx - 400.0f, cy - 400.0f, cz - 400.0f };
		const float qMax[3] = { cx + 400.0f, cy + 400.0f, cz + 400.0f };

		std::vector<uint32> got, expected;
		bvh.QueryBox(qMin, qMax, [&](uint32 idx) { got.push_back(idx); return true; });
		for (uint32 i = 0; i < kNumBoxes; ++i)
			if (WideSolidBvh::OverlapAabb(boxes[i].mins, boxes[i].maxs, qMin, qMax))
				expected.push_back(i);
		std::sort(got.begin(), got.end());
		if (got != expected)
		{
			bBoxOk = false;
			break;
		}
	}
	CheckWide(bBoxOk, "WideSolidBvh QueryBox matches brute force across 100 queries", nFailures);

	// 2. Sphere queries vs brute force
	bool bSphereOk = true;
	for (int q = 0; q < 100; ++q)
	{
		const float c[3] = { posDist(rng), posDist(rng), posDist(rng) };
		const float r = 600.0f;
		const float r2 = r * r;

		std::vector<uint32> got, expected;
		bvh.QuerySphere(c, r, [&](uint32 idx) { got.push_back(idx); return true; });
		for (uint32 i = 0; i < kNumBoxes; ++i)
			if (WideSolidBvh::DistSqPointAabb(c, boxes[i].mins, boxes[i].maxs) <= r2)
				expected.push_back(i);
		std::sort(got.begin(), got.end());
		if (got != expected)
		{
			bSphereOk = false;
			break;
		}
	}
	CheckWide(bSphereOk, "WideSolidBvh QuerySphere matches brute force across 100 queries", nFailures);

	// 3. Swept ray / hull queries vs brute force (including axis-parallel rays)
	bool bRayOk = true;
	for (int q = 0; q < 100; ++q)
	{
		const float start[3] = { posDist(rng), posDist(rng), posDist(rng) };
		float delta[3] = { posDist(rng) * 0.5f, posDist(rng) * 0.5f, posDist(rng) * 0.5f };
		if (q % 10 == 0)
			delta[q % 3] = 0.0f; // axis-parallel test
		const float ext[3] = { (q & 1) ? 16.0f : 0.0f, (q & 1) ? 16.0f : 0.0f, (q & 1) ? 36.0f : 0.0f };
		const bool bSwept = (q != 5);

		std::vector<uint32> got, expected;
		bvh.QueryRay(start, delta, ext, bSwept, [&](uint32 idx) { got.push_back(idx); return true; });

		if (!bSwept)
		{
			const float qMin[3] = { start[0] - ext[0], start[1] - ext[1], start[2] - ext[2] };
			const float qMax[3] = { start[0] + ext[0], start[1] + ext[1], start[2] + ext[2] };
			for (uint32 i = 0; i < kNumBoxes; ++i)
				if (WideSolidBvh::OverlapAabb(boxes[i].mins, boxes[i].maxs, qMin, qMax))
					expected.push_back(i);
		}
		else
		{
			float invDir[3];
			for (int a = 0; a < 3; ++a)
				invDir[a] = (std::fabs(delta[a]) > 1e-12f) ? (1.0f / delta[a]) : std::numeric_limits<float>::infinity();
			for (uint32 i = 0; i < kNumBoxes; ++i)
				if (WideSolidBvh::IntersectRayInflatedAabb(start, delta, invDir, ext, boxes[i].mins, boxes[i].maxs))
					expected.push_back(i);
		}
		std::sort(got.begin(), got.end());
		if (got != expected)
		{
			bRayOk = false;
			break;
		}
	}
	CheckWide(bRayOk, "WideSolidBvh QueryRay (swept/unswept/axis-parallel) matches brute force across 100 queries", nFailures);

	// 4. Point query & early-stop callback on coincident boxes
	const float origin[3] = { 0.0f, 0.0f, 0.0f };
	uint32 nVisited = 0;
	const bool bCompleted = bvh.QueryPoint(origin, [&](uint32) {
		++nVisited;
		return nVisited < 5;
	});
	CheckWide(!bCompleted && nVisited == 5, "WideSolidBvh early-stop halts immediately when callback returns false", nFailures);
}

} // namespace

int RunWideStaticPropsTests()
{
	int nFailures = 0;
	TestParseWProps(nFailures);
	TestTagsFadeLodFrustumGather(nFailures);
	TestWideSolidBvh(nFailures);

	if (nFailures == 0)
		std::printf("wide_staticprops tests passed\n");
	return nFailures;
}
