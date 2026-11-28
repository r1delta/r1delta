//=============================================================================//
//
// Purpose: Pixel-font debug overlay of the watermark (delta_watermark 2).
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/delta_version.h"
#include "game/client/overlay_pixelfont.h"
#include "game/client/overlay_profiler.h"
#include "game/client/overlay_debug.h"

#include <algorithm>
#include <chrono>

#include "common/timeconstants.h"

constexpr double PI = 3.14159265358979323846;

// Lagometer: the last 512 painted frames, 5 pixels per millisecond
// (Minecraft 1.0 divides nanoseconds by 200000), a 60 fps target line.
constexpr size_t LAGOMETER_SAMPLES = 512;
constexpr int LAGOMETER_TALL = 170;
constexpr double LAGOMETER_TARGET_FRAME_MS = 1000.0 / 60.0;
constexpr double LAGOMETER_PIXELS_PER_MS = 5.0;

// Profiler pie.
constexpr int PIE_RADIUS_UNITS = 40;
constexpr int PIE_MARGIN_UNITS = 10;
constexpr double PIE_VERTICAL_SCALE = 0.42;
constexpr size_t PIE_MAX_LEGEND_ENTRIES = 8;
constexpr int PIE_REORDER_HYSTERESIS_TENTHS = 20;

constexpr size_t MEGABYTE = 1024 * 1024;

static std::array<double, LAGOMETER_SAMPLES> s_FrameTimesMs{};
static size_t s_nFrameTimeWriteIndex = 0;
static double s_flLastPaintTime = 0.0;
static size_t s_nPrivateWorkingSetHighWater = 0;
static bool s_bPieOrderInitialized = false;

