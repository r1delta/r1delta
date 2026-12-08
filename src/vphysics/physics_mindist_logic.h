//=============================================================================//
//
// Purpose: Engine-free removal of an IVP_Mindist from the list of new mindists
//          of its IVP_Mindist_Manager (see physics_mindist.cpp).
//
//=============================================================================//
#ifndef VPHYSICS_PHYSICS_MINDIST_LOGIC_H
#define VPHYSICS_PHYSICS_MINDIST_LOGIC_H

#include "tier0/platform.h"
#include <atomic>
#include <cstring>

// IVP_Mindist (packed):
//   +0x3E IVP_Environment*  environment its constructor registered it with
//   +0xE8 IVP_Mindist*      next (older) mindist of the new-mindist list
//   +0xF0 IVP_Mindist*      previous (newer) mindist; null at the head
// IVP_Environment:
//   +0x20 IVP_Mindist_Manager*
// IVP_Mindist_Manager:
//   +0x08 IVP_Mindist*      head of the new-mindist list (the newest mindist)
constexpr ptrdiff_t MINDIST_ENVIRONMENT_OFFSET = 0x3E;
constexpr ptrdiff_t MINDIST_NEW_NEXT_OFFSET = 0xE8;
constexpr ptrdiff_t MINDIST_NEW_PREV_OFFSET = 0xF0;
constexpr ptrdiff_t ENVIRONMENT_MINDIST_MANAGER_OFFSET = 0x20;
constexpr ptrdiff_t MINDIST_MANAGER_NEW_HEAD_OFFSET = 0x08;

template <typename T>
inline T Mindist_Read(const uint8* const pBase, const ptrdiff_t nOffset)
{
	T value;
	std::memcpy(&value, pBase + nOffset, sizeof(T));
	return value;
}

template <typename T>
inline void Mindist_Write(uint8* const pBase, const ptrdiff_t nOffset, const T value)
{
	std::memcpy(pBase + nOffset, &value, sizeof(T));
}

//-----------------------------------------------------------------------------
// Purpose: unlinks a mindist from its manager's new-mindist list, moving the
//          head past it when it is the newest
// Input  : pMindist - the mindist
//          rHead - the manager's head; the constructor pushes on it with a
//                  compare-exchange, so it is replaced with one too
// Output : false when the mindist is not in the list (the list was already
//          moved into the manager's mindist array)
//-----------------------------------------------------------------------------
inline bool MindistNew_Unlink(uint8* const pMindist, uint8*& rHead)
{
	uint8* const pNext = Mindist_Read<uint8*>(pMindist, MINDIST_NEW_NEXT_OFFSET);
	uint8* const pPrev = Mindist_Read<uint8*>(pMindist, MINDIST_NEW_PREV_OFFSET);

	if (pPrev)
	{
		Mindist_Write(pPrev, MINDIST_NEW_NEXT_OFFSET, pNext);
	}
	else
	{
		uint8* pExpected = pMindist;
		if (!std::atomic_ref<uint8*>(rHead).compare_exchange_strong(pExpected, pNext))
			return false;
	}

	if (pNext)
		Mindist_Write(pNext, MINDIST_NEW_PREV_OFFSET, pPrev);

	Mindist_Write<uint8*>(pMindist, MINDIST_NEW_NEXT_OFFSET, nullptr);
	Mindist_Write<uint8*>(pMindist, MINDIST_NEW_PREV_OFFSET, nullptr);
	return true;
}

#endif // VPHYSICS_PHYSICS_MINDIST_LOGIC_H
