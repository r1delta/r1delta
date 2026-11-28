#include "core/stdafx.h"
#include "bone_setup.h"

// Offset of 'const studiohdr_t* m_pStudioHdr' in CStudioHdr.
constexpr ptrdiff_t CSTUDIOHDR_STUDIOHDR_OFFSET = 0x8;

// Studio_FindAttachment result for a name that is not found.
constexpr int STUDIO_ATTACHMENT_NOT_FOUND = -1;

//-----------------------------------------------------------------------------
// Purpose: lookup attachment by name
//-----------------------------------------------------------------------------
DECLARE_HOOK(Studio_FindAttachment, "client.dll + 0x595EA0 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 56 41 57 48 83 EC 20 48 8B 41 08",
	[](auto& hook, const CStudioHdr* pStudioHdr, const char* pszAttachmentName) -> int
{
	if (!pStudioHdr)
		return STUDIO_ATTACHMENT_NOT_FOUND;

	const void* const pRawStudioHdr = *reinterpret_cast<const void* const*>(
		reinterpret_cast<const uint8*>(pStudioHdr) + CSTUDIOHDR_STUDIOHDR_OFFSET);

	if (!pRawStudioHdr)
		return STUDIO_ATTACHMENT_NOT_FOUND;

	return hook.Original(pStudioHdr, pszAttachmentName);
});
