//=============================================================================//
//
// Purpose: Titanfall Online's native VScript manager and lifecycle hook entries
//
//=============================================================================//
#ifndef SCRIPTMANAGER_H
#define SCRIPTMANAGER_H

#include "tier0/platform.h"

#include "vscript/ivscript.h"

// The native RTTI chain is CTier1AppSystem<IScriptManager, 0>,
// CTier0AppSystem<IScriptManager>, CBaseAppSystem<IScriptManager>, IScriptManager,
// IAppSystem. Those implementation bases add no storage in TFO; their inherited
// slots are declared here against the public Source-derived interface.
// The singleton is link-initialized at launcher.dll + 0xE9948. Its only storage
// is the native vptr; library connections, convar registration and the active-VM
// execution stack are module globals, not manager members.
class CScriptManager : public IScriptManager
{
public:
	CScriptManager() = delete;
	CScriptManager(const CScriptManager&) = delete;
	CScriptManager& operator=(const CScriptManager&) = delete;
	~CScriptManager() = delete;

	// Native-owned implementations, in the exact eleven-slot vtable order.
	// No virtual destructor: IAppSystem's native ABI has none.
	bool Connect(CreateInterfaceFn factory) override;                         // 0
	void Disconnect() override;                                             // 1
	void* QueryInterface(const char* pszInterfaceName) override;              // 2
	InitReturnVal_t Init() override;                                         // 3
	void Shutdown() override;                                               // 4
	const AppSystemInfo_t* GetDependencies() override;                        // 5
	AppSystemTier_t GetTier() const override;                                // 6
	void Reconnect(CreateInterfaceFn factory, const char* pszInterfaceName) override; // 7
	IScriptVM* CreateVM(ScriptLanguage_t language, SQCONTEXT context, float flInitialTime) override; // 8
	void DestroyVM(IScriptVM* pVM) override;                                  // 9
	IScriptVM* GetCurrentVM() override;                                      // 10

	// Direct hook bodies must be static explicit-receiver overloads. Taking a
	// pointer to either virtual overload above would select a dispatch thunk
	// and recurse through the native object's vtable.
	static IScriptVM* CreateVM(CScriptManager* pManager, ScriptLanguage_t language,
		SQCONTEXT context, float flInitialTime);
	static void DestroyVM(CScriptManager* pManager, IScriptVM* pVM);
};

constexpr size_t SCRIPTMANAGER_OBJECT_SIZE = 0x8;
constexpr size_t SCRIPTMANAGER_VTABLE_SLOTS = 11;
static_assert(sizeof(CScriptManager) == SCRIPTMANAGER_OBJECT_SIZE);

inline IScriptVM* (*v_CScriptManager__CreateVM)(CScriptManager* pManager,
	ScriptLanguage_t language, SQCONTEXT context, float flInitialTime);
inline void (*v_CScriptManager__DestroyVM)(CScriptManager* pManager, IScriptVM* pVM);

#endif // SCRIPTMANAGER_H
