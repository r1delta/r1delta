//======= Copyright 1996-2005, Valve Corporation, All rights reserved. ======//
//
// Purpose: 
//
// $NoKeywords: $
//===========================================================================//

#pragma once
#include "tier1/strtools.h"
#include <string>
#include "localize/ilocalize.h"
#include "tier1/utlvector.h"
#include "tier1/utlrbtree.h"
#include "tier1/utlsymbol.h"
#include "tier1/utlstring.h"
//-----------------------------------------------------------------------------
// Purpose: Maps token names to localized unicode strings
//-----------------------------------------------------------------------------
class CLocalize : public ::ILocalize
{
	typedef ::ILocalize BaseClass;

	// Methods of IAppSystem
public:
	InitReturnVal_t Init();

	// ILocalize overrides
public:
	bool AddFile( const char *fileName, const char *pPathID = NULL, bool bIncludeFallbackSearchPaths = false ) override;
	void RemoveAll() override;
	wchar_t *Find(const char *tokenName) override;
	const wchar_t *FindSafe(const char *tokenName) override;
	int64 ConvertANSIToUnicode(const char *ansi, OUT_Z_BYTECAP(unicodeBufferSizeInBytes) wchar_t *unicode, int64 unicodeBufferSizeInBytes) override;
	int64 ConvertUnicodeToANSI(const wchar_t *unicode, OUT_Z_CAP(ansiBufferSize) char *ansi, int64 ansiBufferSize) override;
	LocalizeStringIndex_t FindIndex(const char *tokenName) override;
	const char *GetNameByIndex(LocalizeStringIndex_t index) override;
	wchar_t *GetValueByIndex(LocalizeStringIndex_t index) override;
	LocalizeStringIndex_t GetFirstStringIndex();
	LocalizeStringIndex_t GetNextStringIndex(LocalizeStringIndex_t index);
	void AddString( const char *tokenName, const wchar_t *unicodeString, const char *fileName ) override;
	void SetValueByIndex(LocalizeStringIndex_t index, wchar_t *newValue) override;
	bool SaveToFile( const char *fileName ) override;
	int GetLocalizationFileCount() override;
	const char *GetLocalizationFileName(int index) override;
	const char *GetFileNameByIndex(LocalizeStringIndex_t index) override;
	void ReloadLocalizationFiles( ) override;
	void ConstructString(char *output, int64 outputBytes, const wchar_t *format, int parameterCount, ...) override;
	void ConstructString(wchar_t *output, int64 outputBytes, const wchar_t *format, int parameterCount, ...) override;
	void ConstructString(OUT_Z_BYTECAP(unicodeBufferSizeInBytes) wchar_t *unicodeOutput, int unicodeBufferSizeInBytes, const char *tokenName, KeyValues *localizationVariables) override;
	void ConstructString(OUT_Z_BYTECAP(unicodeBufferSizeInBytes) wchar_t *unicodeOutput, int unicodeBufferSizeInBytes, LocalizeStringIndex_t unlocalizedTextSymbol, KeyValues *localizationVariables) override;
	bool ConstructString(wchar_t *output, int64 outputBytes, const wchar_t *format, uint64 parameterCount, const wchar_t **parameters) override;
	void SetTextQuery( ILocalizeTextQuery *pQuery ) override;
	void InstallChangeCallback( ILocalizationChangeCallback *pCallback ) override;
	void RemoveChangeCallback( ILocalizationChangeCallback *pCallback ) override;
	const char *FindAsUTF8( const char *pchTokenName ) override;
	wchar_t* GetAsianFrequencySequence( const char * pLanguage ) override;

protected:
	// internal "interface"
	void ConstructStringVArgsInternal(char *unicodeOutput, int unicodeBufferSizeInBytes, const char *formatString, int numFormatParameters, va_list argList);
	void ConstructStringVArgsInternal(wchar_t *unicodeOutput, int unicodeBufferSizeInBytes, const wchar_t *formatString, int numFormatParameters, va_list argList);

	void ConstructStringKeyValuesInternal(char *unicodeOutput, int unicodeBufferSizeInBytes, const char *formatString, KeyValues *localizationVariables);
	void ConstructStringKeyValuesInternal(wchar_t *unicodeOutput, int unicodeBufferSizeInBytes, const wchar_t *formatString, KeyValues *localizationVariables);

	// Other public methods
public:

