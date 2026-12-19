//=============================================================================//
//
// Purpose: Rank icons in the lobby player lists. The UI script decides what a
//          player list entry shows in place of the generation icon
//          (UICodeCallback_SetupPlayerListGenElements); TFO's client.dll
//          never asks it, so the entry update asks it here.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "vscript/vscript.h"
#include "game/client/c_baseplayer.h"

constexpr char SETUP_GEN_ELEMENTS_CALLBACK[] = "UICodeCallback_SetupPlayerListGenElements";
constexpr char GENERATION_IMAGE_FORMAT[] = "../ui/menu/generation_icons/generation_%d";

// The entry update runs for every entry of every visible list on each frame.
// What the script decided for an entry is reused while its player's
// generation, rank and ranked state stay the same, and asked again after this
// long for what else the script reads (the local player's ranked settings).
constexpr double GEN_ELEMENTS_REFRESH_SECONDS = 0.5;
// Entries the cache holds before it starts over (the lists of one lobby hold
// far fewer; the entries of closed lists are never removed one by one).
constexpr size_t GEN_ELEMENTS_CACHE_LIMIT = 256;

// PlayerListItem (client.dll; its update at +0x4011A0 fills these).
constexpr ptrdiff_t PLAYERLISTITEM_PLAYER_HANDLE_OFFSET = 0x4FC;  // EHANDLE of the player
constexpr ptrdiff_t PLAYERLISTITEM_PENDING_OFFSET = 0x501;        // bool: a connecting or loading placeholder
constexpr ptrdiff_t PLAYERLISTITEM_GEN_IMAGE_OFFSET = 0x548;      // ImagePanel* "ImgGen"
constexpr ptrdiff_t PLAYERLISTITEM_GEN_OVERLAY_OFFSET = 0x550;    // ImagePanel* "ImgGenOverlay"

// vgui::ImagePanel
constexpr size_t PANEL_SET_VISIBLE_SLOT = 0x120 / sizeof(void*);
constexpr size_t IMAGEPANEL_SET_IMAGE_SLOT = 0x710 / sizeof(void*);
constexpr ptrdiff_t IMAGEPANEL_IMAGE_NAME_OFFSET = 0x268;         // char*, null or empty without an image

// The client entity list (client.dll+0xC92758): an entity per 0x20 bytes, the
// serial number of its handle at +0x8. IClientUnknown::GetBaseEntity is the
// slot the item update calls on it.
constexpr ptrdiff_t CLIENT_ENTITY_LIST_OFFSET = 0xC92758;
constexpr ptrdiff_t CLIENT_ENTITY_ENTRY_SIZE = 0x20;
constexpr ptrdiff_t CLIENT_ENTITY_ENTRY_SERIAL_OFFSET = 0x8;
constexpr uint32 CLIENT_ENTITY_MAX_INDEX = 0x3FFF;
constexpr size_t CLIENTUNKNOWN_GET_BASE_ENTITY_SLOT = 0x580 / sizeof(void*);

static const uint8* s_pEntityList = nullptr;

// What a player list entry shows in place of its generation icon.
struct GenElements_t
{
	int m_nGeneration = 0;
	int m_nRank = 0;
	bool m_bPlayingRanked = false;
	double m_flRefreshTime = 0.0;
	std::string m_svImage;
	std::string m_svOverlay;
};

// Player list entry -> its elements; the UI VM's thread only.
static std::unordered_map<const uint8*, GenElements_t> s_GenElements;

template <typename T>
static T Field(const void* const pBase, const ptrdiff_t nOffset)
{
	return *reinterpret_cast<const T*>(static_cast<const uint8*>(pBase) + nOffset);
}

template <typename R, typename... Args>
static R CallSlot(void* const pThis, const size_t nSlot, Args... args)
{
	using Fn = R(__fastcall*)(void*, Args...);
	return reinterpret_cast<Fn>((*static_cast<void***>(pThis))[nSlot])(pThis, args...);
}

