//=============================================================================//
//
// Purpose: The clutter prop rule of -skipclutterprops (see staticprop_clutter_rule.h)
//
// Neighbours are found through a grid of the props' world bounds on X/Y;
// props that span more cells than CLUTTER_GRID_MAX_SPAN per axis (vistas,
// mountains) are tested against every candidate instead.
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/staticprop_clutter_rule.h"

constexpr double CLUTTER_GRID_CELL = 1024.0;
constexpr int CLUTTER_GRID_MAX_SPAN = 64;
// Keeps cell coordinates of any finite float inside int range.
constexpr double CLUTTER_GRID_COORD_LIMIT = 1.0e9;

struct ClutterCellEntry_t
{
	uint64 nKey;
	int nProp;
};

static int ClutterProps_CellCoord(const float flValue)
{
	const double flCell = std::floor(static_cast<double>(flValue) / CLUTTER_GRID_CELL);
	return static_cast<int>(std::clamp(flCell, -CLUTTER_GRID_COORD_LIMIT, CLUTTER_GRID_COORD_LIMIT));
}

static uint64 ClutterProps_CellKey(const int nX, const int nY)
{
	return (static_cast<uint64>(static_cast<uint32>(nX)) << 32) | static_cast<uint32>(nY);
}

static bool ClutterProps_Overlap(const ClutterProp_t& prop, const float vecLo[3], const float vecHi[3])
{
	for (int k = 0; k < 3; ++k)
	{
		if (prop.vecMins[k] > vecHi[k] || prop.vecMaxs[k] < vecLo[k])
			return false;
	}
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: Source AngleMatrix (mathlib), then the box's centre and extents
//          rotated and scaled
//-----------------------------------------------------------------------------
bool ClutterProps_WorldBounds(const float vecOrigin[3], const float vecAngles[3], const float flScale,
	const float vecModelMins[3], const float vecModelMaxs[3], float vecOutMins[3], float vecOutMaxs[3])
{
	constexpr double DEG_TO_RAD = 3.14159265358979323846 / 180.0;
	const double sp = std::sin(vecAngles[0] * DEG_TO_RAD), cp = std::cos(vecAngles[0] * DEG_TO_RAD);
	const double sy = std::sin(vecAngles[1] * DEG_TO_RAD), cy = std::cos(vecAngles[1] * DEG_TO_RAD);
	const double sr = std::sin(vecAngles[2] * DEG_TO_RAD), cr = std::cos(vecAngles[2] * DEG_TO_RAD);

	const double m[3][3] =
	{
		{ cp * cy, sr * sp * cy - cr * sy, cr * sp * cy + sr * sy },
		{ cp * sy, sr * sp * sy + cr * cy, cr * sp * sy - sr * cy },
		{ -sp,     sr * cp,                cr * cp },
	};

	double vecCentre[3], vecExtent[3];
	for (int j = 0; j < 3; ++j)
	{
		vecCentre[j] = (static_cast<double>(vecModelMins[j]) + vecModelMaxs[j]) * 0.5 * flScale;
		vecExtent[j] = std::fabs((static_cast<double>(vecModelMaxs[j]) - vecModelMins[j]) * 0.5 * flScale);
	}

	for (int i = 0; i < 3; ++i)
	{
		double flCentre = vecOrigin[i];
		double flExtent = 0.0;
		for (int j = 0; j < 3; ++j)
		{
			flCentre += m[i][j] * vecCentre[j];
			flExtent += std::fabs(m[i][j]) * vecExtent[j];
		}
		vecOutMins[i] = static_cast<float>(flCentre - flExtent);
		vecOutMaxs[i] = static_cast<float>(flCentre + flExtent);
		if (!std::isfinite(vecOutMins[i]) || !std::isfinite(vecOutMaxs[i]))
			return false;
	}
	return true;
}

int ClutterProps_Select(const std::vector<ClutterProp_t>& vProps, const float flMaxSize, const float flGap, std::vector<uint8>& vbSkip)
{
	const int nProps = static_cast<int>(vProps.size());
	vbSkip.assign(vProps.size(), 0);

	std::vector<ClutterCellEntry_t> vCells;
	std::vector<int> vLarge;
	vCells.reserve(vProps.size() * 2);

	for (int i = 0; i < nProps; ++i)
	{
		const ClutterProp_t& prop = vProps[i];
		if (!prop.bCounted)
			continue;

		const int nX0 = ClutterProps_CellCoord(prop.vecMins[0]), nX1 = ClutterProps_CellCoord(prop.vecMaxs[0]);
		const int nY0 = ClutterProps_CellCoord(prop.vecMins[1]), nY1 = ClutterProps_CellCoord(prop.vecMaxs[1]);
		if (static_cast<int64>(nX1) - nX0 >= CLUTTER_GRID_MAX_SPAN || static_cast<int64>(nY1) - nY0 >= CLUTTER_GRID_MAX_SPAN)
		{
			vLarge.push_back(i);
			continue;
		}

		for (int x = nX0; x <= nX1; ++x)
		{
			for (int y = nY0; y <= nY1; ++y)
				vCells.push_back({ ClutterProps_CellKey(x, y), i });
		}
	}

	std::sort(vCells.begin(), vCells.end(), [](const ClutterCellEntry_t& a, const ClutterCellEntry_t& b)
		{ return a.nKey < b.nKey || (a.nKey == b.nKey && a.nProp < b.nProp); });

	int nSkipped = 0;
	for (int i = 0; i < nProps; ++i)
	{
		const ClutterProp_t& prop = vProps[i];
		if (!prop.bCounted || !prop.bSolid)
			continue;

		const float flSize = (std::max)({ prop.vecMaxs[0] - prop.vecMins[0], prop.vecMaxs[1] - prop.vecMins[1], prop.vecMaxs[2] - prop.vecMins[2] });
		if (!(flSize < flMaxSize))
			continue;

		const float vecLo[3] = { prop.vecMins[0] - flGap, prop.vecMins[1] - flGap, prop.vecMins[2] - flGap };
		const float vecHi[3] = { prop.vecMaxs[0] + flGap, prop.vecMaxs[1] + flGap, prop.vecMaxs[2] + flGap };

		bool bTouches = false;
		for (const int j : vLarge)
		{
			if (j != i && ClutterProps_Overlap(vProps[j], vecLo, vecHi))
			{
				bTouches = true;
				break;
			}
		}

		const int nX0 = ClutterProps_CellCoord(vecLo[0]), nX1 = ClutterProps_CellCoord(vecHi[0]);
		const int nY0 = ClutterProps_CellCoord(vecLo[1]), nY1 = ClutterProps_CellCoord(vecHi[1]);
		for (int x = nX0; x <= nX1 && !bTouches; ++x)
		{
			for (int y = nY0; y <= nY1 && !bTouches; ++y)
			{
				const uint64 nKey = ClutterProps_CellKey(x, y);
				auto it = std::lower_bound(vCells.begin(), vCells.end(), nKey,
					[](const ClutterCellEntry_t& entry, const uint64 nValue) { return entry.nKey < nValue; });
				for (; it != vCells.end() && it->nKey == nKey; ++it)
				{
					if (it->nProp != i && ClutterProps_Overlap(vProps[it->nProp], vecLo, vecHi))
					{
						bTouches = true;
						break;
					}
				}
			}
		}

		if (!bTouches)
		{
			vbSkip[i] = 1;
			++nSkipped;
		}
	}
	return nSkipped;
}
