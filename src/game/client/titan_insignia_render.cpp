//=============================================================================//
//
// Purpose: Draws custom Titan insignias (see titan_insignia_render.h).
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "filesystem/addonimage_vtf.h"
#include "filesystem/runtimefiles.h"
#include "game/client/ffa_targeting_client.h"
#include "game/client/c_baseplayer.h"
#include "game/client/materialproxy.h"
#include "game/shared/util_shared.h"
#include "iclientrenderable.h"
#include "iclientunknown.h"
#include "materialsystem/imaterial.h"
#include "materialsystem/imaterialsystem.h"
#include "materialsystem/imaterialinternal.h"
#include "materialsystem/itexture.h"
#include "game/client/titan_insignia_render.h"

#include <array>
#include <atomic>
#include <string_view>
#include <unordered_map>

constexpr char FINDMATERIAL_PATH_ID[] = "MOD";
constexpr int FINDMATERIAL_CONTEXT = 11;
// FindVar's second argument as client.dll's texture proxies pass it for $basetexture.
constexpr int FINDVAR_TEXTURE = 8;
constexpr MaterialVarHandle_t INVALID_MATERIAL_VAR = -1;


// Decals bind with a player index instead of a renderable (CPlayerLogoProxy::OnBind).
constexpr uintp PROXY_MAX_PLAYER_INDEX = 0xFFFF;

// Insignias received from servers that the client keeps; its own and the menu's do not count.
constexpr size_t MAX_REMOTE_INSIGNIAS = 128;

constexpr char PROXY_NAME[] = "R1DeltaTitanInsignia";
constexpr std::string_view FILES_FOLDER = "materials/models/r1delta/insignia/";
// Menu image panels name materials relative to materials/vgui.
constexpr std::string_view MENU_FILES_FOLDER = "materials/vgui/r1delta/insignia/";
constexpr char MATERIAL_FOLDER[] = "models/r1delta/insignia/";
constexpr char MENU_IMAGE_FOLDER[] = "r1delta/insignia/";


static bool s_bInstalled = false;

//-----------------------------------------------------------------------------
// Insignia files by id and the materials loaded from them
//-----------------------------------------------------------------------------
// Main thread only.
struct InsigniaMaterial_t
{
	IMaterialInternal* m_pMaterial = nullptr;
	ITexture* m_pTexture = nullptr;
	bool m_bFailed = false;
};

static std::unordered_map<std::string, InsigniaMaterial_t> s_Materials;
static size_t s_nRemoteInsignias = 0;
static std::array<std::string, TitanInsigniaRender::kMaxPlayers + 1> s_Assigned;

// What OnBind reads, published by Frame(). Textures stay valid: their
// materials are referenced for the rest of the process.
static std::array<std::atomic<void*>, TitanInsigniaRender::kMaxPlayers + 1> s_Players{};
static std::array<std::atomic<ITexture*>, TitanInsigniaRender::kMaxPlayers + 1> s_Textures{};

//-----------------------------------------------------------------------------
// Purpose: IMaterialProxy as client.dll's CMaterialProxyDict creates it and
//          the material system drives it. The vtable is the game's:
//          [0] Init, [1] OnBind, [2] Release (drops what the proxy holds; the
//          material system frees it through its factory), [3] GetMaterial,
//          [4] Clone, [5] the deleting destructor.
//-----------------------------------------------------------------------------
class CInsigniaProxy final : public IMaterialProxy
{
public:
	bool Init(IMaterial* pMaterial, KeyValues* /*pKeyValues*/) override
	{
		m_pMaterial = pMaterial;
		m_nVar = pMaterial->FindVar("$basetexture", FINDVAR_TEXTURE, 0);

		// Failing here would have the material system delete the proxy through the factory; the
		// stock insignia materials always have the parameter.
		return m_nVar != INVALID_MATERIAL_VAR;
	}

	void OnBind(void* pRenderable) override
	{
		if (!m_pStock)
		{
			// Held while this proxy can put the texture back: setting a custom one may drop the
			// material's own reference to it.
			m_pStock = m_pMaterial->GetTextureValue(m_nVar);

			if (m_pStock)
				m_pStock->IncrementReferenceCount();
		}

		const bool bIsRenderable = reinterpret_cast<uintp>(pRenderable) > PROXY_MAX_PLAYER_INDEX;
		ITexture* const pCustom = bIsRenderable ? TextureFor(static_cast<IClientRenderable*>(pRenderable)) : nullptr;
		m_pMaterial->SetTextureValue(m_nVar, pCustom ? pCustom : m_pStock);
	}

