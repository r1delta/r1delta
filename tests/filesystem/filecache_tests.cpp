//===========================================================================//
//
// Purpose: Exercises the loose override index against real competing roots.
//
//===========================================================================//
#include "core/stdafx.h"
#include "filesystem/filecache.h"
#include "filesystem_tests.h"

#include <fstream>

static void FileCacheTest_Write(const std::filesystem::path& path)
{
	std::filesystem::create_directories(path.parent_path());
	std::ofstream(path, std::ios::binary) << path.filename().string();
}

static bool FileCacheTest_Resolves(CModFileCache& cache, const char* pszName,
	const std::filesystem::path& expected, const ModFileScope_t scope = ModFileScope_t::ALL)
{
	char szName[MODFILE_MAX_PATH];
	const size_t nLength = CModFileCache::NormalizePath(pszName, szName, sizeof(szName));
	char szResolved[MAX_PATH];
	return nLength && cache.Resolve(std::string_view(szName, nLength), szResolved, sizeof(szResolved), scope)
		&& std::filesystem::path(szResolved) == expected;
}

static void FileCacheTest_Publish(CModFileCache& cache, const std::filesystem::path& mod,
	const std::vector<AddonListEntry_t>& entries)
{
	cache.BeginAddonSearchPathUpdate();
	Check(AddonList_Save(mod / "addonlist.txt", entries), "save replacement priority fixture");
	Check(cache.PublishAddonRoot(mod / "addons"), "publish changed addon roots inside update bracket");
	Check(cache.EndAddonSearchPathUpdate(), "finish replacement priority update");
}

void FileCache_RunTests()
{
	const std::filesystem::path directory = std::filesystem::temp_directory_path()
		/ ("r1delta_filecache_tests_" + std::to_string(GetCurrentProcessId()));
	std::filesystem::remove_all(directory);
	const std::filesystem::path mod = directory / "r1delta";
	const std::filesystem::path platform = mod / "platform";
	const std::filesystem::path first = mod / "addons" / "First";
	const std::filesystem::path second = mod / "addons" / "Second";
	const std::filesystem::path disabled = mod / "addons" / "Disabled";
	const char* const replacements[] = {
		"scripts/vscripts/_utility_ui.nut",
		"scripts/weapon_manifest.txt",
		"scripts/vscripts/_items.nut",
		"scripts/vscripts/ai/_ai_titan.nut",
	};
	for (const char* pszName : replacements)
	{
		FileCacheTest_Write(mod / pszName);
		FileCacheTest_Write(first / pszName);
		FileCacheTest_Write(second / pszName);
		FileCacheTest_Write(disabled / pszName);
	}
	const char* const pszProtected = "scripts/vscripts/scoreboard64.nut";
	for (const std::filesystem::path& root : { platform, mod, first, second, disabled })
	{
		FileCacheTest_Write(root / pszProtected);
		FileCacheTest_Write(root / "playlists.txt");
	}
	FileCacheTest_Write(disabled / "disabled_only.txt");
	FileCacheTest_Write(mod / "base_only.txt");

	{
		CModFileCache cache;
		char szResolved[MAX_PATH];
		Check(!cache.Resolve("base_only.txt", szResolved, sizeof(szResolved)), "unstarted loose index resolves nothing");
		cache.Start(mod);
		Check(FileCacheTest_Resolves(cache, "base_only.txt", mod / "base_only.txt"), "first lookup waits for initial base index");
		FileCacheTest_Publish(cache, mod, { { "Disabled", false }, { "First", true }, { "Second", true } });
		for (const char* pszName : replacements)
		{
			Check(FileCacheTest_Resolves(cache, pszName, first / pszName), "first enabled addon overrides ordinary loose CORE");
			Check(FileCacheTest_Resolves(cache, pszName, first / pszName, ModFileScope_t::OVERRIDES), "loose addons resolve before archive insertion point");
			Check(FileCacheTest_Resolves(cache, pszName, mod / pszName, ModFileScope_t::BASE), "base scope excludes addon replacement content");
		}
		Check(FileCacheTest_Resolves(cache, pszProtected, platform / pszProtected), "SDK platform overlay overrides competing addons and CORE");
		Check(FileCacheTest_Resolves(cache, "playlists.txt", platform / "playlists.txt"), "playlist priority cannot demote the SDK platform layer");
		Check(!cache.Resolve("disabled_only.txt", szResolved, sizeof(szResolved)), "disabled addon is not indexed");
		Check(!cache.Resolve("base_only.txt", szResolved, sizeof(szResolved), ModFileScope_t::OVERRIDES), "ordinary CORE is excluded before addon archive lookup");
		Check(FileCacheTest_Resolves(cache, "base_only.txt", mod / "base_only.txt", ModFileScope_t::BASE), "ordinary CORE remains available after addon archive lookup");

		std::vector<std::string> enabled;
		Check(cache.TryGetEnabledAddonDirectories(enabled) && enabled.size() == 2
			&& std::filesystem::path(enabled[0]) == first && std::filesystem::path(enabled[1]) == second,
			"enabled directory publication preserves addon list order");
		FileCacheTest_Publish(cache, mod, { { "Second", true }, { "First", true }, { "Disabled", false } });
		Check(FileCacheTest_Resolves(cache, replacements[0], second / replacements[0]), "reordering enabled addons changes the winner");
		FileCacheTest_Publish(cache, mod, { { "Second", false }, { "First", true }, { "Disabled", false } });
		Check(FileCacheTest_Resolves(cache, replacements[0], first / replacements[0]), "disabling the winning addon selects the next enabled root");
		FileCacheTest_Publish(cache, mod, { { "Second", false }, { "First", false }, { "Disabled", false } });
		for (const char* pszName : replacements)
			Check(FileCacheTest_Resolves(cache, pszName, mod / pszName), "disabling all replacements restores ordinary CORE");
		Check(FileCacheTest_Resolves(cache, pszProtected, platform / pszProtected), "platform protection survives addon disable");
		Check(cache.TryGetEnabledAddonDirectories(enabled) && enabled.empty(), "disabled addons disappear from enabled directory publication");
	}
	std::filesystem::remove_all(directory);
}
