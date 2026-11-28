//=============================================================================//
//
// Purpose: VGUI build factories the game's menu resources use that the
//          client lacks.
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/vgui_controls/buildfactory.h"

// CDatacenterListPanel is a vgui::ListPanel subclass that the client does not
// have; the datacenter dialog in the menu resources creates one.
static CBuildFactoryHelper s_DatacenterListPanelFactory{ nullptr, nullptr, nullptr, "CDatacenterListPanel" };

ON_DLL_LOAD_CLIENT("client.dll", VBuildFactoryBindings, [](CModule&)
{
	// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
	Module_CheckedRVA(g_ClientDll, 0x6CD050, "48 83 EC 38 48 C7 44 24 20 FE FF FF FF B9 D0 03 00 00").GetPtr(v_Create_ListPanel);
	g_ppBuildFactoryHelpers = g_ClientDll.Offset(0xC80DC0).RCast<CBuildFactoryHelper**>();
	LogFunAdr("Create_ListPanel", v_Create_ListPanel);
	LogVarAdr("CBuildFactoryHelper::m_sHelpers", g_ppBuildFactoryHelpers);
});

ON_DLL_LOAD_CLIENT_RELIESON("client.dll", VBuildFactoryPatches, VBuildFactoryBindings, [](CModule&)
{
	// This runs before the client's static initializers, which push the
	// client's own factories in front of this one on the same list.
	s_DatacenterListPanelFactory.m_CreateFunc = v_Create_ListPanel;
	s_DatacenterListPanelFactory.m_pNext = *g_ppBuildFactoryHelpers;
	*g_ppBuildFactoryHelpers = &s_DatacenterListPanelFactory;
});

ON_DLL_UNLOAD("client.dll", VBuildFactoryCleanup, [](CModule&)
{
	for (CBuildFactoryHelper** ppHelper = g_ppBuildFactoryHelpers; *ppHelper; ppHelper = &(*ppHelper)->m_pNext)
	{
		if (*ppHelper == &s_DatacenterListPanelFactory)
		{
			*ppHelper = s_DatacenterListPanelFactory.m_pNext;
			break;
		}
	}
});
