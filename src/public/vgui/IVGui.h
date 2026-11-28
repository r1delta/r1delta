//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: VGUI2 main runtime interface (VGUI_ivgui008), verified against
//          TFO vgui2.dll vftable 0x68468.
//
//===========================================================================//
#ifndef VGUI_IVGUI_H
#define VGUI_IVGUI_H

#ifdef _WIN32
#pragma once
#endif

#include "appframework/IAppSystem.h"
#include "vgui/VGUI.h"

class KeyValues;

namespace vgui
{

typedef int HContext;

enum
{
	DEFAULT_VGUI_CONTEXT = ((HContext)~0)
};

class IVGui : public IAppSystem
{
public:
	// Activates vgui message pump.
	virtual void Start() = 0;

	// Signals vgui to stop running.
	virtual void Stop() = 0;

	// Returns true if vgui is current active.
	virtual bool IsRunning() = 0;

	// Runs a single frame of vgui.
	virtual void RunFrame() = 0;

	// Broadcasts "ShutdownRequest" "id" message to all top-level panels in the app.
	virtual void ShutdownMessage(unsigned int shutdownID) = 0;

	// Panel allocation.
	virtual VPANEL AllocPanel() = 0;
	virtual void FreePanel(VPANEL panel) = 0;

	// Debugging prints.
	virtual void DPrintf(const char* format, ...) = 0;
	virtual void DPrintf2(const char* format, ...) = 0;
	virtual void SpewAllActivePanelNames() = 0;

	// Safe-pointer handle methods.
	virtual HPanel PanelToHandle(VPANEL panel) = 0;
	virtual VPANEL HandleToPanel(HPanel index) = 0;
	virtual void MarkPanelForDeletion(VPANEL panel) = 0;

	// Makes panel receive a 'Tick' message every frame (~50ms, depending on sleep times/framerate).
	virtual void AddTickSignal(VPANEL panel, int intervalMilliseconds = 0) = 0;
	virtual void RemoveTickSignal(VPANEL panel) = 0;

	// Message sending.
	virtual void PostMessage(VPANEL target, KeyValues* params, VPANEL from, float delaySeconds = 0.0f) = 0;

	// Message dispatch (slots 24 & 25 in TFO vgui2.dll 0x68468: 0x20370 & 0x20380).
	virtual void DispatchMessages() = 0;
	virtual void DispatchMessagesInternal() = 0;

	// Creates/destroys vgui contexts, which contains information
	// about which controls have mouse + key focus, for example.
	virtual HContext CreateContext() = 0;
	virtual void DestroyContext(HContext context) = 0;

	// Associates a particular panel with a vgui context.
	virtual void AssociatePanelWithContext(HContext context, VPANEL pRoot) = 0;

	// Activates a particular context, use DEFAULT_VGUI_CONTEXT to get the one normally used by VGUI.
	virtual void ActivateContext(HContext context) = 0;

	// Whether to sleep our thread or not (slot 30, +0xF0: 0x1F030).
	virtual void SetSleep(bool state) = 0;

	// Data accessor for above (slot 31, +0xF8: 0x1F040).
	virtual bool GetShouldVGuiControlSleep() = 0;

	// Returns the context associated with a panel (slot 32, +0x100: 0x1F9E0).
	virtual HContext GetContext(VPANEL pRoot) = 0;

protected:
	IVGui() = default;
	~IVGui() = default;
};

#define VGUI_IVGUI_INTERFACE_VERSION "VGUI_ivgui008"

} // namespace vgui

#endif // VGUI_IVGUI_H
