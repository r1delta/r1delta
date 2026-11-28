//===========================================================================//
//
// Purpose: Preview pictures of addons: the in-memory files the filesystem
//          serves for them, converted when the engine first asks for one.
//          See filesystem/addonimage.h.
//
//===========================================================================//
#include "core/stdafx.h"
#include "filesystem/addonimage.h"
#include "filesystem/addonimage_decode.h"
#include "filesystem/addonimage_vtf.h"
#include "filesystem/addonmanager.h"
#include "filesystem/memoryfilehandle.h"

#include <string_view>
#include <unordered_map>

// The picture's name in an addon, and the biggest file that is converted.
constexpr char ADDONIMAGE_SOURCE_FILE[] = "addonimage.jpg";
constexpr uint64 ADDONIMAGE_MAX_FILE_SIZE = 32 * 1024 * 1024;

// The material name below 'materials/vgui' is "addons/<addon>/addonimage".
constexpr char ADDONIMAGE_MATERIAL_BASE[] = "addons/";
constexpr char ADDONIMAGE_MATERIAL_NAME[] = "addonimage";
constexpr std::string_view ADDONIMAGE_PATH_SEGMENTS[] = { "materials", "vgui", "addons" };
constexpr std::string_view ADDONIMAGE_VMT_EXTENSION = ".vmt";
constexpr std::string_view ADDONIMAGE_VTF_EXTENSION = ".vtf";

// What the material shows when the picture cannot be converted: one pixel
// of the grey the menu's empty picture frame has.
constexpr uint8 ADDONIMAGE_FALLBACK_PIXEL[] = { 32, 32, 32, 255 };

struct AddonImageEntry_t
{
	// The addon's name in 'addonlist.txt', and its picture file as it was when
	// the addon was listed: a changed file starts a new entry.
	std::string m_svAddon;
	uint64 m_nSize = 0;
	int64 m_nStamp = 0;
	uint64 m_nGeneration = 0;

	// Converted on the first request for either file, once.
	bool m_bConverted = false;
	FileBytes_t m_pVmt;
	FileBytes_t m_pVtf;
};

static std::mutex s_Mutex;
static uint64 s_nGeneration = 0;

// Lowercase directory name of the addon -> its picture.
static std::unordered_map<std::string, AddonImageEntry_t> s_Entries;

static std::string AddonImage_ToLower(const std::string_view svText)
{
	std::string svLower(svText);

	for (char& c : svLower)
		c = static_cast<char>(tolower(static_cast<unsigned char>(c)));

	return svLower;
}

//-----------------------------------------------------------------------------
// Purpose: the addon's directory name: an archive's name without '.vpk'.
//          Empty when the name cannot be part of a material path.
//-----------------------------------------------------------------------------
static std::string AddonImage_GetDirectoryName(const AddonInfo_t& addon)
{
	std::string svName = addon.m_Name;

	if (addon.m_bIsArchive)
		svName.resize(svName.size() - (sizeof(ADDONS_ARCHIVE_EXTENSION) - 1));

	if (svName.empty() || svName.find_first_of("\"/\\:") != std::string::npos
		|| std::any_of(svName.begin(), svName.end(), [](const char c) { return static_cast<unsigned char>(c) < ' '; }))
	{
		return std::string();
	}

	return svName;
}

