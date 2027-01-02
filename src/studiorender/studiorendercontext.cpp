//=============================================================================//
//
// Purpose: Studio renderer native mesh gathering and hardware LOD guard.
//
// studiohwdata_t: +0 root LOD, +4 LOD count, +8 LOD array (64 byte
// studioloddata_t: +16 mesh data, +24 switch point, +32 material array).
// A prop whose LOD is outside the record, or whose LOD has no mesh data or no
// material array, contributes no meshes instead of faulting; the first such
// prop of each model is logged with what was wrong.
//
//=============================================================================//
#include "core/stdafx.h"
#include "studiorender/studiorendercontext.h"

#include <mutex>
#include <set>
#include <string>


//-----------------------------------------------------------------------------
// Purpose: logs one line per model whose hardware data was refused
//-----------------------------------------------------------------------------
static void R2Maps_ReportBadHardwareData(const studiohdr_t* pStudioHdr, const char* pszReason, const int nLod, const int nLodCount)
{
	static std::mutex s_Mutex;
	static std::set<std::string> s_Reported;

	char szName[STUDIOHDR_NAME_LENGTH + 1]{};
	if (pStudioHdr)
		memcpy(szName, pStudioHdr->name, sizeof(pStudioHdr->name));

	std::lock_guard<std::mutex> lock(s_Mutex);
	if (!s_Reported.insert(szName).second)
		return;
	Warning(eDLL_T::ENGINE, "Static prop of model '%s' not drawn: %s (LOD %d of %d)\n", szName, pszReason, nLod, nLodCount);
}

//-----------------------------------------------------------------------------
// Purpose: refuses hardware data the mesh gather would fault on
//-----------------------------------------------------------------------------
unsigned int CStudioRenderContext::GetMeshBatchRenderSetups(CStudioRenderContext* thisptr, const studiohdr_t* pStudioHdr,
	const studiohwdata_t* pHardwareData, int nSkin, int nLod, unsigned int nFlags, void* pOut, int nMaxOut)
{
	if (!pStudioHdr || !pHardwareData)
	{
		R2Maps_ReportBadHardwareData(pStudioHdr, "no hardware data", nLod, 0);
		return 0;
	}

	const int nLodCount = pHardwareData->m_NumLODs;
	const studioloddata_t* const pLods = pHardwareData->m_pLODs;

	if (nLod < 0 || nLod >= nLodCount || !pLods)
	{
		R2Maps_ReportBadHardwareData(pStudioHdr, "LOD outside the hardware data", nLod, nLodCount);
		return 0;
	}

	const studioloddata_t& lod = pLods[nLod];
	if (!lod.m_pMeshData || !lod.ppMaterials)
	{
		R2Maps_ReportBadHardwareData(pStudioHdr, "LOD without mesh data or materials", nLod, nLodCount);
		return 0;
	}

	// Clamp out-of-range static prop skin indices (e.g., converted R5/R2 static
	// props whose lump skin exceeds studiohdr->numskinfamilies, overshooting the
	// skin table into MDL keyvalue text and indexing garbage outside ppMaterials).
	if (pStudioHdr->numtextures <= 0 || pStudioHdr->numskinref <= 0 || pStudioHdr->numskinfamilies <= 0 || pStudioHdr->skinindex <= 0)
	{
		R2Maps_ReportBadHardwareData(pStudioHdr, "invalid skin/texture table", nLod, nLodCount);
		return 0;
	}
	if (nSkin < 0 || nSkin >= pStudioHdr->numskinfamilies)
		nSkin = 0;

	const int nMatLimit = (lod.numMaterials > 0 && lod.numMaterials < pStudioHdr->numtextures)
		? lod.numMaterials : pStudioHdr->numtextures;
	const short* const pSkinRow = pStudioHdr->pSkinref(nSkin * pStudioHdr->numskinref);
	for (int i = 0; i < pStudioHdr->numskinref; ++i)
	{
		const short nMatIdx = pSkinRow[i];
		if (nMatIdx < 0 || nMatIdx >= nMatLimit || !lod.ppMaterials[nMatIdx])
		{
			R2Maps_ReportBadHardwareData(pStudioHdr, "out-of-range or null material in skin table", nLod, nLodCount);
			return 0;
		}
	}

	return CStudioRenderContext__GetMeshBatchRenderSetups(thisptr, pStudioHdr, pHardwareData, nSkin, nLod, nFlags, pOut, nMaxOut);
}

DECLARE_HOOK(VR2MapsStudioRender_CStudioRender__GetStaticPropMeshes, "studiorender.dll + 0x11F00 : 48 89 5C 24 20 48 89 54 24 10 48 89 4C 24 08 55 56 57 41 54 41 55 41 56 41 57 48 83 EC 30", &CStudioRenderContext__GetMeshBatchRenderSetups, &CStudioRenderContext::GetMeshBatchRenderSetups);
