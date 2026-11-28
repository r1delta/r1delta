//=============================================================================//
//
// Purpose: r2port_ao_timing: GPU time of the AO pass and the composite
//          (timestamp queries read back without stalling) and CPU time of the
//          HBAO+ wrapper and of the GFSDK RenderAO call, logged every 240
//          calls. Render thread only.
//
// Origin: R1Delta engine/r2port/ao/r2_ao.cpp ("GPU timing").
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "materialsystem/shaderapidx11/shaderdevicedx11.h"
#include "materialsystem/r2look_ao_internal.h"
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

constexpr int AO_TIMING_RING = 6;
constexpr int AO_TIMING_LOG_EVERY = 240;

struct R2LookAoTimingSlot_t
{
	ComPtr<ID3D11Query> disjoint;
	ComPtr<ID3D11Query> t0, t1, t2;
	bool bPending = false;
	bool bComposite = false;
};

struct AoTimingStats_t
{
	double flAoSum = 0.0, flAoMin = 1e9, flAoMax = 0.0;
	double flCompSum = 0.0, flCompMin = 1e9, flCompMax = 0.0;
	int nCount = 0;
	int nCompCount = 0;
};

struct AoCpuTimer_t
{
	double flWrapSum = 0.0, flWrapMax = 0.0, flDllSum = 0.0, flDllMax = 0.0;
	int nWrapCount = 0, nDllCount = 0;
};

static R2LookAoTimingSlot_t s_Slots[AO_TIMING_RING];
static int s_nHead = 0;
static bool s_bCreated = false;
static bool s_bUnavailable = false;
static AoTimingStats_t s_Stats;
static AoTimingStats_t s_LastStats;
static std::mutex s_LastStatsMutex;
static AoCpuTimer_t s_Cpu;

ON_DLL_LOAD_CLIENT("materialsystem_dx11.dll", R2LookAoTimingLifecycle, [](CModule&)
{
	ShaderDevice_AddShutdownCallback([]
	{
		for (R2LookAoTimingSlot_t& slot : s_Slots)
			slot = R2LookAoTimingSlot_t{};
		s_nHead = 0;
		s_bCreated = false;
		s_bUnavailable = false;
		s_Stats = AoTimingStats_t{};
		s_Cpu = AoCpuTimer_t{};
		std::lock_guard<std::mutex> lock(s_LastStatsMutex);
		s_LastStats = AoTimingStats_t{};
	});
});

static double AoTiming_TicksToMs(const long long nTicks)
{
	static LARGE_INTEGER s_Frequency = {};
	if (!s_Frequency.QuadPart)
		QueryPerformanceFrequency(&s_Frequency);
	return 1000.0 * static_cast<double>(nTicks) / static_cast<double>(s_Frequency.QuadPart);
}

void R2LookAo_AddCpuDll(const long long nTicks)
{
	const double flMs = AoTiming_TicksToMs(nTicks);
	s_Cpu.flDllSum += flMs;
	s_Cpu.flDllMax = std::max(s_Cpu.flDllMax, flMs);
	++s_Cpu.nDllCount;
}

void R2LookAo_AddCpuWrapper(const long long nTicks)
{
	const double flMs = AoTiming_TicksToMs(nTicks);
	s_Cpu.flWrapSum += flMs;
	s_Cpu.flWrapMax = std::max(s_Cpu.flWrapMax, flMs);

	if (++s_Cpu.nWrapCount < AO_TIMING_LOG_EVERY)
		return;

	Msg(eDLL_T::MS, "r2port_ao CPU over %d calls: wrapper %.3f ms avg (max %.3f), GFSDK RenderAO %.3f ms avg (max %.3f)\n",
		s_Cpu.nWrapCount, s_Cpu.flWrapSum / s_Cpu.nWrapCount, s_Cpu.flWrapMax,
		s_Cpu.nDllCount ? s_Cpu.flDllSum / s_Cpu.nDllCount : 0.0, s_Cpu.flDllMax);
	s_Cpu = AoCpuTimer_t();
}

static void AoTiming_Print(const AoTimingStats_t& stats)
{
	if (stats.nCompCount)
	{
		Msg(eDLL_T::MS, "r2port_ao timing over %d calls: AO %.3f ms avg (min %.3f max %.3f), composite %.3f ms avg (min %.3f max %.3f)\n",
			stats.nCount, stats.nCount ? stats.flAoSum / stats.nCount : 0.0, stats.nCount ? stats.flAoMin : 0.0, stats.flAoMax,
			stats.flCompSum / stats.nCompCount, stats.flCompMin, stats.flCompMax);
		return;
	}

	Msg(eDLL_T::MS, "r2port_ao timing over %d calls: AO %.3f ms avg (min %.3f max %.3f)\n",
		stats.nCount, stats.nCount ? stats.flAoSum / stats.nCount : 0.0, stats.nCount ? stats.flAoMin : 0.0, stats.flAoMax);
}

