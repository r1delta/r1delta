//=============================================================================//
// Purpose: Native client player access.
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/c_baseplayer.h"
#include "game/client/c_baseviewmodel.h"

static void*(*C_BasePlayer__GetLocalPlayer)(int nSlot);
static bool(*C_BasePlayer__IsWallRunning)(const C_BasePlayer*);
static bool(*C_BasePlayer__IsZiplining)(const C_BasePlayer*);
static C_BasePlayer** s_ppCommandPlayers;
static C_BaseViewModel*(*C_BasePlayer__GetViewModel)(C_BasePlayer*, int);
static void(*C_BasePlayer__OnDataChanged)(IClientNetworkable*, DataUpdateType_t);

C_BasePlayer* C_BasePlayer::GetLocalPlayer(int nSplitScreenSlot)
{
	return static_cast<C_BasePlayer*>(C_BasePlayer__GetLocalPlayer(nSplitScreenSlot));
}

C_BasePlayer* C_BasePlayer::GetCommandPlayer(int nSplitScreenSlot)
{
	return s_ppCommandPlayers[nSplitScreenSlot];
}

bool C_BasePlayer::IsWallRunning() const
{
	return C_BasePlayer__IsWallRunning(this);
}

bool C_BasePlayer::IsZiplining() const
{
	return C_BasePlayer__IsZiplining(this);
}

C_BaseViewModel* C_BasePlayer::GetViewModel(const int index)
{
	return C_BasePlayer__GetViewModel(this, index);
}

void C_BasePlayer::OnDataChanged(IClientNetworkable* const networkable, const DataUpdateType_t type)
{
	C_BasePlayer__OnDataChanged(networkable, type);
	C_BasePlayer* const player = static_cast<C_BasePlayer*>(networkable);
	for (int index = 0; index < 2; ++index)
	{
		if (C_BaseViewModel* const viewModel = player->GetViewModel(index))
			viewModel->UpdateArmsModelIfNeeded();
	}
}

ON_DLL_LOAD_CLIENT("client.dll", VClientBasePlayerBindings, [](CModule&)
{
	Module_CheckedRVA(g_ClientDll, 0x1161C0, "48 83 EC 28 83 F9 FF 75 6C 48 8B 0D ?? ?? ?? ?? 48 85 C9 74 3E").GetPtr(C_BasePlayer__GetLocalPlayer);
	LogFunAdr("C_BasePlayer::GetLocalPlayer", C_BasePlayer__GetLocalPlayer);
	// Native active-slot getter reads this separate command-owner array.
	Module_CheckedRVA(g_ClientDll, 0x116250, "48 83 EC 28 48 8B 0D ?? ?? ?? ?? 48 85 C9 74 3E");
	s_ppCommandPlayers = g_ClientDll.Offset(0x1486FC8).RCast<C_BasePlayer**>();
	LogVarAdr("C_BasePlayer command-owner table", s_ppCommandPlayers);
	Module_CheckedRVA(g_ClientDll, 0xC0D90, "F3 0F 10 05 ?? ?? ?? ?? 0F 2F 81 BC 2D 00 00 0F").GetPtr(C_BasePlayer__IsWallRunning);
	Module_CheckedRVA(g_ClientDll, 0xC2320, "8B 81 F8 2E 00 00 83 F8 FF 74 2A 0F B7 C8 81 F9").GetPtr(C_BasePlayer__IsZiplining);
	Module_CheckedRVA(g_ClientDll, 0x1188B0, "48 89 6C 24 18 57 48 83 EC 20 48 63 EA 48 8B F9").GetPtr(C_BasePlayer__GetViewModel);
	LogFunAdr("C_BasePlayer::IsWallRunning", C_BasePlayer__IsWallRunning);
	LogFunAdr("C_BasePlayer::IsZiplining", C_BasePlayer__IsZiplining);
});

DECLARE_HOOK(VClientPlayerModelDataChanged,
	"client.dll + 0x111160 : 48 8B C4 55 41 54 41 55 41 56 41 57 48 8D A8 E8 F9 FF FF",
	&C_BasePlayer__OnDataChanged, &C_BasePlayer::OnDataChanged);