static double DebugOverlay_Now()
{
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

//-----------------------------------------------------------------------------
// FPS panel text parsing
//-----------------------------------------------------------------------------
static char* DebugOverlay_TrimLine(char* pszText)
{
	while (*pszText == ' ' || *pszText == '\t' || *pszText == '\r' || *pszText == '\n')
		++pszText;

	char* pszEnd = pszText + strlen(pszText);

	while (pszEnd > pszText && (pszEnd[-1] == ' ' || pszEnd[-1] == '\t' || pszEnd[-1] == '\r' || pszEnd[-1] == '\n'))
		*--pszEnd = '\0';

	return pszText;
}

// "60fps" -> "60 fps".
static void DebugOverlay_NormalizeFpsHeader(const char* pszLine, char* pszOut, const size_t nOutSize)
{
	const size_t nLen = strlen(pszLine);

	if (nLen >= 4 && !_stricmp(pszLine + nLen - 3, "fps") && pszLine[nLen - 4] != ' ')
		snprintf(pszOut, nOutSize, "%.*s fps", static_cast<int>(nLen - 3), pszLine);
	else
		snprintf(pszOut, nOutSize, "%s", pszLine);
}

static bool DebugOverlay_ParseClientDelayTicks(const char* pszLine, int& nTicks)
{
	if (_strnicmp(pszLine, "CL_Frames", 9) && _strnicmp(pszLine, "CL Frames", 9))
		return false;

	const char* pszCursor = pszLine + 9;

	while (*pszCursor == ' ' || *pszCursor == '\t')
		++pszCursor;

	if (*pszCursor != ':')
		return false;

	char* pszEnd = nullptr;
	const long nValue = strtol(pszCursor + 1, &pszEnd, 10);

	if (pszEnd == pszCursor + 1)
		return false;

	nTicks = static_cast<int>(nValue);
	return true;
}

static bool DebugOverlay_ParseShowPos(const char* pszLine, float& x, float& y, float& z)
{
	if (_strnicmp(pszLine, "pos:", 4))
		return false;

	return sscanf_s(pszLine + 4, "%f %f %f", &x, &y, &z) == 3;
}

static bool DebugOverlay_IsShowPosLine(const char* pszLine)
{
	return !_strnicmp(pszLine, "name:", 5) || !_strnicmp(pszLine, "pos:", 4) ||
		!_strnicmp(pszLine, "ang:", 4) || !_strnicmp(pszLine, "vel:", 4);
}

// Splits the captured text into trimmed, non-empty lines.
static std::vector<std::string> DebugOverlay_SplitLines(const std::string& svText)
{
	std::vector<std::string> lines;
	std::string svCopy(svText);
	char* pszContext = nullptr;

	for (char* pszLine = strtok_s(svCopy.data(), "\n", &pszContext); pszLine; pszLine = strtok_s(nullptr, "\n", &pszContext))
	{
		const char* const pszTrimmed = DebugOverlay_TrimLine(pszLine);

		if (*pszTrimmed)
			lines.emplace_back(pszTrimmed);
	}

	return lines;
}

//-----------------------------------------------------------------------------
// Purpose: frame time graph, bottom left
//-----------------------------------------------------------------------------
static void DebugOverlay_DrawLagometer(vgui::ISurface* const pSurface, const int x, const int y, const int nWide, const int nTall)
{
	const int nTargetTall = static_cast<int>(LAGOMETER_TARGET_FRAME_MS * LAGOMETER_PIXELS_PER_MS + 0.5);
	const int nBottom = y + nTall;
	const int nTargetY = nBottom - nTargetTall;
	const int nSecondTargetY = nBottom - nTargetTall * 2;

	pSurface->DrawSetColor(0, 0, 0, 32);
	pSurface->DrawFilledRect(x, std::max(y, nTargetY), x + nWide, nBottom);
	pSurface->DrawSetColor(32, 0, 0, 32);
	pSurface->DrawFilledRect(x, std::max(y, nSecondTargetY), x + nWide, std::max(y, nTargetY));

	const int nCount = static_cast<int>(std::min(s_FrameTimesMs.size(), static_cast<size_t>(std::max(0, nWide))));
	const auto sampleAt = [nCount](const int i) {
		return s_FrameTimesMs[(s_nFrameTimeWriteIndex + s_FrameTimesMs.size() - nCount + i) % s_FrameTimesMs.size()];
	};

	double flAverageMs = 0.0;
	int nAverageCount = 0;

	for (int i = 0; i < nCount; i++)
	{
		if (sampleAt(i) > 0.0)
		{
			flAverageMs += sampleAt(i);
			++nAverageCount;
		}
	}

	if (nAverageCount > 0)
	{
		flAverageMs /= nAverageCount;
		const int nAverageTall = std::min(nTall, std::max(1, static_cast<int>(flAverageMs * LAGOMETER_PIXELS_PER_MS + 0.5)));
		pSurface->DrawSetColor(64, 0, 0, 32);
		pSurface->DrawFilledRect(x, nBottom - nAverageTall, x + nWide, nBottom);
	}

	for (int i = 0; i < nCount; i++)
	{
		const double flMs = sampleAt(i);

		if (flMs <= 0.0)
			continue;

		int nFaded = (i * 255) / std::max(1, nCount);
		nFaded = (nFaded * nFaded) / 255;
		nFaded = (nFaded * nFaded) / 255;

		const int nBarTall = std::min(nTall, std::max(1, static_cast<int>(flMs * LAGOMETER_PIXELS_PER_MS + 0.5)));

		if (flMs > LAGOMETER_TARGET_FRAME_MS)
			pSurface->DrawSetColor(nFaded, 0, 0, 255);
		else
			pSurface->DrawSetColor(0, nFaded, 0, 255);

		pSurface->DrawLine(x + i, nBottom - nBarTall, x + i, nBottom);
	}
}

static int DebugOverlay_PercentTenths(const double flMs, const double flTotalMs)
{
	if (flTotalMs <= 0.001)
		return 0;

	return static_cast<int>((std::max(0.0, flMs) * 1000.0) / flTotalMs + 0.5);
}

//-----------------------------------------------------------------------------
// Purpose: profiler pie with legend, bottom right
//-----------------------------------------------------------------------------
static void DebugOverlay_DrawProfilerPie(vgui::ISurface* const pSurface, int x, int y, const int nRadius, const int nUnit)
{
	std::vector<OverlayProfilerEntry_t>& entries = OverlayProfiler_UpdateDisplaySamples();

	double flTotalMs = 0.0;

	for (const OverlayProfilerEntry_t& entry : entries)
		flTotalMs += std::max(0.0, entry.m_flRenderMs);

	if (flTotalMs <= 0.001)
		return;

	std::vector<OverlayProfilerEntry_t*> sorted;
	sorted.reserve(entries.size());

	for (OverlayProfilerEntry_t& entry : entries)
		sorted.push_back(&entry);

	if (!s_bPieOrderInitialized)
	{
		std::sort(sorted.begin(), sorted.end(), [flTotalMs](const OverlayProfilerEntry_t* lhs, const OverlayProfilerEntry_t* rhs) {
			const int nLhs = DebugOverlay_PercentTenths(lhs->m_flRenderMs, flTotalMs);
			const int nRhs = DebugOverlay_PercentTenths(rhs->m_flRenderMs, flTotalMs);
			return nLhs != nRhs ? nLhs > nRhs : _stricmp(lhs->m_pszName, rhs->m_pszName) < 0;
		});
		s_bPieOrderInitialized = true;
	}
	else
	{
		std::sort(sorted.begin(), sorted.end(), [](const OverlayProfilerEntry_t* lhs, const OverlayProfilerEntry_t* rhs) {
			return lhs->m_nDisplayOrder != rhs->m_nDisplayOrder ? lhs->m_nDisplayOrder < rhs->m_nDisplayOrder
				: _stricmp(lhs->m_pszName, rhs->m_pszName) < 0;
		});

		// Moves an entry up only when it is clearly larger, so the order does
		// not flicker between frames.
		for (bool bSwapped = true; bSwapped;)
		{
			bSwapped = false;

			for (size_t i = 1; i < sorted.size(); i++)
			{
				if (DebugOverlay_PercentTenths(sorted[i]->m_flRenderMs, flTotalMs) >
					DebugOverlay_PercentTenths(sorted[i - 1]->m_flRenderMs, flTotalMs) + PIE_REORDER_HYSTERESIS_TENTHS)
				{
					std::swap(sorted[i - 1], sorted[i]);
					bSwapped = true;
				}
			}
		}
	}

	for (size_t i = 0; i < sorted.size(); i++)
		sorted[i]->m_nDisplayOrder = static_cast<int>(i);

	std::vector<const OverlayProfilerEntry_t*> legend;

	for (const OverlayProfilerEntry_t* const pEntry : sorted)
	{
		if (DebugOverlay_PercentTenths(pEntry->m_flRenderMs, flTotalMs) <= 0)
			continue;

		legend.push_back(pEntry);

		if (legend.size() >= PIE_MAX_LEGEND_ENTRIES)
			break;
	}

	int nScreenWide = 0, nScreenTall = 0;
	pSurface->GetScreenSize(nScreenWide, nScreenTall);

	const int nLegendPitch = PIXELFONT_LINE_PITCH * nUnit;
	const int nSideOffset = 8 * nUnit;

	int nMaxNameWide = PixelFont_MeasureText(pSurface, nUnit, "root");

	for (const OverlayProfilerEntry_t* const pEntry : legend)
		nMaxNameWide = std::max(nMaxNameWide, PixelFont_MeasureText(pSurface, nUnit, pEntry->m_pszName));

	const int nPercentWide = PixelFont_MeasureText(pSurface, nUnit, "100.00%");
	const int nRight = std::min(nScreenWide - 2 * nUnit, x + static_cast<int>(nRadius * 1.1) + 8 * nUnit);
	const int nMinPanelWide = static_cast<int>(nRadius * 2.2) + 16 * nUnit;
	const int nLegendPanelWide = nMaxNameWide + nPercentWide + 10 * nUnit + 8 * nUnit;
	const int nLeft = std::max(0, nRight - std::max(nMinPanelWide, nLegendPanelWide));
	x = (nLeft + nRight) / 2;

	const int nLegendLeft = nLeft + 4 * nUnit;
	const int nLegendRight = nRight - 4 * nUnit;
	const int nLegendRows = static_cast<int>(legend.size()) + 1;
	const auto bottomFor = [&](const int nCenterY) {
		const int nLegendTop = nCenterY + static_cast<int>(nRadius * 0.5) + 20 * nUnit;
		return std::max(nCenterY + static_cast<int>(nRadius * 1.55), nLegendTop + nLegendRows * nLegendPitch + 4 * nUnit);
	};

	if (bottomFor(y) > nScreenTall - 2 * nUnit)
		y -= bottomFor(y) - (nScreenTall - 2 * nUnit);

	const int nTop = y - static_cast<int>(nRadius * 0.52) - 16 * nUnit;
	const int nLegendTop = y + static_cast<int>(nRadius * 0.5) + 20 * nUnit;
	const int nBottom = bottomFor(y);

	pSurface->DrawSetColor(0, 0, 0, 200);
	pSurface->DrawFilledRect(nLeft, nTop, nRight, nBottom);

	const auto ellipseX = [&](const double flPercent) {
		return x + static_cast<int>(std::sin(flPercent * PI * 2.0 / 100.0) * nRadius);
	};
	const auto ellipseY = [&](const double flPercent) {
		return y - static_cast<int>(std::cos(flPercent * PI * 2.0 / 100.0) * nRadius * PIE_VERTICAL_SCALE);
	};

	// Top faces.
	double flStart = 0.0;

	for (const OverlayProfilerEntry_t* const pEntry : sorted)
	{
		const double flPercent = (std::max(0.0, pEntry->m_flRenderMs) / flTotalMs) * 100.0;

		if (flPercent > 0.001)
		{
			const int nSteps = std::max(static_cast<int>(flPercent / 4.0) + 1, static_cast<int>(nRadius * flPercent / 48.0));
			pSurface->DrawSetColor(pEntry->m_nColorR, pEntry->m_nColorG, pEntry->m_nColorB, 255);

			int nLastX = ellipseX(flStart);
			int nLastY = ellipseY(flStart);

			for (int i = 1; i <= nSteps; i++)
			{
				const double flSlice = flStart + flPercent * (static_cast<double>(i) / nSteps);
				const int nX = ellipseX(flSlice);
				const int nY = ellipseY(flSlice);
				PixelFont_DrawFilledTriangle(pSurface, x, y, nLastX, nLastY, nX, nY);
				nLastX = nX;
				nLastY = nY;
			}
		}

		flStart += flPercent;
	}

	// Front sides (the visible half of the rim, 25 % to 75 %).
	flStart = 0.0;

	for (const OverlayProfilerEntry_t* const pEntry : sorted)
	{
		const double flPercent = (std::max(0.0, pEntry->m_flRenderMs) / flTotalMs) * 100.0;
		const double flFrontStart = std::max(flStart, 25.0);
		const double flFrontEnd = std::min(flStart + flPercent, 75.0);

		if (flPercent > 0.001 && flFrontEnd > flFrontStart)
		{
			pSurface->DrawSetColor((pEntry->m_nColorR & 0xFE) >> 1, (pEntry->m_nColorG & 0xFE) >> 1, (pEntry->m_nColorB & 0xFE) >> 1, 255);

			int nX0 = ellipseX(flFrontStart);
			int nX1 = ellipseX(flFrontEnd);

			if (nX0 > nX1)
				std::swap(nX0, nX1);

			for (int nColumnX = nX0; nColumnX <= nX1; nColumnX++)
			{
				const double flDx = static_cast<double>(nColumnX - x);
				const double flInside = std::max(0.0, static_cast<double>(nRadius) * nRadius - flDx * flDx);
				const int nColumnY = y + static_cast<int>(std::sqrt(flInside) * PIE_VERTICAL_SCALE + 0.5);
				pSurface->DrawLine(nColumnX, nColumnY, nColumnX, nColumnY + nSideOffset);
			}
		}

		flStart += flPercent;
	}

	// Share of the frame the categories account for.
	const double flAverageFrameMs = OverlayProfiler_GetAverageFrameMs();
	const double flAccountedTotalMs = flAverageFrameMs > 0.001 ? flAverageFrameMs : flTotalMs;
	const double flAccounted = std::min(100.0, std::max(0.0, (flTotalMs / flAccountedTotalMs) * 100.0));

	char szPercent[32];
	snprintf(szPercent, sizeof(szPercent), "%.2f%%", flAccounted);

	const int nRootY = y - static_cast<int>(nRadius * PIE_VERTICAL_SCALE) - 16 * nUnit;
	PixelFont_DrawText(pSurface, nLegendLeft, nRootY, nUnit, 255, 255, 255, 255, "root");
	PixelFont_DrawTextRight(pSurface, nLegendRight, nRootY, nUnit, 255, 255, 255, 255, szPercent);

	int nLegendY = nLegendTop;

	for (const OverlayProfilerEntry_t* const pEntry : legend)
	{
		snprintf(szPercent, sizeof(szPercent), "%.2f%%", (std::max(0.0, pEntry->m_flRenderMs) / flTotalMs) * 100.0);
		PixelFont_DrawText(pSurface, nLegendLeft, nLegendY, nUnit, pEntry->m_nColorR, pEntry->m_nColorG, pEntry->m_nColorB, 255, pEntry->m_pszName);
		PixelFont_DrawTextRight(pSurface, nLegendRight, nLegendY, nUnit, pEntry->m_nColorR, pEntry->m_nColorG, pEntry->m_nColorB, 255, szPercent);

		nLegendY += nLegendPitch;

		if (nLegendY + nLegendPitch > nBottom)
			break;
	}
}

//-----------------------------------------------------------------------------
// Purpose: process memory, top right
//-----------------------------------------------------------------------------
static void DebugOverlay_DrawMemory(vgui::ISurface* const pSurface, const int nRightX, int y, const int nUnit)
{
	MEMORYSTATUSEX memoryStatus{};
	memoryStatus.dwLength = sizeof(memoryStatus);
	PROCESS_MEMORY_COUNTERS_EX2 processMemory{};
	processMemory.cb = sizeof(processMemory);

	if (!GlobalMemoryStatusEx(&memoryStatus) ||
		!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&processMemory), sizeof(processMemory)))
	{
		return;
	}

	s_nPrivateWorkingSetHighWater = std::max(s_nPrivateWorkingSetHighWater, static_cast<size_t>(processMemory.PrivateWorkingSetSize));

	const uint64 nTotalPhys = memoryStatus.ullTotalPhys;
	const uint64 nUsedPercent = nTotalPhys ? (processMemory.PrivateWorkingSetSize * 100ULL) / nTotalPhys : 0;
	const uint64 nAllocatedPercent = nTotalPhys ? (static_cast<uint64>(s_nPrivateWorkingSetHighWater) * 100ULL) / nTotalPhys : 0;

	char szLine[160];
	snprintf(szLine, sizeof(szLine), "Used memory: %llu%% (%zuMB) of %lluMB",
		static_cast<unsigned long long>(nUsedPercent), static_cast<size_t>(processMemory.PrivateWorkingSetSize / MEGABYTE),
		static_cast<unsigned long long>(nTotalPhys / MEGABYTE));
	PixelFont_DrawTextRight(pSurface, nRightX, y, nUnit, 255, 255, 255, 255, szLine);
	y += PIXELFONT_LINE_PITCH * nUnit;

	snprintf(szLine, sizeof(szLine), "Allocated memory: %llu%% (%zuMB)",
		static_cast<unsigned long long>(nAllocatedPercent), s_nPrivateWorkingSetHighWater / MEGABYTE);
	PixelFont_DrawTextRight(pSurface, nRightX, y, nUnit, 255, 255, 255, 255, szLine);
}