	void Release() override
	{
		ReleaseStock();
	}

	IMaterial* GetMaterial() override
	{
		return m_pMaterial;
	}

	// A copy for a material instance of the material this proxy serves.
	CInsigniaProxy* Clone(IMaterial* pMaterial) override
	{
		CInsigniaProxy* const pClone = new CInsigniaProxy();
		pClone->m_pMaterial = pMaterial;
		pClone->m_nVar = m_nVar;
		return pClone;
	}

	~CInsigniaProxy() override
	{
		ReleaseStock();
	}

private:
	static ITexture* TextureFor(IClientRenderable* const pRenderable)
	{
		IClientUnknown* const pUnknown = pRenderable->GetIClientUnknown();
		C_BaseEntity* const pEntity = pUnknown ? pUnknown->GetBaseEntity() : nullptr;
		void* const pPlayer = pEntity ? FfaClient_ResolveOwningPlayer(pEntity) : nullptr;

		if (!pPlayer)
			return nullptr;

		for (int nIndex = 1; nIndex <= TitanInsigniaRender::kMaxPlayers; ++nIndex)
		{
			if (s_Players[nIndex].load(std::memory_order_acquire) == pPlayer)
				return s_Textures[nIndex].load(std::memory_order_acquire);
		}

		return nullptr;
	}

	void ReleaseStock()
	{
		if (!m_pStock)
			return;

		m_pStock->DecrementReferenceCount();
		m_pStock = nullptr;
	}

	IMaterial* m_pMaterial = nullptr;
	MaterialVarHandle_t m_nVar = INVALID_MATERIAL_VAR;
	// The texture the VMT names, captured before this proxy first changes it.
	ITexture* m_pStock = nullptr;
};

static IMaterialProxy* CreateProxy()
{
	return new CInsigniaProxy();
}

//-----------------------------------------------------------------------------
// Purpose: the VMT of the insignia material: the stock insignia materials'
//          parameters, so the texture loads the way theirs do
//-----------------------------------------------------------------------------
static std::string BuildVmt(const std::string& svId)
{
	return "\"VertexLitGeneric\"\n{\n"
		"\t\"$decal\" \"1\"\n"
		"\t\"$decalscale\" \".25\"\n"
		"\t\"$surfaceprop\" \"metal\"\n"
		"\t\"$basetexture\" \"" + std::string(MATERIAL_FOLDER) + svId + "\"\n"
		"\t\"$translucent\" \"1\"\n}\n";
}

static FileBytes_t MakeBytes(const std::string& svText)
{
	return std::make_shared<const std::vector<uint8>>(svText.begin(), svText.end());
}

//-----------------------------------------------------------------------------
// Purpose: loads the insignia's material so its texture exists, and keeps it
//          referenced for the rest of the process
//-----------------------------------------------------------------------------
static void LoadMaterial(const std::string& svId, InsigniaMaterial_t& entry)
{
	IMaterialSystem* const pMaterials = g_pMaterialSystem;

	if (!pMaterials)
		return;

	const std::string svName = MATERIAL_FOLDER + svId;
	IMaterialInternal* const pMaterial = static_cast<IMaterialInternal*>(pMaterials->FindMaterialWithPathID(
		svName.c_str(), FINDMATERIAL_PATH_ID, nullptr, FINDMATERIAL_CONTEXT, true, nullptr));

	if (!pMaterial || pMaterial->IsErrorMaterial())
	{
		Warning(eDLL_T::CLIENT, "R1Delta: custom Titan insignia material %s did not load\n", svName.c_str());
		entry.m_bFailed = true;
		return;
	}

	const MaterialVarHandle_t nVar = pMaterial->FindVar("$basetexture", FINDVAR_TEXTURE, 0);
	ITexture* const pTexture = nVar != INVALID_MATERIAL_VAR ? pMaterial->GetTextureValue(nVar) : nullptr;

	if (!pTexture)
	{
		Warning(eDLL_T::CLIENT, "R1Delta: custom Titan insignia material %s has no texture\n", svName.c_str());
		entry.m_bFailed = true;
		return;
	}

	pMaterial->ArtificialAddRef();
	entry.m_pMaterial = pMaterial;
	entry.m_pTexture = pTexture;
}