void R2LookAo_PrintLastTiming(void)
{
	AoTimingStats_t last;
	{
		std::lock_guard<std::mutex> lock(s_LastStatsMutex);
		last = s_LastStats;
	}

	if (last.nCount)
		AoTiming_Print(last);
}

//-----------------------------------------------------------------------------
// Purpose: reads finished slots oldest first without stalling the GPU
//-----------------------------------------------------------------------------
static void AoTiming_Collect(ID3D11DeviceContext* pContext)
{
	for (int i = 0; i < AO_TIMING_RING; ++i)
	{
		R2LookAoTimingSlot_t& slot = s_Slots[(s_nHead + i) % AO_TIMING_RING];
		if (!slot.bPending)
			continue;

		D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint = {};
		if (pContext->GetData(slot.disjoint.Get(), &disjoint, sizeof(disjoint), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK)
			break;

		UINT64 a = 0, b = 0, c = 0;
		if (pContext->GetData(slot.t0.Get(), &a, sizeof(a), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK
			|| pContext->GetData(slot.t1.Get(), &b, sizeof(b), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK
			|| (slot.bComposite && pContext->GetData(slot.t2.Get(), &c, sizeof(c), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK))
			break;

		slot.bPending = false;
		if (disjoint.Disjoint || !disjoint.Frequency)
			continue;

		const double flMsPerTick = 1000.0 / static_cast<double>(disjoint.Frequency);
		const double flAo = static_cast<double>(b - a) * flMsPerTick;
		s_Stats.flAoSum += flAo;
		s_Stats.flAoMin = std::min(s_Stats.flAoMin, flAo);
		s_Stats.flAoMax = std::max(s_Stats.flAoMax, flAo);
		++s_Stats.nCount;

		if (slot.bComposite)
		{
			const double flComp = static_cast<double>(c - b) * flMsPerTick;
			s_Stats.flCompSum += flComp;
			s_Stats.flCompMin = std::min(s_Stats.flCompMin, flComp);
			s_Stats.flCompMax = std::max(s_Stats.flCompMax, flComp);
			++s_Stats.nCompCount;
		}

		if (s_Stats.nCount >= AO_TIMING_LOG_EVERY)
		{
			{
				std::lock_guard<std::mutex> lock(s_LastStatsMutex);
				s_LastStats = s_Stats;
			}
			AoTiming_Print(s_Stats);
			s_Stats = AoTimingStats_t();
		}
	}
}

//-----------------------------------------------------------------------------
// Purpose: claims the next slot; null while the ring holds unread results or
//          when the device has no timestamp queries
//-----------------------------------------------------------------------------
R2LookAoTimingSlot_t* R2LookAo_BeginTiming(ID3D11DeviceContext* pContext)
{
	if (s_bUnavailable)
		return nullptr;

	if (!s_bCreated)
	{
		ComPtr<ID3D11Device> device;
		pContext->GetDevice(&device);
		const D3D11_QUERY_DESC disjointDesc = { D3D11_QUERY_TIMESTAMP_DISJOINT, 0 };
		const D3D11_QUERY_DESC stampDesc = { D3D11_QUERY_TIMESTAMP, 0 };

		for (R2LookAoTimingSlot_t& slot : s_Slots)
		{
			if (!device || FAILED(device->CreateQuery(&disjointDesc, &slot.disjoint)) || FAILED(device->CreateQuery(&stampDesc, &slot.t0))
				|| FAILED(device->CreateQuery(&stampDesc, &slot.t1)) || FAILED(device->CreateQuery(&stampDesc, &slot.t2)))
			{
				Warning(eDLL_T::MS, "r2port_ao_timing: timestamp queries are not available; GPU timing disabled\n");
				s_bUnavailable = true;
				return nullptr;
			}
		}

		s_bCreated = true;
	}

	AoTiming_Collect(pContext);
	R2LookAoTimingSlot_t& slot = s_Slots[s_nHead];

	if (slot.bPending)
		return nullptr;

	s_nHead = (s_nHead + 1) % AO_TIMING_RING;
	slot.bPending = true;
	slot.bComposite = false;
	pContext->Begin(slot.disjoint.Get());
	pContext->End(slot.t0.Get());
	return &slot;
}

void R2LookAo_MarkAoDone(ID3D11DeviceContext* pContext, R2LookAoTimingSlot_t* pSlot)
{
	if (pSlot)
		pContext->End(pSlot->t1.Get());
}

void R2LookAo_EndTiming(ID3D11DeviceContext* pContext, R2LookAoTimingSlot_t* pSlot, const bool bComposite)
{
	if (!pSlot)
		return;

	pSlot->bComposite = bComposite;
	if (bComposite)
		pContext->End(pSlot->t2.Get());
	pContext->End(pSlot->disjoint.Get());
}