//-----------------------------------------------------------------------------
// Purpose: draws the debug overlay
//-----------------------------------------------------------------------------
void DebugOverlay_Paint(vgui::ISurface* const pSurface, const std::string& svFpsText,
	const bool bWantsFps, const bool bWantsPos, const bool bHeavyDebug, const bool bSampleFrame)
{
	int nScreenWide = 0, nScreenTall = 0;
	pSurface->GetScreenSize(nScreenWide, nScreenTall);

	const int nUnit = PixelFont_GuiScale(nScreenWide, nScreenTall);
	const int nLinePitch = PIXELFONT_LINE_PITCH * nUnit;

	if (bSampleFrame)
	{
		const double flNow = DebugOverlay_Now();

		if (s_flLastPaintTime > 0.0 && bHeavyDebug)
		{
			const double flFrameMs = (flNow - s_flLastPaintTime) * MS_PER_SECOND;
			OverlayProfiler_BeginFrame(flFrameMs);
			s_FrameTimesMs[s_nFrameTimeWriteIndex] = flFrameMs;
			s_nFrameTimeWriteIndex = (s_nFrameTimeWriteIndex + 1) % s_FrameTimesMs.size();
		}

		s_flLastPaintTime = flNow;
	}

	const std::vector<std::string> fpsLines = bWantsFps ? DebugOverlay_SplitLines(svFpsText) : std::vector<std::string>();

	// Header: the first FPS line and the client delay ticks when present.
	char szFirstFpsLine[128] = {};
	int nClientDelayTicks = -1;
	float flPosX = 0.0f, flPosY = 0.0f, flPosZ = 0.0f;
	bool bHasPos = false;

	for (const std::string& svLine : fpsLines)
	{
		int nTicks = 0;
		float x = 0.0f, y = 0.0f, z = 0.0f;

		if (bWantsPos && DebugOverlay_ParseShowPos(svLine.c_str(), x, y, z))
		{
			flPosX = x;
			flPosY = y;
			flPosZ = z;
			bHasPos = true;
		}
		else if (DebugOverlay_ParseClientDelayTicks(svLine.c_str(), nTicks))
		{
			nClientDelayTicks = nTicks;
		}
		else if (!DebugOverlay_IsShowPosLine(svLine.c_str()) && !szFirstFpsLine[0])
		{
			DebugOverlay_NormalizeFpsHeader(svLine.c_str(), szFirstFpsLine, sizeof(szFirstFpsLine));
		}
	}

	const char* pszVersion = R1D_DISPLAY_VERSION;

	while (*pszVersion == 'v' || *pszVersion == 'V')
		++pszVersion;

	char szHeader[512];

	if (szFirstFpsLine[0] && nClientDelayTicks >= 0)
		snprintf(szHeader, sizeof(szHeader), "R1Delta %s (%s, %d client delay ticks)", pszVersion, szFirstFpsLine, nClientDelayTicks);
	else if (szFirstFpsLine[0])
		snprintf(szHeader, sizeof(szHeader), "R1Delta %s (%s)", pszVersion, szFirstFpsLine);
	else
		snprintf(szHeader, sizeof(szHeader), "R1Delta %s - http://r1delta.net", pszVersion);

	int y = 2 * nUnit;

	if (!PixelFont_DrawText(pSurface, 2 * nUnit, y, nUnit, 255, 255, 255, 255, szHeader))
		return;

	y += nLinePitch;

	if (!bWantsFps)
		return;

	if (!fpsLines.empty())
	{
		DebugOverlay_DrawMemory(pSurface, nScreenWide - 2 * nUnit, 2 * nUnit, nUnit);

		// The remaining FPS panel lines; the header line, the client delay
		// line and the position lines are shown elsewhere.
		bool bSkippedHeader = false;
		bool bSkippedClientDelay = false;

		for (const std::string& svLine : fpsLines)
		{
			int nTicks = 0;

			if (!bSkippedClientDelay && DebugOverlay_ParseClientDelayTicks(svLine.c_str(), nTicks))
			{
				bSkippedClientDelay = true;
			}
			else if (bWantsPos && DebugOverlay_IsShowPosLine(svLine.c_str()))
			{
			}
			else if (bSkippedHeader)
			{
				PixelFont_DrawText(pSurface, 2 * nUnit, y, nUnit, 255, 255, 255, 255, svLine.c_str());
				y += nLinePitch;
			}
			else
			{
				bSkippedHeader = true;
			}
		}
	}

	if (bWantsPos && bHasPos)
	{
		y += nLinePitch;

		const float coordinates[3] = { flPosX, flPosY, flPosZ };
		const char* const pszAxes[3] = { "x", "y", "z" };

		for (int i = 0; i < 3; i++)
		{
			char szLine[96];
			snprintf(szLine, sizeof(szLine), "%s: %.2f", pszAxes[i], coordinates[i]);
			PixelFont_DrawText(pSurface, 2 * nUnit, y, nUnit, 255, 255, 255, 255, szLine);
			y += nLinePitch;
		}
	}

	if (bHeavyDebug)
	{
		DebugOverlay_DrawLagometer(pSurface, 0, nScreenTall - LAGOMETER_TALL, std::min(static_cast<int>(LAGOMETER_SAMPLES), nScreenWide), LAGOMETER_TALL);

		const int nPieRadius = PIE_RADIUS_UNITS * nUnit;
		DebugOverlay_DrawProfilerPie(pSurface, nScreenWide - nPieRadius - PIE_MARGIN_UNITS * nUnit, nScreenTall - nPieRadius * 2, nPieRadius, nUnit);
	}
}
