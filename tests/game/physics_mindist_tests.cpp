//=============================================================================//
//
// Purpose: Unit tests for the removal of a destroyed IVP_Mindist from the
//          new-mindist list of its manager (src/vphysics/physics_mindist_logic.h).
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/platform.h"
#include "game_tests.h"
#include "vphysics/physics_mindist_logic.h"

#include <vector>

namespace
{
	struct alignas(8) MockMindist_t
	{
		uint8 m_Bytes[0x100] = {};
	};

	// vphysics.dll+0xCBBF0: pushes the new mindist at the head.
	void MockMindist_Construct(MockMindist_t& mindist, uint8*& rHead)
	{
		uint8* const pOldHead = rHead;
		rHead = mindist.m_Bytes;
		if (pOldHead)
			Mindist_Write(pOldHead, MINDIST_NEW_PREV_OFFSET, mindist.m_Bytes);
		Mindist_Write(mindist.m_Bytes, MINDIST_NEW_NEXT_OFFSET, pOldHead);
	}

	// vphysics.dll+0xCFD80: moves the list, newest first, into the mindist array.
	std::vector<uint8*> MockManager_MoveNewMindists(uint8*& rHead)
	{
		std::vector<uint8*> moved;
		for (uint8* pMindist = rHead; pMindist;)
		{
			uint8* const pNext = Mindist_Read<uint8*>(pMindist, MINDIST_NEW_NEXT_OFFSET);
			Mindist_Write<uint8*>(pMindist, MINDIST_NEW_NEXT_OFFSET, nullptr);
			if (pNext)
				Mindist_Write<uint8*>(pNext, MINDIST_NEW_PREV_OFFSET, nullptr);
			moved.push_back(pMindist);
			pMindist = pNext;
		}
		rHead = nullptr;
		return moved;
	}

	bool MockMindist_IsUnlinked(const MockMindist_t& mindist)
	{
		return !Mindist_Read<uint8*>(mindist.m_Bytes, MINDIST_NEW_NEXT_OFFSET)
			&& !Mindist_Read<uint8*>(mindist.m_Bytes, MINDIST_NEW_PREV_OFFSET);
	}
}

void PhysicsMindist_RunTests()
{
	// The newest mindist, destroyed before the move: the move no longer adds it.
	{
		MockMindist_t a, b, c;
		uint8* pHead = nullptr;
		MockMindist_Construct(a, pHead);
		MockMindist_Construct(b, pHead);
		MockMindist_Construct(c, pHead);

		::Check(MindistNew_Unlink(c.m_Bytes, pHead), "mindist: the newest mindist is found in the list");
		::Check(MockMindist_IsUnlinked(c), "mindist: the newest mindist keeps no links");
		::Check(MockManager_MoveNewMindists(pHead) == std::vector<uint8*>{ b.m_Bytes, a.m_Bytes },
			"mindist: the move skips the destroyed newest mindist");
	}

	// A mindist between two others.
	{
		MockMindist_t a, b, c;
		uint8* pHead = nullptr;
		MockMindist_Construct(a, pHead);
		MockMindist_Construct(b, pHead);
		MockMindist_Construct(c, pHead);

		::Check(MindistNew_Unlink(b.m_Bytes, pHead), "mindist: a middle mindist is found in the list");
		::Check(pHead == c.m_Bytes, "mindist: removing a middle mindist keeps the head");
		::Check(MockMindist_IsUnlinked(b), "mindist: the middle mindist keeps no links");
		::Check(MockManager_MoveNewMindists(pHead) == std::vector<uint8*>{ c.m_Bytes, a.m_Bytes },
			"mindist: the move skips the destroyed middle mindist");
	}

	// The oldest mindist.
	{
		MockMindist_t a, b;
		uint8* pHead = nullptr;
		MockMindist_Construct(a, pHead);
		MockMindist_Construct(b, pHead);

		::Check(MindistNew_Unlink(a.m_Bytes, pHead), "mindist: the oldest mindist is found in the list");
		::Check(MockManager_MoveNewMindists(pHead) == std::vector<uint8*>{ b.m_Bytes },
			"mindist: the move skips the destroyed oldest mindist");
	}

	// The only mindist.
	{
		MockMindist_t a;
		uint8* pHead = nullptr;
		MockMindist_Construct(a, pHead);

		::Check(MindistNew_Unlink(a.m_Bytes, pHead), "mindist: the only mindist is found in the list");
		::Check(pHead == nullptr, "mindist: removing the only mindist empties the list");
	}

	// A mindist already moved into the array, destroyed while newer ones wait.
	{
		MockMindist_t a, b;
		uint8* pHead = nullptr;
		MockMindist_Construct(a, pHead);
		MockManager_MoveNewMindists(pHead);
		MockMindist_Construct(b, pHead);

		::Check(!MindistNew_Unlink(a.m_Bytes, pHead), "mindist: a moved mindist is not in the list");
		::Check(pHead == b.m_Bytes, "mindist: removing a moved mindist keeps the head");
		::Check(MockManager_MoveNewMindists(pHead) == std::vector<uint8*>{ b.m_Bytes },
			"mindist: removing a moved mindist keeps the list");
	}
}
