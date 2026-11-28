//=============================================================================//
//
// Purpose: Call-only view of the TFO native app-system group.
//          Existing recovered declarations; no SDK-owned construction or layout.
//
//=============================================================================//
#ifndef IAPPSYSTEMGROUP_H
#define IAPPSYSTEMGROUP_H

// The launcher's app-system group (CSourceAppSystemGroup); its layout is the
// engine's CAppSystemGroup (docs/re/dedicated_host.md, section 2.1).
class CAppSystemGroup
{
public:
	int LoadModule(const char* pszDllName);
	void* AddSystem(int nModuleIndex, const char* pszInterfaceName);
	// SDK semantic name for the native launcher-owned script-manager registration.
	void AddScriptManager();
	void* FindSystem(const char* pszInterfaceName);

private:
	CAppSystemGroup() = delete;
	CAppSystemGroup(const CAppSystemGroup&) = delete;
	CAppSystemGroup& operator=(const CAppSystemGroup&) = delete;
	~CAppSystemGroup() = delete;
};

#endif // IAPPSYSTEMGROUP_H
