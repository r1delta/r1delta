#include "core/stdafx.h"
#include "tier1/KeyValues.h"
#include "vstdlib/ikeyvaluessystem.h"

// These bindings operate on the engine's native node layout. Keep allocation
// with KeyValuesSystem and teardown with the matching native deleteThis.
static KeyValues*(*KeyValues__KeyValues)(KeyValues*, const char*);
static KeyValues*(*KeyValues__FindKey)(KeyValues*, const char*, bool);
static void(*KeyValues__SetStringValue)(KeyValues*, const char*);
static void(*KeyValues__deleteThis)(KeyValues*);


static KeyValues*(*MaterialSystemKeyValues__KeyValues)(KeyValues*, const char*);
static void(*MaterialSystemKeyValues__CopySubkeys)(KeyValues*, const KeyValues*);
static void(*MaterialSystemKeyValues__RemoveEverything)(KeyValues*);

static IKeyValuesSystem* MaterialSystemKeyValuesSystem()
{
	using KeyValuesSystemFn = IKeyValuesSystem* (*)();
	static const KeyValuesSystemFn pfnSystem =
		g_VstdlibDll.GetExportedSymbol("KeyValuesSystem").RCast<KeyValuesSystemFn>();
	return pfnSystem ? pfnSystem() : nullptr;
}

KeyValues* KeyValues::CreateMaterialSystem(const char* pszName)
{
	IKeyValuesSystem* pSystem = MaterialSystemKeyValuesSystem();
	if (!pSystem)
		return nullptr;
	KeyValues* pMemory = static_cast<KeyValues*>(pSystem->AllocKeyValuesMemory(80));
	if (!pMemory)
		return nullptr;
	KeyValues* pResult = MaterialSystemKeyValues__KeyValues(pMemory, pszName);
	if (!pResult)
		pSystem->FreeKeyValuesMemory(pMemory);
	return pResult;
}

void KeyValues::CopySubkeysMaterialSystem(const KeyValues* pSource)
{
	MaterialSystemKeyValues__CopySubkeys(this, pSource);
}

void KeyValues::RemoveEverythingMaterialSystem()
{
	MaterialSystemKeyValues__RemoveEverything(this);
}

void KeyValues::DeleteMaterialSystem()
{
	RemoveEverythingMaterialSystem();
	if (IKeyValuesSystem* pSystem = MaterialSystemKeyValuesSystem())
		pSystem->FreeKeyValuesMemory(this);
}

void KeyValues::SetInt(const char* pszKeyName, int nValue)
{
	static_assert(offsetof(KeyValues, m_iValue) == 0x18);
	static_assert(offsetof(KeyValues, m_iDataType) == 0x28);
	KeyValues* pKey = FindKey(pszKeyName, true);
	if (pKey)
	{
		pKey->m_iValue = nValue;
		pKey->m_iDataType = TYPE_INT;
	}
}

ON_DLL_LOAD("materialsystem_dx11.dll", MaterialSystemKeyValuesBindings, [](CModule& module)
{
	Module_CheckedRVA(module, 0xFDAE0, "48 89 5C 24 10 57 48 83 EC 20 81 21 00 00 00 FF").GetPtr(MaterialSystemKeyValues__KeyValues);
	Module_CheckedRVA(module, 0xFEBF0, "40 55 56 57 48 81 EC 30 01 00 00 48 C7 44 24 20 FE FF FF FF").GetPtr(MaterialSystemKeyValues__CopySubkeys);
	Module_CheckedRVA(module, 0xFDB70, "40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 40").GetPtr(MaterialSystemKeyValues__RemoveEverything);
});
KeyValues* KeyValues::Create(const char* pszName)
{
	using KeyValuesSystem_t = IKeyValuesSystem* (*)();
	static const KeyValuesSystem_t pfnKeyValuesSystem =
		g_VstdlibDll.GetExportedSymbol("KeyValuesSystem").RCast<KeyValuesSystem_t>();

	if (!pfnKeyValuesSystem)
		Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE, "vstdlib.dll does not export KeyValuesSystem\n");

	IKeyValuesSystem* const pSystem = pfnKeyValuesSystem();
	KeyValues* const pMemory = static_cast<KeyValues*>(pSystem->AllocKeyValuesMemory(80));
	return KeyValues__KeyValues(pMemory, pszName);
}

KeyValues* KeyValues::FindKey(const char* pszName, bool bCreate)
{
	return KeyValues__FindKey(this, pszName, bCreate);
}

void KeyValues::SetStringValue(const char* pszValue)
{
	KeyValues__SetStringValue(this, pszValue);
}

void KeyValues::deleteThis()
{
	KeyValues__deleteThis(this);
}

void KeyValues::deleteThis(KeyValues* pKeyValues)
{
	KeyValues__deleteThis(pKeyValues);
}

ON_DLL_LOAD("engine.dll", KeyValuesBindings, [](CModule& module)
{
	Module_CheckedRVA(module, 0x26FD30, "48 89 5C 24 10 57 48 83 EC 20 81 21 00 00 00 FF").GetPtr(KeyValues__KeyValues);
	Module_CheckedRVA(module, 0x2714F0, "44 88 44 24 18 55 56 57 48 81 EC 30 01 00 00").GetPtr(KeyValues__FindKey);
	Module_CheckedRVA(module, 0x272030, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B F1").GetPtr(KeyValues__SetStringValue);
	Module_CheckedRVA(module, 0x2723D0, "48 85 C9 74 30 53 48 83 EC 30 48 C7 44 24 20 FE FF FF FF").GetPtr(KeyValues__deleteThis);
	LogFunAdr("KeyValues::KeyValues", KeyValues__KeyValues);
	LogFunAdr("KeyValues::FindKey", KeyValues__FindKey);
	LogFunAdr("KeyValues::SetStringValue", KeyValues__SetStringValue);
	LogFunAdr("KeyValues::deleteThis", KeyValues__deleteThis);
});