//-----------------------------------------------------------------------------
// Purpose: splits a path the filesystem was asked for into the addon's
//          lowercase directory name and the extension of the file
// Input  : *pszRelative - '\' or '/' separators
// Output : false at once for a path that is not '<addon>/addonimage.vmt|vtf'
//          below 'materials/vgui/addons'
//-----------------------------------------------------------------------------
static bool AddonImage_ParsePath(const char* const pszRelative, std::string& svDirectory, bool& bIsVtf)
{
	if (!pszRelative)
		return false;

	const char* pszRest = pszRelative;

	for (const std::string_view& svSegment : ADDONIMAGE_PATH_SEGMENTS)
	{
		if (_strnicmp(pszRest, svSegment.data(), svSegment.size()) != 0)
			return false;

		pszRest += svSegment.size();

		if (*pszRest != '/' && *pszRest != '\\')
			return false;

		++pszRest;
	}

	std::string svRest = AddonImage_ToLower(pszRest);

	const size_t nSeparator = svRest.find_first_of("/\\");
	if (nSeparator == std::string::npos || nSeparator == 0)
		return false;

	// The file is 'addonimage.vmt' or 'addonimage.vtf' and nothing below it.
	const std::string_view svFile = std::string_view(svRest).substr(nSeparator + 1);
	const std::string_view svName(ADDONIMAGE_MATERIAL_NAME);

	if (svFile.size() != svName.size() + ADDONIMAGE_VMT_EXTENSION.size() || svFile.compare(0, svName.size(), svName) != 0)
		return false;

	const std::string_view svExtension = svFile.substr(svName.size());

	if (svExtension != ADDONIMAGE_VMT_EXTENSION && svExtension != ADDONIMAGE_VTF_EXTENSION)
		return false;

	bIsVtf = svExtension == ADDONIMAGE_VTF_EXTENSION;
	svDirectory = svRest.substr(0, nSeparator);
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: reads, decodes and converts an entry's picture; called with the
//          mutex held
//-----------------------------------------------------------------------------
static void AddonImage_Convert(const std::string& svDirectory, AddonImageEntry_t& entry)
{
	entry.m_bConverted = true;

	std::vector<uint8> vecPicture;
	uint32 nWidth = 0;
	uint32 nHeight = 0;
	std::vector<uint8> vecRgba;
	std::vector<uint8> vecVtf;

	const bool bConverted = Addons_ReadFile(entry.m_svAddon.c_str(), ADDONIMAGE_SOURCE_FILE, ADDONIMAGE_MAX_FILE_SIZE, vecPicture)
		&& AddonImage_Decode(vecPicture.data(), vecPicture.size(), nWidth, nHeight, vecRgba)
		&& AddonImage_BuildVtf(vecRgba.data(), nWidth, nHeight, vecVtf);

	if (!bConverted)
	{
		// The menu already names the material, so it must exist.
		Warning(eDLL_T::FS, "The picture of addon '%s' (%s) could not be converted.\n", entry.m_svAddon.c_str(), ADDONIMAGE_SOURCE_FILE);

		nWidth = 1;
		nHeight = 1;
		AddonImage_BuildVtf(ADDONIMAGE_FALLBACK_PIXEL, nWidth, nHeight, vecVtf);
	}

	const std::string svMaterial = std::string(ADDONIMAGE_MATERIAL_BASE) + svDirectory + '/' + ADDONIMAGE_MATERIAL_NAME;
	const std::string svVmt = AddonImage_BuildVmt("vgui/" + svMaterial);

	entry.m_pVmt = std::make_shared<const std::vector<uint8>>(svVmt.begin(), svVmt.end());
	entry.m_pVtf = std::make_shared<const std::vector<uint8>>(std::move(vecVtf));

	if (bConverted)
		Msg(eDLL_T::FS, "Addon '%s': picture converted to %ux%u material vgui/%s.\n", entry.m_svAddon.c_str(), nWidth, nHeight, svMaterial.c_str());
}

static FileBytes_t AddonImage_Find(const char* const pszRelative)
{
	std::string svDirectory;
	bool bIsVtf;

	if (!AddonImage_ParsePath(pszRelative, svDirectory, bIsVtf))
		return nullptr;

	std::lock_guard<std::mutex> lock(s_Mutex);

	const auto it = s_Entries.find(svDirectory);
	if (it == s_Entries.end())
		return nullptr;

	if (!it->second.m_bConverted)
		AddonImage_Convert(it->first, it->second);

	return bIsVtf ? it->second.m_pVtf : it->second.m_pVmt;
}

void AddonImage_BeginList(void)
{
	std::lock_guard<std::mutex> lock(s_Mutex);
	++s_nGeneration;
}

std::string AddonImage_Prepare(const AddonInfo_t& addon)
{
	const std::string svDirectory = AddonImage_GetDirectoryName(addon);
	uint64 nSize;
	int64 nStamp;

	if (svDirectory.empty() || !Addons_StatFile(addon.m_Name.c_str(), ADDONIMAGE_SOURCE_FILE, nSize, nStamp) || nSize > ADDONIMAGE_MAX_FILE_SIZE)
		return std::string();

	{
		std::lock_guard<std::mutex> lock(s_Mutex);

		AddonImageEntry_t& entry = s_Entries[AddonImage_ToLower(svDirectory)];

		// A new entry, or the picture changed since the addon was last listed.
		if (entry.m_svAddon != addon.m_Name || entry.m_nSize != nSize || entry.m_nStamp != nStamp)
		{
			entry = AddonImageEntry_t();
			entry.m_svAddon = addon.m_Name;
			entry.m_nSize = nSize;
			entry.m_nStamp = nStamp;
		}

		entry.m_nGeneration = s_nGeneration;
	}

	return std::string(ADDONIMAGE_MATERIAL_BASE) + svDirectory + '/' + ADDONIMAGE_MATERIAL_NAME;
}

void AddonImage_EndList(void)
{
	std::lock_guard<std::mutex> lock(s_Mutex);

	for (auto it = s_Entries.begin(); it != s_Entries.end();)
	{
		if (it->second.m_nGeneration == s_nGeneration)
			++it;
		else
			it = s_Entries.erase(it);
	}
}

IFileHandle* AddonImage_OpenFile(const char* const pszRelative, const char* const pszOptions)
{
	FileBytes_t pData = AddonImage_Find(pszRelative);
	if (!pData)
		return nullptr;

	// The same typing the filesystem gives its own packed file handles.
	const int nType = pszOptions && strchr(pszOptions, 'b') ? FT_PACK_BINARY : FT_PACK_TEXT;
	return new CMemoryFileHandle(std::move(pData), nType);
}

bool AddonImage_GetFileSize(const char* const pszRelative, uint64& nSize)
{
	const FileBytes_t pData = AddonImage_Find(pszRelative);
	if (!pData)
		return false;

	nSize = pData->size();
	return true;
}

bool AddonImage_FileExists(const char* const pszRelative)
{
	return AddonImage_Find(pszRelative) != nullptr;
}
