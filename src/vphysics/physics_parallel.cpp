//=============================================================================//
//
// Purpose: vphysics.dll's parallel broadphase (physics_pp_broadphase 1) is
//          safe to run: the list indexes of collision pairs and mindists
//          change under one lock, and the fixed queues its workers fill can
//          no longer overflow.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"

// The parallel broadphase (+0xBA410) hands each simulation island to a worker
// thread in three passes (+0xBA180, +0xBA330, +0xBA3A0); the serial path
// (physics_pp_broadphase 0) runs the same work on the simulating thread.

//-----------------------------------------------------------------------------
// List indexes
//
// vphysics.dll keeps collision pairs and mindists in vectors of pointers: an
// object's pairs at +0x108 (pairs it found) and +0x120 (pairs other objects
// found with it), a pair's mindists at +0x10. An element sits in up to two
// such lists and keeps its position in each in one of two 16-bit indexes
// (+0x30 and +0x32). Nothing records which index belongs to which list: the
// helpers below read an index, compare it with a position in the list they
// work on and write that index or the other one.
//
// A pair of objects in different islands is in a list of each, and each list
// is guarded by its own object's lock, so two workers can read and rewrite
// the same element's indexes at once. One write is then lost, and a later
// remove finds the element at neither index and stops the game with
// "vphysics error. cannot find elem on IVP_U_FVector". Every read and write
// of these indexes is in the helpers hooked here; with all of them under one
// lock, the indexes are consistent for any interleaving of the lists' own
// updates.
//
// The helpers take no lock of their own (a push may grow its vector, which
// allocates), so this lock is always the innermost one and cannot deadlock
// with the object and pair locks their callers hold.
//-----------------------------------------------------------------------------
static SRWLOCK s_ListIndexLock = SRWLOCK_INIT;

class CListIndexLock
{
public:
	CListIndexLock() { AcquireSRWLockExclusive(&s_ListIndexLock); }
	~CListIndexLock() { ReleaseSRWLockExclusive(&s_ListIndexLock); }
	CListIndexLock(const CListIndexLock&) = delete;
	CListIndexLock& operator=(const CListIndexLock&) = delete;
};

// void IVP_U_FVector<T>::remove(T* pElement) (the owner of the "cannot find
// elem on IVP_U_FVector" error): swaps the last element into the removed
// one's position and updates the moved element's index; two instances, for
// pairs (+0x9D950) and for mindists (+0xD0AB0).
DECLARE_HOOK(IVP_U_FVector_Pairs_Remove, "vphysics.dll + 0x9D950 : 48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 41 56 48 83 EC 20 48 0F BF 5A 30 48 8B F2 48 8B F9",
	[](auto& hook, void* pList, void* pElement) -> void
{
	const CListIndexLock lock;
	hook.Original(pList, pElement);
});

DECLARE_HOOK(IVP_U_FVector_Mindists_Remove, "vphysics.dll + 0xD0AB0 : 48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 41 56 48 83 EC 20 48 0F BF 5A 30 48 8B F2 48 8B F9",
	[](auto& hook, void* pList, void* pElement) -> void
{
	const CListIndexLock lock;
	hook.Original(pList, pElement);
});

// void IVP_U_FVector<T>::add(T* pElement), remove's counterpart: appends the
// element and writes its position to its first free index; pairs (+0x9DA40)
// and mindists (+0xD0BA0).
DECLARE_HOOK(IVP_U_FVector_Pairs_Add, "vphysics.dll + 0x9DA40 : 48 89 54 24 10 57 48 83 EC 20 48 8B 41 08 48 8B FA 48 89 5C 24 30 48 8B D9",
	[](auto& hook, void* pList, void* pElement) -> void
{
	const CListIndexLock lock;
	hook.Original(pList, pElement);
});

DECLARE_HOOK(IVP_U_FVector_Mindists_Add, "vphysics.dll + 0xD0BA0 : 48 89 54 24 10 57 48 83 EC 20 48 8B 41 08 48 8B FA 48 89 5C 24 30 48 8B D9",
	[](auto& hook, void* pList, void* pElement) -> void
{
	const CListIndexLock lock;
	hook.Original(pList, pElement);
});

// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
// T* Lookup_FindAndKeep(Lookup* pLookup, ...): finds an element of a list
// through a hash of its objects and swaps it to the front part of the list
// that is kept, rewriting the indexes of both swapped elements; for an
// object's pairs (+0xD0230, from the broadphase's +0xCD4A0) and a pair's
// mindists (+0xD0560, from +0xCC966).
DECLARE_HOOK(IVP_PairLookup_FindAndKeep, "vphysics.dll + 0xD0230 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 54 41 56 41 57 48 83 EC 20 8B 79",
	[](auto& hook, void* pLookup, void* pOtherObject, void* pObject) -> void*
{
	const CListIndexLock lock;
	return hook.Original(pLookup, pOtherObject, pObject);
});

DECLARE_HOOK(IVP_MindistLookup_FindAndKeep, "vphysics.dll + 0xD0560 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 54 41 55 41 56 41 57 48 83 EC 30 4C 6B 42 18",
	[](auto& hook, void* pLookup, void* pKey) -> void*
{
	const CListIndexLock lock;
	return hook.Original(pLookup, pKey);
});

//-----------------------------------------------------------------------------
// Fixed queues
//
// The workers append to fixed arrays with a count beside them:
//
//   if (count < limit) index = InterlockedIncrement(&count) - 1, array[index] = entry
//
// The check and the increment are apart, so every worker that reads the same
// count below the limit takes a slot: with N workers the index reaches
// limit + N - 2 while the array holds limit + 1 entries. The entries past the
// end overwrite the count and what follows it: the mindist manager's
// environment pointer (+0x140060) for its deferred mindist queue, after which
// every worker faults on it. Each limit is lowered by more workers than
// vstdlib's thread pool runs, so a race at the limit stays inside the array.
// A full queue takes the path the native code already has for it: what does
// not fit is not queued.
//-----------------------------------------------------------------------------
constexpr uint32 QUEUE_LIMIT_MARGIN = 0x100;

//-----------------------------------------------------------------------------
// Purpose: lowers the limit of a queue check by QUEUE_LIMIT_MARGIN
// Input  : site - the check's 'cmp eax, imm32'
//          nNativeLimit - its imm32
//-----------------------------------------------------------------------------
static void Physics_LowerQueueLimit(CMemory site, const uint32 nNativeLimit)
{
	const uint32 nLimit = nNativeLimit - QUEUE_LIMIT_MARGIN;
	site.Offset(1).Patch({
		static_cast<uint8>(nLimit),
		static_cast<uint8>(nLimit >> 8),
		static_cast<uint8>(nLimit >> 16),
		static_cast<uint8>(nLimit >> 24),
	});
}

ON_DLL_LOAD("vphysics.dll", VPhysicsParallelQueueLimits, [](CModule& module)
{
	// Pairs to delete, gathered by the first broadphase pass (+0xBA180):
	// 0x1000 qwords at +0x1888E0, count at +0x1908E0.
	Physics_LowerQueueLimit(Module_CheckedRVA(module, 0xBA239, "3D FF 0F 00 00 7D 13"), 0xFFF);
	// Deferred mindist requests of the mindist manager (+0xCC520): 0x1000
	// 64-byte entries at +0x100050, count at +0x140050.
	Physics_LowerQueueLimit(Module_CheckedRVA(module, 0xCC5B1, "3D FF 0F 00 00 7C 05"), 0xFFF);
	// Mindist events of the manager's event queues (+0xCF450, +0xCF750):
	// 0x2000 32-byte entries, count after them.
	Physics_LowerQueueLimit(Module_CheckedRVA(module, 0xCF4BA, "3D FF 1F 00 00 7C 05"), 0x1FFF);
	Physics_LowerQueueLimit(Module_CheckedRVA(module, 0xCF819, "3D FF 1F 00 00 7C 05"), 0x1FFF);
});