//-----------------------------------------------------------------------------
// Purpose: the player an entry shows, resolved the way the entry update does
//-----------------------------------------------------------------------------
static const uint8* PlayerList_GetPlayer(const uint8* const pItem)
{
	const uint32 nHandle = Field<uint32>(pItem, PLAYERLISTITEM_PLAYER_HANDLE_OFFSET);
	const uint32 nIndex = nHandle & 0xFFFF;

	if (nHandle == UINT32_MAX || nIndex > CLIENT_ENTITY_MAX_INDEX)
		return nullptr;

	const uint8* const pEntry = s_pEntityList + nIndex * CLIENT_ENTITY_ENTRY_SIZE;
	void* const pUnknown = Field<void*>(pEntry, 0);

	if (!pUnknown || Field<uint32>(pEntry, CLIENT_ENTITY_ENTRY_SERIAL_OFFSET) != (nHandle >> 16))
		return nullptr;

	return CallSlot<const uint8*>(pUnknown, CLIENTUNKNOWN_GET_BASE_ENTITY_SLOT);
}

//-----------------------------------------------------------------------------
// Purpose: lets the UI script replace the generation icon of an entry. The
//          call goes through the VM, as the game's code callbacks do, so the
//          script runs as the UI VM (IsUI()).
// Input  : svImage, svOverlay - the stock icon and overlay; replaced with what
//          the script puts in its params table unless it returns false
//-----------------------------------------------------------------------------
static void PlayerList_RunGenElementsCallback(const int nGeneration, const int nRank, const bool bPlayingRanked,
	std::string& svImage, std::string& svOverlay)
{
	CSquirrelVM* const s = Script_GetScriptHandle(SQCONTEXT::UI);

	if (!s || !Script_IsOnVMThread(SQCONTEXT::UI))
		return;

	const HSCRIPT hFunction = s->LookupFunction(SETUP_GEN_ELEMENTS_CALLBACK, nullptr);

	if (!hFunction)
		return;

	ScriptVariant_t params;
	s->CreateTable(params);

	const HSCRIPT hParams = params;
	s->SetValueString(hParams, "image", svImage.c_str());
	s->SetValueString(hParams, "imageOverlay", svOverlay.c_str());

	const ScriptVariant_t args[] = { hParams, nGeneration, nRank, bPlayingRanked };
	ScriptVariant_t result;

	if (s->ExecuteFunction(hFunction, args, static_cast<int>(std::size(args)), &result, nullptr) == SCRIPT_DONE
		&& !(result.m_type == ScriptFieldType_t::FIELD_BOOLEAN && !result.m_bool))
	{
		for (const auto& [pszKey, pValue] : { std::pair{ "image", &svImage }, std::pair{ "imageOverlay", &svOverlay } })
		{
			ScriptVariant_t value;

			if (s->GetValue(hParams, pszKey, &value))
			{
				if (value.m_type == ScriptFieldType_t::FIELD_CSTRING && value.m_pszString)
					*pValue = value.m_pszString;

				s->ReleaseValue(value);
			}
		}
	}

	s->ReleaseValue(result);
	s->ReleaseValue(params);
	s->ReleaseFunction(hFunction);
}

//-----------------------------------------------------------------------------
// Purpose: the stock generation icon; none for a negative generation
//-----------------------------------------------------------------------------
static std::string PlayerList_GenerationImage(const int nGeneration)
{
	char szGeneration[64] = "";

	if (nGeneration >= 0)
		snprintf(szGeneration, sizeof(szGeneration), GENERATION_IMAGE_FORMAT, nGeneration);

	return szGeneration;
}

