//=============================================================================//
// Purpose: Authored player-class arms in the native viewmodel lifecycle.
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/c_baseviewmodel.h"
#include "game/client/c_baseplayer.h"
#include "engine/staticclasssystem.h"

static void(*C_BaseViewModel__UpdateArmsModel)(C_BaseViewModel*);
static C_BaseAnimating*(*C_BaseViewModel__GetArmsModel)(C_BaseViewModel*);

namespace ViewModelArms
{
constexpr int TEAM_MILITIA = 3;

EngineStdString_t& Override(C_BaseViewModel* const viewModel)
{
	return *reinterpret_cast<EngineStdString_t*>(reinterpret_cast<byte*>(viewModel) + 0x2438);
}

const char* CachedName(const C_BaseViewModel* const viewModel)
{
	return reinterpret_cast<const char*>(viewModel) + 0x23F4;
}

int& CachedSkin(C_BaseViewModel* const viewModel)
{
	return *reinterpret_cast<int*>(reinterpret_cast<byte*>(viewModel) + 0x2434);
}

const StaticClassModel_t* Select(C_BaseViewModel* const viewModel, const StaticClassModel_t** const nativeModel)
{
	C_BaseEntity* const owner = viewModel->GetViewModelOwner();
	C_BasePlayer* const player = owner ? owner->MyPlayerPointer() : nullptr;
	if (!player)
		return nullptr;

	const int index = player->GetPlayerSettingsIndex();
	if (index < 0 || index >= static_cast<int>(STATIC_CLASS_RECORD_COUNT))
		return nullptr;

	*nativeModel = &g_pStaticClassRecords[index].m_ArmsModel;
	if (Override(viewModel).IsEmpty() && player->GetTeamNumber() == TEAM_MILITIA)
	{
		const StaticClassModel_t& militia = StaticClassSystem_GetDeltaModels(index).m_ArmsModelMilitia;
		if (!militia.m_Name.IsEmpty())
			return &militia;
	}
	return *nativeModel;
}

// +0x125910 only reads its override string. Borrow the class-owned name for
// this synchronous call, retaining native creation/destruction, parenting and
// titan tinting. Never mutate the shared class record or allocate another name.
class ScopedName
{
public:
	ScopedName(EngineStdString_t& destination, const EngineStdString_t& name)
		: m_Destination(destination), m_Saved(destination)
	{
		m_Destination = name;
	}
	~ScopedName() { m_Destination = m_Saved; }
private:
	EngineStdString_t& m_Destination;
	EngineStdString_t m_Saved;
};
}

C_BaseAnimating* C_BaseViewModel::GetArmsModel()
{
	return C_BaseViewModel__GetArmsModel(this);
}

void C_BaseViewModel::UpdateArmsModel()
{
	const StaticClassModel_t* nativeModel;
	const StaticClassModel_t* const selected = ViewModelArms::Select(this, &nativeModel);
	if (!selected || selected == nativeModel)
	{
		C_BaseViewModel__UpdateArmsModel(this);
		return;
	}

	// Native compares its single class skin against the cached skin before
	// recreating an attachment. Normalize that comparison only for an existing
	// matching name; the completed cache and attachment retain the selected skin.
	if (Q_stricmp(ViewModelArms::CachedName(this), selected->m_Name.String()) == 0)
		ViewModelArms::CachedSkin(this) = nativeModel->m_nSkin;
	{
		ViewModelArms::ScopedName name(ViewModelArms::Override(this), selected->m_Name);
		C_BaseViewModel__UpdateArmsModel(this);
	}
	if (C_BaseAnimating* const arms = GetArmsModel())
	{
		arms->SetSkin(selected->m_nSkin);
		ViewModelArms::CachedSkin(this) = selected->m_nSkin;
	}
}

void C_BaseViewModel::UpdateArmsModelIfNeeded()
{
	// Native removes attachments from model-less/unused viewmodel slots.
	if (*reinterpret_cast<const uint16*>(reinterpret_cast<const byte*>(this) + 0x240) == 0)
		return;

	const StaticClassModel_t* nativeModel;
	const StaticClassModel_t* const selected = ViewModelArms::Select(this, &nativeModel);
	if (!selected)
		return;

	const EngineStdString_t& override = ViewModelArms::Override(this);
	const char* const name = override.IsEmpty() ? selected->m_Name.String() : override.String();
	if (Q_stricmp(ViewModelArms::CachedName(this), name) != 0 || ViewModelArms::CachedSkin(this) != selected->m_nSkin)
		UpdateArmsModel();
}

ON_DLL_LOAD_CLIENT("client.dll", VClientViewModelArmsBindings, [](CModule& module)
{
	Module_CheckedRVA(module, 0x125CE0, "48 83 EC 38 48 63 91 F0 23 00 00 85 D2 74 6C").GetPtr(C_BaseViewModel__GetArmsModel);
});

DECLARE_HOOK(VClientViewModelArms,
	"client.dll + 0x125910 : 48 8B C4 56 57 41 55 41 56 41 57 48 83 EC 50",
	&C_BaseViewModel__UpdateArmsModel, &C_BaseViewModel::UpdateArmsModel);
