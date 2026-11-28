//=============================================================================//
// Purpose: Native CEntGlowEffect layout and outline depth/stencil repairs.
//=============================================================================//
#ifndef GAME_CLIENT_ENTGLOW_FIX_H
#define GAME_CLIENT_ENTGLOW_FIX_H

#include "tier0/platform.h"

class IMaterial;
class ITexture;

struct EntGlowEntry_t
{
	uint32 m_hEntity;
	uint8 m_bVisible;
	uint8 m_Pad05[3];
	int m_nColorIdx;
	uint32 m_Pad0C;
	IMaterial* m_pMaterial;
};
static_assert(sizeof(EntGlowEntry_t) == 0x18);

struct EntGlowUtlVector_t
{
	EntGlowEntry_t** m_pElements;
	int64 m_nCapacity;
	int64 m_nGrowSize;
	int m_nCount;
	int m_Pad1C;
};
static_assert(sizeof(EntGlowUtlVector_t) == 0x20);

// Borrowed native effect. Explicit-receiver entries retain the nullable native
// contract without introducing SDK virtual dispatch or construction.
class CEntGlowEffect
{
public:
	CEntGlowEffect() = delete;
	CEntGlowEffect(const CEntGlowEffect&) = delete;
	CEntGlowEffect& operator=(const CEntGlowEffect&) = delete;

	static void Init(CEntGlowEffect* effect);
	static void Render(CEntGlowEffect* effect, void* renderList, int x, int y, int width, int height);
	static void RenderViewModel(CEntGlowEffect* effect, void* renderList, int x, int y, int width, int height);
	static void AddEnt(CEntGlowEffect* effect, const uint32* entityHandle, const char* materialName, bool worldList);

	void** m_pVTable;
	uint8 m_bEnabled;
	uint8 m_Pad09[7];
	EntGlowUtlVector_t m_WorldEntries;
	EntGlowUtlVector_t m_ViewEntries;
	IMaterial* m_pEmptyMat;
	IMaterial* m_pCompositeMat;
	ITexture* m_pGlowBuff1;
	ITexture* m_pGlowBuff2;
	ITexture* m_pMonitorBuff1;
	ITexture* m_pMonitorBuff2;
	IMaterial* m_pBlurXMat;
	IMaterial* m_pBlurYMat;

private:
	~CEntGlowEffect() = default;
};
static_assert(sizeof(CEntGlowEffect) == 0x90);
static_assert(offsetof(CEntGlowEffect, m_WorldEntries) == 0x10);
static_assert(offsetof(CEntGlowEffect, m_ViewEntries) == 0x30);
static_assert(offsetof(CEntGlowEffect, m_pBlurXMat) == 0x80);
static_assert(offsetof(CEntGlowEffect, m_pBlurYMat) == 0x88);

#endif // GAME_CLIENT_ENTGLOW_FIX_H
