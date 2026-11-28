//===========================================================================//
//
// Purpose: Run time files the filesystem serves from memory. See
//          filesystem/runtimefiles.h.
//
//===========================================================================//
#include "core/stdafx.h"
#include "filesystem/runtimefiles.h"

#include <atomic>
#include <unordered_map>

// Every registered file lies below this directory; any other path is turned
// down before it is normalized or looked up.
constexpr std::string_view RUNTIMEFILES_ROOT = "materials";

static std::mutex s_Mutex;
static std::unordered_map<std::string, FileBytes_t> s_Files;
static std::atomic<size_t> s_nFileCount{ 0 };

//-----------------------------------------------------------------------------
// Purpose: lowercase, '/' separators
//-----------------------------------------------------------------------------
static std::string RuntimeFiles_Normalize(const std::string_view svPath)
{
	std::string svNormalized(svPath);

	for (char& c : svNormalized)
		c = c == '\\' ? '/' : static_cast<char>(tolower(static_cast<unsigned char>(c)));

	return svNormalized;
}

static FileBytes_t RuntimeFiles_Find(const char* const pszRelative)
{
	if (!pszRelative || s_nFileCount.load(std::memory_order_acquire) == 0)
		return nullptr;

	if (_strnicmp(pszRelative, RUNTIMEFILES_ROOT.data(), RUNTIMEFILES_ROOT.size()) != 0)
		return nullptr;

	const std::string svPath = RuntimeFiles_Normalize(pszRelative);
	std::lock_guard<std::mutex> lock(s_Mutex);
	const auto found = s_Files.find(svPath);

	return found == s_Files.end() ? nullptr : found->second;
}

void RuntimeFiles_Set(const std::string_view svPath, FileBytes_t pData)
{
	std::lock_guard<std::mutex> lock(s_Mutex);

	s_Files[RuntimeFiles_Normalize(svPath)] = std::move(pData);
	s_nFileCount.store(s_Files.size(), std::memory_order_release);
}

IFileHandle* RuntimeFiles_OpenFile(const char* const pszRelative, const char* const pszOptions)
{
	FileBytes_t pData = RuntimeFiles_Find(pszRelative);

	if (!pData)
		return nullptr;

	// The same typing the filesystem gives its own packed file handles.
	const int nType = pszOptions && strchr(pszOptions, 'b') ? FT_PACK_BINARY : FT_PACK_TEXT;
	return new CMemoryFileHandle(std::move(pData), nType);
}

bool RuntimeFiles_GetFileSize(const char* const pszRelative, uint64& nSize)
{
	const FileBytes_t pData = RuntimeFiles_Find(pszRelative);

	if (!pData)
		return false;

	nSize = pData->size();
	return true;
}

bool RuntimeFiles_FileExists(const char* const pszRelative)
{
	return RuntimeFiles_Find(pszRelative) != nullptr;
}
