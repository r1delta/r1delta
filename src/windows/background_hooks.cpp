//=============================================================================//
//
// Purpose: Hook diagnostics for the background test mode.
//
//=============================================================================//
#include "core/stdafx.h"
#include "windows/background_hooks.h"

static bool BackgroundHooks_IsEnabled(const HookSys::HookRegistration& hook)
{
	return hook.selected &&
		(strncmp(hook.name, "BackgroundWindow_", sizeof("BackgroundWindow_") - 1) == 0 ||
		 strncmp(hook.name, "BackgroundDialogs_", sizeof("BackgroundDialogs_") - 1) == 0);
}


size_t BackgroundHooks_Count()
{
	size_t nEnabled = 0;
	for (const auto* hook = HookSys::FirstHook(); hook; hook = hook->next)
		if (BackgroundHooks_IsEnabled(*hook)) ++nEnabled;
	return nEnabled;
}

size_t BackgroundHooks_CountPatched(string& svUnpatched)
{
	size_t nPatched = 0;

	for (const auto* hook = HookSys::FirstHook(); hook; hook = hook->next)
	{
		if (!BackgroundHooks_IsEnabled(*hook)) continue;
		if (hook->attached.load() && *hook->descriptor.original != hook->target)
		{
			++nPatched;
			continue;
		}
		svUnpatched += ' ';
		svUnpatched += hook->name;
	}

	return nPatched;
}
