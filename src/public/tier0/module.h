#ifndef MODULE_H
#define MODULE_H
#include "tier0/platform.h"
#include "windows/peb.h"
#include "tier0/sigmaker.h"

class CModule
{
public:
	struct ModuleSections_t
	{
		ModuleSections_t(void) = default;
		ModuleSections_t(QWORD pSectionBase, size_t nSectionSize) :
			m_pSectionBase(pSectionBase), m_nSectionSize(nSectionSize) {}

		inline bool IsSectionValid(void) const { return m_nSectionSize != 0; }

		QWORD       m_pSectionBase; // Start address of section.
		size_t      m_nSectionSize; // Size of section.
	};
	typedef unordered_map<string, ModuleSections_t> ModuleSectionsMap_t;

	CModule(void) = default;
	CModule(const char* szModuleName);
	CModule(const QWORD nModuleBase);

	void InitFromName(const char* szModuleName);
	void InitFromBase(const QWORD nModuleBase);

	void LoadSections();

	// True once the module got mapped and this handle was initialized.
	inline bool IsLoaded(void) const { return m_pModuleBase != 0; }

	// Forgets the module once the loader reports that it is being unmapped.
	inline void MarkUnloaded(void) { m_pModuleBase = 0; m_nModuleSize = 0; m_ModuleSections.clear(); }

	// Address of a fixed RVA in this build of the module. The bytes at that
	// address must match the expected pattern ('?' in the mask skips a byte);
	// a mismatch means the file is not the supported build and is fatal.
	template<class PatternArray, class MaskArray>
	CMemory GetCheckedRVA(const QWORD nRVA, const PatternArray& pattern, const MaskArray& mask, const char* const szSymbol) const
	{
		return GetCheckedRVA_Impl(nRVA, pattern.data(), mask.data(), pattern.size(), szSymbol);
	}

	CMemory GetCheckedRVA_Impl(const QWORD nRVA, const uint8* pExpected, const char* szMask, const size_t nExpectedLen, const char* const szSymbol) const;

	// Address of a fixed RVA with no byte check, for data.
	inline CMemory Offset(const QWORD nRVA) const { return CMemory(m_pModuleBase + nRVA); }

	template<class PatternArray, class MaskArray>
	CMemory FindPatternSIMD(const PatternArray& pattern, const MaskArray& mask, const ModuleSections_t* moduleSection = nullptr) const
	{
		return FindPatternSIMD_Impl(pattern.data(), mask.data(), pattern.size(), moduleSection);
	}

	CMemory FindPatternSIMD_Impl(const uint8* szPattern, const char* szMask, const size_t patternLen, const ModuleSections_t* moduleSection = nullptr) const;
	CMemory FindString(const char* szString, const ptrdiff_t occurrence = 1, bool nullTerminator = false) const;
	CMemory FindStringReadOnly(const char* szString, bool nullTerminator) const;
	CMemory FindFreeDataPage(const size_t nSize) const;

	CMemory          GetVirtualMethodTable(const char* szTableName, const size_t nRefIndex = 0);

	static CMemory   GetImportedSymbol(QWORD pModuleBase, const char* szModuleName, const char* szSymbolName, const bool bGetSymbolReference);
	inline CMemory   GetImportedSymbol(const char* szModuleName, const char* szSymbolName, const bool bGetSymbolReference) const
	{ return GetImportedSymbol(m_pModuleBase, szModuleName, szSymbolName, bGetSymbolReference); }

	static CMemory   GetExportedSymbol(QWORD pModuleBase, const char* szSymbolName);
	inline CMemory   GetExportedSymbol(const char* szSymbolName) const
	{ return GetExportedSymbol(m_pModuleBase, szSymbolName); }

	inline const CModule::ModuleSections_t& GetSectionByName(const char* szSectionName) const
	{ return m_ModuleSections.at(szSectionName); }

	inline const ModuleSectionsMap_t& GetSections() const { return m_ModuleSections; }
	inline QWORD         GetModuleBase(void) const { return m_pModuleBase; }
	inline DWORD         GetModuleSize(void) const { return m_nModuleSize; }
	inline const string& GetModuleName(void) const { return m_ModuleName; }
	inline QWORD         GetRVA(const QWORD nAddress) const { return (nAddress - GetModuleBase()); }


	inline        IMAGE_DOS_HEADER* GetDOSHeader() const { return GetDOSHeader(m_pModuleBase); }
	inline static IMAGE_DOS_HEADER* GetDOSHeader(QWORD pModuleBase)
	{ return reinterpret_cast<IMAGE_DOS_HEADER*>(pModuleBase); }

	inline        IMAGE_NT_HEADERS64* GetNTHeaders() const { return GetNTHeaders(m_pModuleBase); }
	inline static IMAGE_NT_HEADERS64* GetNTHeaders(QWORD pModuleBase)
	{ return reinterpret_cast<IMAGE_NT_HEADERS64*>(pModuleBase + GetDOSHeader(pModuleBase)->e_lfanew); }

	// https://en.wikipedia.org/wiki/Win32_Thread_Information_Block
	inline static PEB64* GetProcessEnvironmentBlock()
	{ return reinterpret_cast<PEB64*>(NtCurrentPeb()); }

	inline static TEB64* GetThreadEnvironmentBlock()
	{ return reinterpret_cast<TEB64*>(NtCurrentTeb()); }

	void                 UnlinkFromPEB(void) const;

private:
	CMemory FindPatternSIMD(const uint8* pPattern, const char* szMask, const size_t nPatternLen,
		const ModuleSections_t* moduleSection = nullptr, const size_t nOccurrence = 0) const;

	QWORD                m_pModuleBase;
	DWORD                m_nModuleSize;
	string               m_ModuleName;
	ModuleSectionsMap_t  m_ModuleSections;
};

// Helper to turn "48 BC ??" into "\x48\xBC\x00", "xx?" at compile time while discarding
// the original string literals from the binary.
#define Module_FindPattern( moduleHandle, pattern ) ([&]() { \
	static constexpr auto sig = SigMaker_CreateCodeSignature( SigMaker_CaptureStrSignature( pattern ) ); \
	return moduleHandle.FindPatternSIMD( sig.GetData(), sig.GetMask() ); \
}())

// Resolves 'rva' in 'moduleHandle' after checking that the code there starts
// with 'pattern' (same "48 89 ?? ..." syntax as Module_FindPattern). Every
// engine function and patch site is declared this way: the SDK targets one
// fixed build of each game module, so addresses are constants, and the byte
// check turns a wrong file into a startup error instead of a corrupted game.
#define Module_CheckedRVA( moduleHandle, rva, pattern ) ([&]() { \
	static constexpr auto sig = SigMaker_CreateCodeSignature( SigMaker_CaptureStrSignature( pattern ) ); \
	return moduleHandle.GetCheckedRVA( rva, sig.GetData(), sig.GetMask(), #rva ); \
}())

#endif // MODULE_H