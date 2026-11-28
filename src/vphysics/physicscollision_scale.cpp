//=============================================================================//
//
// Purpose: Linear-time O(N) scaling of a compact surface for scaled static
//          props (see physicscollision_scale_logic.h).
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "vphysics/physicscollision_scale_logic.h"

#include <atomic>
#include <cstring>
#include <vector>

static ConVar phys_scale_dedup_enable("phys_scale_dedup_enable", "1", FCVAR_NONE,
	"1 = use O(N) hash-table point dedup when scaling static prop collides (vphysics.dll+0xA9770); 0 = stock O(N^2) linear scan.");
static ConVar phys_scale_dedup_verify("phys_scale_dedup_verify", "0", FCVAR_NONE,
	"1 = compare every O(N) scaled collide byte-for-byte against stock vphysics.dll+0xA9770 on a scratch copy.");

static std::atomic<uint64> s_nFastCalls{ 0 };
static std::atomic<uint64> s_nStockCalls{ 0 };
static std::atomic<uint64> s_nUniquePoints{ 0 };
static std::atomic<uint64> s_nPointRefs{ 0 };
static std::atomic<uint64> s_nVerifyChecks{ 0 };
static std::atomic<uint64> s_nVerifyMismatches{ 0 };

//-----------------------------------------------------------------------------
// Purpose: scales a compact surface in place in O(N) time; bit-exact match
//          with stock vphysics.dll+0xA9770
//-----------------------------------------------------------------------------
class IVP_Compact_Surface;

// This entry is a free IVP utility, not a CPhysicsCollision receiver.
DECLARE_HOOK(Physics_ScaleCompactSurface,
	"vphysics.dll + 0xA9770 : 48 8B C4 57 41 54 41 55 41 56 41 57 48 83 EC 50 48 C7 40 A8 FE FF FF FF",
	[](auto& hook, IVP_Compact_Surface* const pSurface, const float flScale) -> void
{
	if (!pSurface || !phys_scale_dedup_enable.GetBool())
	{
		s_nStockCalls.fetch_add(1, std::memory_order_relaxed);
		hook.Original(pSurface, flScale);
		return;
	}

	std::vector<uint8> vecStockCopy;
	const bool bVerify = phys_scale_dedup_verify.GetBool();
	const size_t nBytes = bVerify ? ScaleSurface_ByteSize(pSurface) : 0;
	if (bVerify && nBytes >= SCALE_SURFACE_HEADER_SIZE && nBytes <= SCALE_SURFACE_MAX_BYTES)
	{
		vecStockCopy.resize(nBytes);
		std::memcpy(vecStockCopy.data(), pSurface, nBytes);
	}

	ScaleCompactSurfaceStats_t stats{};
	ScaleCompactSurface_Fast(pSurface, flScale, &stats);

	s_nFastCalls.fetch_add(1, std::memory_order_relaxed);
	s_nUniquePoints.fetch_add(stats.m_nUniquePoints, std::memory_order_relaxed);
	s_nPointRefs.fetch_add(stats.m_nPointRefs, std::memory_order_relaxed);

	if (!vecStockCopy.empty())
	{
		hook.Original(reinterpret_cast<IVP_Compact_Surface*>(vecStockCopy.data()), flScale);
		s_nVerifyChecks.fetch_add(1, std::memory_order_relaxed);
		if (std::memcmp(vecStockCopy.data(), pSurface, vecStockCopy.size()) != 0)
		{
			s_nVerifyMismatches.fetch_add(1, std::memory_order_relaxed);
			Warning(eDLL_T::SERVER, "phys_scale_dedup_verify mismatch on surface %p (bytes=%zu, scale=%.6f, unique=%llu)\n",
				pSurface, vecStockCopy.size(), flScale, static_cast<unsigned long long>(stats.m_nUniquePoints));
		}
	}
});

static void PhysScaleDedup_Stats_f(const CCommand& /*args*/)
{
	Msg(eDLL_T::SERVER, "phys_scale_dedup: fast=%llu stock=%llu uniquePts=%llu pointRefs=%llu verify=%llu mismatches=%llu\n",
		static_cast<unsigned long long>(s_nFastCalls.load(std::memory_order_relaxed)),
		static_cast<unsigned long long>(s_nStockCalls.load(std::memory_order_relaxed)),
		static_cast<unsigned long long>(s_nUniquePoints.load(std::memory_order_relaxed)),
		static_cast<unsigned long long>(s_nPointRefs.load(std::memory_order_relaxed)),
		static_cast<unsigned long long>(s_nVerifyChecks.load(std::memory_order_relaxed)),
		static_cast<unsigned long long>(s_nVerifyMismatches.load(std::memory_order_relaxed)));
}

static ConCommand phys_scale_dedup_stats("phys_scale_dedup_stats", PhysScaleDedup_Stats_f,
	"Prints statistics for the O(N) static prop collide scaling hook (phys_scale_dedup_enable).", FCVAR_NONE);