//-----------------------------------------------------------------------------
// Purpose: the generation elements of an entry: the stock generation icon, or
//          what the UI script chose for it. The script is asked again when the
//          player's values change or its answer is GEN_ELEMENTS_REFRESH_SECONDS
//          old.
// Output : null off the UI VM's thread, where the script cannot be asked
//-----------------------------------------------------------------------------
static const GenElements_t* PlayerList_GetGenElements(const uint8* const pItem, const int nGeneration, const int nRank, const bool bPlayingRanked)
{
	if (!Script_IsOnVMThread(SQCONTEXT::UI))
		return nullptr;

	if (s_GenElements.size() >= GEN_ELEMENTS_CACHE_LIMIT && !s_GenElements.contains(pItem))
		s_GenElements.clear();

	const double flNow = Plat_FloatTime();
	GenElements_t& elements = s_GenElements[pItem];

	if (elements.m_flRefreshTime > flNow && elements.m_nGeneration == nGeneration
		&& elements.m_nRank == nRank && elements.m_bPlayingRanked == bPlayingRanked)
	{
		return &elements;
	}

	elements.m_nGeneration = nGeneration;
	elements.m_nRank = nRank;
	elements.m_bPlayingRanked = bPlayingRanked;
	elements.m_flRefreshTime = flNow + GEN_ELEMENTS_REFRESH_SECONDS;
	elements.m_svImage = PlayerList_GenerationImage(nGeneration);
	elements.m_svOverlay.clear();

	PlayerList_RunGenElementsCallback(nGeneration, nRank, bPlayingRanked, elements.m_svImage, elements.m_svOverlay);
	return &elements;
}

//-----------------------------------------------------------------------------
// Purpose: shows an image, setting it only when it changed
//-----------------------------------------------------------------------------
static void PlayerList_SetImage(void* const pImagePanel, const std::string& svImage)
{
	if (!pImagePanel)
		return;

	const char* const pszCurrent = Field<const char*>(pImagePanel, IMAGEPANEL_IMAGE_NAME_OFFSET);

	if (svImage != (pszCurrent ? pszCurrent : ""))
		CallSlot<void>(pImagePanel, IMAGEPANEL_SET_IMAGE_SLOT, svImage.c_str());

	CallSlot<void>(pImagePanel, PANEL_SET_VISIBLE_SLOT, !svImage.empty());
}

//-----------------------------------------------------------------------------
// Purpose: the stock update, then the generation icon the UI script chooses
//-----------------------------------------------------------------------------
DECLARE_HOOK(PlayerListItem_Update, "client.dll + 0x4011A0 : 40 55 53 48 8D AC 24 78 FB FF FF 48 81 EC 88 05 00 00 80 B9 01 05 00 00 00",
	[](auto& hook, uint8* const pItem) -> void
{
	hook.Original(pItem);

	void* const pGenImage = Field<void*>(pItem, PLAYERLISTITEM_GEN_IMAGE_OFFSET);

	if (Field<bool>(pItem, PLAYERLISTITEM_PENDING_OFFSET) || !pGenImage)
		return;

	const uint8* const pPlayer = PlayerList_GetPlayer(pItem);

	if (!pPlayer)
		return;

	// The stock update sets the elements only when the lists are rebuilt, so
	// an icon the script replaced is put back here.
	const int nGeneration = Field<int>(pPlayer, CLIENT_PLAYER_GENERATION_OFFSET);
	const GenElements_t* const pElements = PlayerList_GetGenElements(pItem, nGeneration,
		Field<int>(pPlayer, CLIENT_PLAYER_RANK_OFFSET), Field<bool>(pPlayer, CLIENT_PLAYER_PLAYING_RANKED_OFFSET));

	if (pElements)
	{
		PlayerList_SetImage(pGenImage, pElements->m_svImage);
		PlayerList_SetImage(Field<void*>(pItem, PLAYERLISTITEM_GEN_OVERLAY_OFFSET), pElements->m_svOverlay);
		return;
	}

	PlayerList_SetImage(pGenImage, PlayerList_GenerationImage(nGeneration));
	PlayerList_SetImage(Field<void*>(pItem, PLAYERLISTITEM_GEN_OVERLAY_OFFSET), std::string());
}, [] { return !IsDedicated(); });

ON_DLL_LOAD_CLIENT("client.dll", PlayerListRankBindings, [](CModule&)
{
	s_pEntityList = g_ClientDll.Offset(CLIENT_ENTITY_LIST_OFFSET).RCast<const uint8*>();
});