static CMaterialProxyDict* (*CMaterialProxyDict__Get)();

CMaterialProxyDict* CMaterialProxyDict::Get()
{
	return CMaterialProxyDict__Get();
}

bool TitanInsigniaRender::Install()
{
	if (s_bInstalled)
		return true;

	if (!CMaterialProxyDict__Get)
	{
		Warning(eDLL_T::CLIENT, "R1Delta: custom Titan insignias unavailable: client.dll's material proxy dictionary is not resolved\n");
		return false;
	}

	CMaterialProxyDict* const pDict = CMaterialProxyDict::Get();
	pDict->Add(PROXY_NAME, &CreateProxy);

	s_bInstalled = true;
	return true;
}

bool TitanInsigniaRender::IsInstalled()
{
	return s_bInstalled;
}

bool TitanInsigniaRender::Add(const std::string& svId, const TitanInsignia::TopMip& mip, const bool bLocal)
{
	if (!s_bInstalled)
		return false;

	if (Has(svId))
		return true;

	if (!bLocal && s_nRemoteInsignias >= MAX_REMOTE_INSIGNIAS)
	{
		static bool s_bWarned = false;

		if (!s_bWarned)
		{
			s_bWarned = true;
			Warning(eDLL_T::CLIENT, "R1Delta: this game received %zu custom Titan insignias; further ones show the stock insignia\n",
				MAX_REMOTE_INSIGNIAS);
		}

		return false;
	}

	std::vector<uint8> vtf = TitanInsignia::BuildVtf(mip);

	if (vtf.empty())
		return false;

	const std::string svTexture = MATERIAL_FOLDER + svId;

	RuntimeFiles_Set(std::string(FILES_FOLDER) + svId + ".vtf", std::make_shared<const std::vector<uint8>>(std::move(vtf)));
	RuntimeFiles_Set(std::string(FILES_FOLDER) + svId + ".vmt", MakeBytes(BuildVmt(svId)));
	RuntimeFiles_Set(std::string(MENU_FILES_FOLDER) + svId + ".vmt", MakeBytes(AddonImage_BuildVmt(svTexture)));

	s_Materials.emplace(svId, InsigniaMaterial_t{});

	if (!bLocal)
		++s_nRemoteInsignias;

	return true;
}

bool TitanInsigniaRender::Has(const std::string& svId)
{
	return s_Materials.contains(svId);
}

std::string TitanInsigniaRender::MenuImage(const std::string& svId)
{
	return MENU_IMAGE_FOLDER + svId;
}

void TitanInsigniaRender::Assign(const int nEntityIndex, const std::string& svId)
{
	if (nEntityIndex >= 1 && nEntityIndex <= kMaxPlayers)
		s_Assigned[nEntityIndex] = svId;
}

void TitanInsigniaRender::ClearAssignments()
{
	for (std::string& svId : s_Assigned)
		svId.clear();
}

void TitanInsigniaRender::Frame(const bool bShowOthers)
{
	if (!s_bInstalled)
		return;

	for (auto& [svId, entry] : s_Materials)
	{
		if (!entry.m_pMaterial && !entry.m_bFailed)
			LoadMaterial(svId, entry);
	}

	C_BasePlayer* const pLocal = C_BasePlayer::GetLocalPlayer(-1);

	for (int nIndex = 1; nIndex <= kMaxPlayers; ++nIndex)
	{
		void* pPlayer = nullptr;
		ITexture* pTexture = nullptr;

		if (!s_Assigned[nIndex].empty())
		{
			pPlayer = v_UTIL_PlayerByIndex(nIndex);
			const auto found = s_Materials.find(s_Assigned[nIndex]);

			if (pPlayer && found != s_Materials.end() && (bShowOthers || pPlayer == pLocal))
				pTexture = found->second.m_pTexture;
		}

		s_Textures[nIndex].store(pTexture, std::memory_order_release);
		s_Players[nIndex].store(pPlayer, std::memory_order_release);
	}
}

ON_DLL_LOAD_CLIENT("client.dll", TitanInsigniaRenderBindings, [](CModule&)
{
	Module_CheckedRVA(g_ClientDll, 0x2015A0, "48 83 EC 28 65 48 8B 04 25 58 00 00 00 8B 0D ?? ?? ?? ??").GetPtr(CMaterialProxyDict__Get);
});