	// returns whether a file has already been loaded
	bool LocalizationFileIsLoaded( const char *name );

private:
	struct localizedstring_t
	{
		LocalizeStringIndex_t nameIndex;
		// nameIndex == LOCALIZE_INVALID_STRING_INDEX is used only for searches and implies
		// that pszValueString will be used from union fields.
		union
		{
			LocalizeStringIndex_t valueIndex;		// Used when nameIndex != LOCALIZE_INVALID_STRING_INDEX
			const char * pszValueString;	// Used only if nameIndex == LOCALIZE_INVALID_STRING_INDEX
		};
		CUtlSymbol filename;
	};

	struct LocalizationFileInfo_t
	{
		CUtlSymbol	symName;
		CUtlSymbol	symPathID;
		bool		bIncludeFallbacks;

		static bool LessFunc( const LocalizationFileInfo_t& lhs, const LocalizationFileInfo_t& rhs )
		{
			int iresult = Q_stricmp( lhs.symPathID.String(), rhs.symPathID.String() );
			if ( iresult != 0 )
			{
				return iresult == -1;
			}

			return Q_stricmp( lhs.symName.String(), rhs.symName.String() ) < 0;
		}
	};

	struct fastvalue_t
	{
		int				valueindex;
		const wchar_t	*search;
		static CLocalize	*s_pTable;
	};

private:
	bool AddAllLanguageFiles( const char *baseFileName );
public:
	virtual void BuildFastValueLookup();
	virtual void DiscardFastValueLookup();
protected:
	virtual ~CLocalize();
private:
	int FindExistingValueIndex( const wchar_t *value );
	bool ReadLocalizationFile( const char *pRelativePath, const char *pPathID );
	void InvokeChangeCallbacks( );
public:
	virtual int ConvertANSIToUCS2(const char* text, wchar_t* output, int outputBytes);
	virtual int ConvertUCS2ToANSI(const wchar_t* text, char* output, int outputBytes);
private:

	static CLocalize *s_pTable;


	// Less function, for sorting strings
	static bool SymLess( localizedstring_t const& i1, localizedstring_t const& i2 );
	static bool FastValueLessFunc( const fastvalue_t& lhs, const fastvalue_t& rhs );
	public:
	int64 ConvertACPToUnicode(const char *ansi, wchar_t *unicode, int64 unicodeBufferSizeInBytes) override;
	int64 ConvertUnicodeToACP(const wchar_t *unicode, char *ansi, int64 ansiBufferSize) override;
	int ConvertUTF8ToACP(const char *text, char *output, int outputBytes) override;
	int ConvertACPToUTF8(const char *text, char *output, int outputBytes) override;
	LocalizeStringIndex_t GetFirstEntryIndex() override;
	LocalizeStringIndex_t GetNextEntryIndex(LocalizeStringIndex_t index) override;
	const char *FindSafeAsUTF8(const char *tokenName) override;
	// Explicit interface receiver preserves the native AddFile entry ABI.
	static bool AddFile(::ILocalize* thisptr, const char* pszFileName, const char* pszPathID, bool bIncludeFallbackSearchPaths);
	protected:
	CLocalize() = delete;
	uint8 m_NativeState[0x1B0];
};

static_assert( sizeof( CLocalize ) == 0x1B8 );

//-----------------------------------------------------------------------------
// The game's localization system. Null until localize.dll is loaded; never
// call this from a loader callback.
//-----------------------------------------------------------------------------
::ILocalize* Localize_GetInterface();

// Localized text of a token ("#FOO" or "FOO"); null when the token is
// unknown or the localization system does not exist yet. The pointer stays
// valid until the next localization reload.
const wchar_t* Localize_Find(const char* const pszToken);

// Same, converted to UTF-8; false (and an empty 'svOut') when unknown.
bool Localize_FindUTF8(const char* const pszToken, std::string& svOut);

// Adds a localization file (relative to the 'GAME' search path, may contain
// '%language%') to the set that is loaded with the engine's files and again
// after every localization reload. Loaded at once when the engine's files
// are already in. Adding a file that is in the set does nothing. Main thread.
void Localize_AddModFile(const char* const pszFile);

/* ==== CLOCALIZE ======================================================================================================================================== */
inline bool(*CLocalize__AddFile)(::ILocalize* thisptr, const char* pszFileName, const char* pszPathID, bool bIncludeFallbackSearchPaths);

