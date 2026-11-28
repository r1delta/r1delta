//===========================================================================//
//
// Purpose: The game's environment object, exported by its tier0 module. It
//          tells every game module where the binaries and the game data are.
//
//===========================================================================//
#ifndef TFOENVIRONMENT_H
#define TFOENVIRONMENT_H

#include "tier0/platform.h"
#include <string>

// Release MSVC wpath/wstring representation read by native directory callers.
// The returned view borrows storage; only the native object owns native strings.
struct TFOWideString_t
{
	union
	{
		wchar_t m_Buf[8];
		const wchar_t* m_pPtr;
	};
	size_t m_nSize;
	size_t m_nCapacity;
};
static_assert(sizeof(TFOWideString_t) == 0x20);
static_assert(offsetof(TFOWideString_t, m_nSize) == 0x10);
static_assert(offsetof(TFOWideString_t, m_nCapacity) == 0x18);

// TFO-only interface: tier0.dll+0x4E410 (abstract), +0x4E4F0 (concrete).
// All 27 native entries are recovered in docs/re/tier0_launcher.md section 1.2.
// There is no corresponding Valve declaration. Descriptive method names
// are [INFERENCE] from the native fields, command-line switches and callers.
class ITFOEnvironment
{
protected:
	virtual ~ITFOEnvironment() = default;                         // 0
public:
	virtual void Init(int nMode) = 0;                            // 1
	virtual int GetMode() const = 0;                             // 2
	virtual const TFOWideString_t* GetBinDirW() const = 0;         // 3
	virtual const TFOWideString_t* GetDataDirW() const = 0;        // 4
	virtual const char* GetBinDirA() const = 0;                   // 5
	virtual const char* GetDataDirA() const = 0;                  // 6
	virtual const wchar_t* GetComment() const = 0;                // 7
	virtual bool ShouldExtractVersion() const = 0;               // 8
	virtual bool IsPatchDisabled() const = 0;                    // 9
	virtual bool ShouldExtractHashes() const = 0;                // 10
	virtual int GetGameCode() const = 0;                         // 11
	virtual int GetExecuteCount() const = 0;                     // 12
	virtual bool IsStage() const = 0;                            // 13
	virtual int GetPassportType() const = 0;                     // 14
	virtual bool HasPassportArgument() const = 0;                // 15
	virtual const char* GetPassport() const = 0;                  // 16
	virtual void SetPassport(const char* pszPassport) = 0;        // 17
	virtual const char* GetSessionID() const = 0;                 // 18
	virtual int GetTesterFlag() const = 0;                       // 19
	virtual int GetInternetCafeFlag() const = 0;                 // 20
	virtual const char* GetLogFile() const = 0;                   // 21
	virtual const char* GetStageLogFile() const = 0;              // 22
	virtual bool IsAutoBot() const = 0;                          // 23
	virtual bool ShouldPauseBugTrap() const = 0;                 // 24
	virtual void SetAdapterRAM(int64 nBytes) = 0;               // 25
	virtual int64 GetAdapterRAM() const = 0;                    // 26
};


// Directories the game's environment object reports. The game's own
// executable derives them from its file path; here the executable is a
// different one in a different directory, so the SDK supplies them.
struct TFOEnvironmentDirs_t
{
	std::wstring m_svBinDir;  // Directory holding the game's modules.
	std::wstring m_svDataDir; // Data directory handed to the game's pack file system.
	std::wstring m_svBaseDir; // Installation root; the launcher makes it the working directory.
};

// Makes the game's environment report the given directories and gives it a
// passport, which the launcher requires before it starts the client. Requires
// the game's tier0 module to be loaded.
void TFOEnvironment_Init(const TFOEnvironmentDirs_t& dirs);

#endif // TFOENVIRONMENT_H
