//===========================================================================//
//
// Purpose: Offline unit tests for R5Reloaded install discovery, map listing,
//          R5 cache validation, and r5conv_native.exe command-line construction.
//
//===========================================================================//
#include "core/stdafx.h"
#include "filesystem/r5provider_core.h"
#include "filesystem/r5reloaded_install.h"
#include "filesystem_tests.h"

#include <shellapi.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_set>
#include <vector>

static void R5Test_WriteBytes(const std::filesystem::path& path, const void* pData, const size_t nSize)
{
	std::filesystem::create_directories(path.parent_path());
	std::ofstream out(path, std::ios::binary);
	out.write(reinterpret_cast<const char*>(pData), static_cast<std::streamsize>(nSize));
}

static void R5Test_WriteText(const std::filesystem::path& path, const std::string_view svText)
{
	R5Test_WriteBytes(path, svText.data(), svText.size());
}

static void R5Test_WriteFakeRpak(const std::filesystem::path& path, const uint32_t nMagic, const uint16_t nVersion, const uint16_t nPatchIndex)
{
	uint8_t header[0x80] = {};
	memcpy(header + 0x00, &nMagic, sizeof(nMagic));
	memcpy(header + 0x04, &nVersion, sizeof(nVersion));
	memcpy(header + 0x50, &nPatchIndex, sizeof(nPatchIndex));
	R5Test_WriteBytes(path, header, sizeof(header));
}

static std::vector<std::wstring> R5Test_ParseWin32CmdLine(const std::wstring& wsCmd)
{
	int argc = 0;
	LPWSTR* argv = CommandLineToArgvW(wsCmd.c_str(), &argc);
	std::vector<std::wstring> out;
	if (!argv)
		return out;
	out.reserve(static_cast<size_t>(argc));
	for (int i = 0; i < argc; ++i)
		out.emplace_back(argv[i]);
	LocalFree(argv);
	return out;
}

static void R5Test_InstallValidationAndMapDiscovery(const std::filesystem::path& tempRoot)
{
	constexpr uint32_t kRpakMagic = 0x6B615052u;

	Check(R5Install_NormalizeMapName("mp_rr_canyonlands_64k_x_64k") == "mp_rr_canyonlands_64k_x_64k", "r5install normalize bare map");
	Check(R5Install_NormalizeMapName("MAPS/MP_RR_Desertlands.BSP") == "mp_rr_desertlands", "r5install normalize maps/ and .bsp");
	Check(R5Install_NormalizeMapName("maps\\mp_rr_olympus.bsp") == "mp_rr_olympus", "r5install normalize backslash maps prefix");

	const std::filesystem::path pakCheckDir = tempRoot / "rpak_checks";
	R5Test_WriteFakeRpak(pakCheckDir / "valid_v8_p0.rpak", kRpakMagic, 8, 0);
	R5Test_WriteFakeRpak(pakCheckDir / "patch_v8_p1.rpak", kRpakMagic, 8, 1);
	R5Test_WriteFakeRpak(pakCheckDir / "old_v7_p0.rpak", kRpakMagic, 7, 0);
	R5Test_WriteFakeRpak(pakCheckDir / "bad_magic.rpak", 0x12345678u, 8, 0);
	R5Test_WriteText(pakCheckDir / "truncated.rpak", "RPak");

	Check(R5Install_IsCompleteRpakFile(pakCheckDir / "valid_v8_p0.rpak"), "complete v8 patch-0 rpak accepted");
	Check(!R5Install_IsCompleteRpakFile(pakCheckDir / "patch_v8_p1.rpak"), "patch-1 rpak rejected as standalone");
	Check(!R5Install_IsCompleteRpakFile(pakCheckDir / "old_v7_p0.rpak"), "v7 rpak rejected");
	Check(!R5Install_IsCompleteRpakFile(pakCheckDir / "bad_magic.rpak"), "bad rpak magic rejected");
	Check(!R5Install_IsCompleteRpakFile(pakCheckDir / "truncated.rpak"), "truncated rpak rejected");
	Check(!R5Install_IsCompleteRpakFile(pakCheckDir / "nonexistent.rpak"), "missing rpak rejected");

	// Root validation checks
	Check(!R5Install_IsValidRoot({}), "empty root rejected");
	const std::filesystem::path badNoCommon = tempRoot / "bad_no_common";
	R5Test_WriteText(badNoCommon / "vpk" / "englishclient_mp_rr_test.bsp.pak000_dir.vpk", "vpk");
	std::filesystem::create_directories(badNoCommon / "paks" / "Win64");
	Check(!R5Install_IsValidRoot(badNoCommon), "root without common.rpak or common_mp.rpak rejected");

	const std::filesystem::path badR1 = tempRoot / "bad_r1_install";
	R5Test_WriteText(badR1 / "r1" / "gameinfo.txt", "r1");
	R5Test_WriteText(badR1 / "vpk" / "englishclient_mp_rr_test.bsp.pak000_dir.vpk", "vpk");
	R5Test_WriteFakeRpak(badR1 / "paks" / "Win64" / "common.rpak", kRpakMagic, 8, 0);
	Check(!R5Install_IsValidRoot(badR1), "Titanfall 1 install with r1/gameinfo.txt rejected");

	const std::filesystem::path badNoVpk = tempRoot / "bad_no_vpk";
	std::filesystem::create_directories(badNoVpk / "vpk");
	R5Test_WriteFakeRpak(badNoVpk / "paks" / "Win64" / "common_mp.rpak", kRpakMagic, 8, 0);
	Check(!R5Install_IsValidRoot(badNoVpk), "root with no map dir VPK rejected");

	// Valid install with direct map pak, numbered complete pak, patch-only map, level-settings PakList map, and skipped lobby/common maps
	const std::filesystem::path validRoot = tempRoot / "valid_r5";
	R5Test_WriteFakeRpak(validRoot / "paks" / "Win64" / "common_mp.rpak", kRpakMagic, 8, 0);
	R5Test_WriteText(validRoot / "vpk" / "englishclient_mp_common.bsp.pak000_dir.vpk", "vpk");
	R5Test_WriteText(validRoot / "vpk" / "englishclient_frontend.bsp.pak000_dir.vpk", "vpk");
	R5Test_WriteText(validRoot / "vpk" / "englishclient_mp_lobby.bsp.pak000_dir.vpk", "vpk");

	R5Test_WriteText(validRoot / "vpk" / "englishclient_mp_rr_canyonlands_64k_x_64k.bsp.pak000_dir.vpk", "vpk");
	R5Test_WriteFakeRpak(validRoot / "paks" / "Win64" / "mp_rr_canyonlands_64k_x_64k(03).rpak", kRpakMagic, 8, 0);

	R5Test_WriteText(validRoot / "vpk" / "englishclient_mp_rr_arena_composite.bsp.pak000_dir.vpk", "vpk");
	R5Test_WriteFakeRpak(validRoot / "paks" / "Win64" / "mp_rr_arena_composite.rpak", kRpakMagic, 8, 0);

	R5Test_WriteText(validRoot / "vpk" / "englishclient_mp_rr_patch_only.bsp.pak000_dir.vpk", "vpk");
	R5Test_WriteFakeRpak(validRoot / "paks" / "Win64" / "mp_rr_patch_only.rpak", kRpakMagic, 8, 1);

	R5Test_WriteText(validRoot / "vpk" / "englishclient_mp_rr_custom_kv.bsp.pak000_dir.vpk", "vpk");
	R5Test_WriteFakeRpak(validRoot / "paks" / "Win64" / "custom_shared_assets.rpak", kRpakMagic, 8, 0);
	R5Test_WriteText(
		validRoot / "platform" / "scripts" / "levels" / "settings" / "mp_rr_custom_kv.kv",
		"\"LevelSet\"\n{\n\t// \"commented_out.rpak\" \"1\"\n\t\"PakList\"\n\t{\n"
		"\t\t\"disabled_pack.rpak\" \"0\"\n"
		"\t\t\"custom_shared_assets.rpak\" \"1\"\n"
		"\t}\n}\n");

	Check(R5Install_IsValidRoot(validRoot), "valid R5Reloaded root accepted");

	const std::vector<std::string> maps = R5Install_DiscoverMapsInRoot(validRoot);
	const std::vector<std::string> expected = {
		"mp_rr_arena_composite",
		"mp_rr_canyonlands_64k_x_64k",
		"mp_rr_custom_kv",
	};
	Check(maps == expected, "discover maps finds direct, numbered, and PakList maps sorted while skipping lobby/common/patch-only");

	// Exercise singleton discovery via R1DELTA_R5_PATH
	wchar_t wszPrevEnv[4096] = {};
	const DWORD nPrevLen = GetEnvironmentVariableW(L"R1DELTA_R5_PATH", wszPrevEnv, static_cast<DWORD>(std::size(wszPrevEnv)));
	SetEnvironmentVariableW(L"R1DELTA_R5_PATH", validRoot.wstring().c_str());

	std::string svRoot;
	std::string svProblem;
	Check(R5Install_GetStatus(svRoot, svProblem), "R5Install_GetStatus succeeds via R1DELTA_R5_PATH");
	Check(svProblem.empty(), "R5Install_GetStatus leaves problem empty on success");
	Check(R5Install_GetRoot() == validRoot, "R5Install_GetRoot returns R1DELTA_R5_PATH root");
	Check(R5Install_GetMaps() == expected, "R5Install_GetMaps returns discovered maps");
	Check(R5Install_IsMapInstalled("maps/MP_RR_CANYONLANDS_64K_X_64K.bsp"), "R5Install_IsMapInstalled matches normalized name");
	Check(!R5Install_IsMapInstalled("mp_rr_patch_only"), "R5Install_IsMapInstalled rejects patch-only map");

	if (nPrevLen > 0 && nPrevLen < std::size(wszPrevEnv))
		SetEnvironmentVariableW(L"R1DELTA_R5_PATH", wszPrevEnv);
	else
		SetEnvironmentVariableW(L"R1DELTA_R5_PATH", nullptr);
}

static void R5Test_PathPrefixAndExtraction()
{
	Check(R5Provider_IsManagedPrefix("maps/mp_rr_canyonlands_64k_x_64k.bsp"), "managed prefix maps/");
	Check(R5Provider_IsManagedPrefix("materials/r5w/world_rock.vmt"), "managed prefix materials/r5w/");
	Check(R5Provider_IsManagedPrefix("materials/r5m/prop_crate.vmt"), "managed prefix materials/r5m/");
	Check(R5Provider_IsManagedPrefix("materials/r5t/albedo.vtf"), "managed prefix materials/r5t/");
	Check(R5Provider_IsManagedPrefix("materials/correction/mp_rr_canyonlands.raw"), "managed prefix materials/correction/");
	Check(R5Provider_IsManagedPrefix("materials/world/cloud_masks/cloud.vtf"), "managed prefix materials/world/");
	Check(R5Provider_IsManagedPrefix("models/r5/prop.mdl"), "managed prefix models/r5/");
	Check(!R5Provider_IsManagedPrefix("materials/tools/toolstrigger.vmt"), "unmanaged materials/tools/ rejected");
	Check(!R5Provider_IsManagedPrefix("models/weapons/r101.mdl"), "unmanaged models/weapons/ rejected");
	Check(!R5Provider_IsManagedPrefix("scripts/vscripts/init.nut"), "unmanaged scripts/ rejected");

	std::string svMap;
	bool bIsBsp = false;
	Check(R5Provider_ExtractMapFromPath("maps/mp_rr_canyonlands.bsp", svMap, bIsBsp) && svMap == "mp_rr_canyonlands" && bIsBsp, "extract .bsp map name");
	Check(R5Provider_ExtractMapFromPath("maps/mp_rr_canyonlands.wprops", svMap, bIsBsp) && svMap == "mp_rr_canyonlands" && !bIsBsp, "extract .wprops map name");
	Check(R5Provider_ExtractMapFromPath("maps/mp_rr_canyonlands_env.ent", svMap, bIsBsp) && svMap == "mp_rr_canyonlands" && !bIsBsp, "extract _env.ent");
	Check(R5Provider_ExtractMapFromPath("maps/mp_rr_canyonlands_fx.ent", svMap, bIsBsp) && svMap == "mp_rr_canyonlands" && !bIsBsp, "extract _fx.ent");
	Check(R5Provider_ExtractMapFromPath("maps/mp_rr_canyonlands_script.ent", svMap, bIsBsp) && svMap == "mp_rr_canyonlands" && !bIsBsp, "extract _script.ent");
	Check(R5Provider_ExtractMapFromPath("maps/mp_rr_canyonlands_snd.ent", svMap, bIsBsp) && svMap == "mp_rr_canyonlands" && !bIsBsp, "extract _snd.ent");
	Check(R5Provider_ExtractMapFromPath("maps/mp_rr_canyonlands_spawn.ent", svMap, bIsBsp) && svMap == "mp_rr_canyonlands" && !bIsBsp, "extract _spawn.ent");
	Check(!R5Provider_ExtractMapFromPath("maps/mp_rr_canyonlands_other.ent", svMap, bIsBsp), "reject unknown .ent partition");
	Check(!R5Provider_ExtractMapFromPath("maps/graphs/mp_rr_canyonlands.bsp", svMap, bIsBsp), "reject nested path under maps/");
	Check(!R5Provider_ExtractMapFromPath("maps/.bsp", svMap, bIsBsp), "reject empty .bsp stem");
	Check(!R5Provider_ExtractMapFromPath("models/r5/mp_rr_canyonlands.bsp", svMap, bIsBsp), "reject non-maps/ .bsp");

	Check(R5Provider_WildcardMatch("*.bsp", "mp_rr_canyonlands.bsp"), "wildcard *.bsp match");
	Check(R5Provider_WildcardMatch("MP_RR_*_64K.BSP", "mp_rr_canyonlands_64k.bsp"), "wildcard case-insensitive match");
	Check(R5Provider_WildcardMatch("mp_rr_??.bsp", "mp_rr_01.bsp"), "wildcard ? single-char match");
	Check(!R5Provider_WildcardMatch("mp_rr_??.bsp", "mp_rr_001.bsp"), "wildcard ? rejects extra char");
	Check(!R5Provider_WildcardMatch("mp_rr_*.ent", "mp_rr_canyonlands.bsp"), "wildcard mismatch");
}

static void R5Test_CacheValidationAndListing(const std::filesystem::path& tempRoot)
{
	const std::filesystem::path cacheRoot = tempRoot / "r5cache_tree";
	R5Test_WriteText(cacheRoot / "maps" / "MP_RR_Cached_One.BSP", "rBSP");
	R5Test_WriteText(cacheRoot / "maps" / "mp_rr_cached_one.wprops", "WPRP");
	R5Test_WriteText(cacheRoot / "maps" / "mp_rr_cached_two.bsp", "rBSP");
	std::filesystem::create_directories(cacheRoot / "maps" / "subdir.bsp");
	R5Test_WriteText(cacheRoot / "materials" / "r5w" / "cliff.vmt", "LightmappedGeneric {}");
	R5Test_WriteText(cacheRoot / "models" / "r5" / "crate.mdl", "IDST");
	R5Test_WriteText(tempRoot / "secret.txt", "do not escape");

	const std::unordered_set<std::string> cached = R5Provider_ScanCachedMaps(cacheRoot);
	Check(cached.size() == 2 && cached.count("mp_rr_cached_one") == 1 && cached.count("mp_rr_cached_two") == 1,
		"scan cached maps finds lowercase .bsp files only and skips directories/wprops");
	Check(R5Provider_ScanCachedMaps(tempRoot / "missing_cache").empty(), "scan missing cache returns empty");

	char szResolved[MAX_PATH] = {};
	Check(R5Provider_ResolveCachedFile(cacheRoot, "materials/r5w/cliff.vmt", szResolved, sizeof(szResolved))
		&& std::filesystem::path(szResolved) == (cacheRoot / "materials" / "r5w" / "cliff.vmt"),
		"resolve existing managed material in cache");
	Check(R5Provider_ResolveCachedFile(cacheRoot, "models/r5/crate.mdl", szResolved, sizeof(szResolved)),
		"resolve existing managed model in cache");
	Check(!R5Provider_ResolveCachedFile(cacheRoot, "models/r5/missing.mdl", szResolved, sizeof(szResolved)),
		"reject missing cached model");
	Check(!R5Provider_ResolveCachedFile(cacheRoot, "maps/subdir.bsp", szResolved, sizeof(szResolved)),
		"reject directory entry matching .bsp name");
	Check(!R5Provider_ResolveCachedFile(cacheRoot, "maps/../../secret.txt", szResolved, sizeof(szResolved)),
		"reject parent-directory traversal in managed path");
	Check(!R5Provider_ResolveCachedFile(cacheRoot, "scripts/vscripts/foo.nut", szResolved, sizeof(szResolved)),
		"reject unmanaged prefix");
	char szTiny[8] = {};
	Check(!R5Provider_ResolveCachedFile(cacheRoot, "models/r5/crate.mdl", szTiny, sizeof(szTiny)),
		"reject undersized output buffer");

	const std::vector<std::string> installed = { "mp_rr_canyonlands_64k_x_64k", "mp_rr_cached_one" };
	std::vector<std::string> listed;
	R5Provider_ListMaps("materials", "*", installed, cached, listed);
	Check(listed.empty(), "list maps ignores non-maps directory");

	R5Provider_ListMaps("maps", "mp_rr_*.bsp", installed, cached, listed);
	std::sort(listed.begin(), listed.end());
	const std::vector<std::string> expectedListed = {
		"mp_rr_cached_one.bsp",
		"mp_rr_cached_two.bsp",
		"mp_rr_canyonlands_64k_x_64k.bsp",
	};
	Check(listed == expectedListed, "list maps deduplicates installed + cached maps and applies wildcard");
}

static void R5Test_ConverterDiscoveryAndCommandArgs(const std::filesystem::path& tempRoot)
{
	const std::filesystem::path envExe = tempRoot / "override" / "r5conv_native.exe";
	const std::filesystem::path exeDir = tempRoot / "game_bin";
	const std::filesystem::path modDir = tempRoot / "repo" / "r1delta";
	const std::filesystem::path exeDirect = exeDir / "r5conv_native.exe";
	const std::filesystem::path exeTools = exeDir / "tools" / "r5conv" / "native" / "r5conv_native.exe";
	const std::filesystem::path modDirect = modDir / "r5conv_native.exe";
	const std::filesystem::path modTools = modDir / "tools" / "r5conv" / "native" / "r5conv_native.exe";
	const std::filesystem::path parentTools = tempRoot / "repo" / "tools" / "r5conv" / "native" / "r5conv_native.exe";

	R5Test_WriteText(parentTools, "MZ");
	Check(R5Provider_FindConverterExe({}, exeDir, modDir) == parentTools, "converter falls back to modDir parent tools/r5conv/native");

	R5Test_WriteText(modTools, "MZ");
	Check(R5Provider_FindConverterExe({}, exeDir, modDir) == modTools, "converter prefers modDir tools/r5conv/native over parent");

	R5Test_WriteText(modDirect, "MZ");
	Check(R5Provider_FindConverterExe({}, exeDir, modDir) == modDirect, "converter prefers modDir r5conv_native.exe over modDir tools");

	R5Test_WriteText(exeTools, "MZ");
	Check(R5Provider_FindConverterExe({}, exeDir, modDir) == exeTools, "converter prefers exeDir tools/r5conv/native over modDir");

	R5Test_WriteText(exeDirect, "MZ");
	Check(R5Provider_FindConverterExe({}, exeDir, modDir) == exeDirect, "converter prefers exeDir r5conv_native.exe over exeDir tools");

	Check(R5Provider_FindConverterExe(tempRoot / "nonexistent.exe", exeDir, modDir) == exeDirect,
		"nonexistent env override falls back to probed converter");

	R5Test_WriteText(envExe, "MZ");
	Check(R5Provider_FindConverterExe(envExe, exeDir, modDir) == envExe, "valid env override takes highest priority");
	Check(R5Provider_FindConverterExe({}, tempRoot / "empty_exe", tempRoot / "empty_mod").empty(),
		"returns empty path when no converter exists");

	// QuoteArg + BuildConvertCommand round-trip through CommandLineToArgvW (including spaces and trailing backslash)
	const std::filesystem::path stockVpkDir = tempRoot / "stock vpk dir";
	std::filesystem::create_directories(stockVpkDir);

	R5ProviderConvertArgs_t args;
	args.m_ConverterExe = tempRoot / "my tools" / "r5conv_native.exe";
	args.m_InstallRoot = std::filesystem::path(L"C:\\Program Files\\R5 Reloaded\\");
	args.m_svMapName = "mp_rr_canyonlands_64k_x_64k";
	args.m_CacheRoot = tempRoot / "cache tree";
	args.m_WorkDir = tempRoot / "work dir\\";
	args.m_RpakCacheDir = tempRoot / "rpak dec";
	args.m_StockVpkDir = stockVpkDir;

	const std::wstring wsCmd = R5Provider_BuildConvertCommand(args);
	const std::vector<std::wstring> argv = R5Test_ParseWin32CmdLine(wsCmd);
	Check(argv.size() == 16, "converter command with stock VPK has expected arg count (no python)");
	if (argv.size() == 16)
	{
		Check(argv[0] == args.m_ConverterExe.wstring(), "native converter exe path round-trips with spaces");
		Check(argv[1] == args.m_InstallRoot.wstring(), "install root with trailing backslash round-trips cleanly");
		Check(argv[2] == L"mp_rr_canyonlands_64k_x_64k", "map name arg matches");
		Check(argv[3] == args.m_CacheRoot.wstring(), "cache root path round-trips");
		Check(argv[4] == L"--work" && argv[5] == args.m_WorkDir.wstring(), "--work arg round-trips with trailing backslash");
		Check(argv[6] == L"--cache" && argv[7] == args.m_RpakCacheDir.wstring(), "--cache arg round-trips");
		Check(argv[8] == L"--wide-props"
			&& argv[9] == L"--cloud-mask"
			&& argv[10] == L"--color-correction"
			&& argv[11] == L"--reuse-existing"
			&& argv[12] == L"--no-prune"
			&& argv[13] == L"--skip-validate",
			"converter flags match expected online conversion options");
		Check(argv[14] == L"--stock-vpk" && argv[15] == stockVpkDir.wstring(), "--stock-vpk appended when directory exists");
	}

	// Omitting --stock-vpk when directory does not exist
	args.m_StockVpkDir = tempRoot / "does_not_exist_vpk";
	const std::vector<std::wstring> argvNoStock = R5Test_ParseWin32CmdLine(R5Provider_BuildConvertCommand(args));
	Check(argvNoStock.size() == 14 && argvNoStock[0] == args.m_ConverterExe.wstring(),
		"native converter exe preserved and --stock-vpk omitted when directory absent");
}

void R5Provider_RunTests()
{
	const std::filesystem::path tempRoot = std::filesystem::temp_directory_path()
		/ ("r1delta_r5provider_tests_" + std::to_string(GetCurrentProcessId()));
	std::error_code ec;
	std::filesystem::remove_all(tempRoot, ec);
	std::filesystem::create_directories(tempRoot, ec);

	try
	{
		R5Test_InstallValidationAndMapDiscovery(tempRoot);
		R5Test_PathPrefixAndExtraction();
		R5Test_CacheValidationAndListing(tempRoot);
		R5Test_ConverterDiscoveryAndCommandArgs(tempRoot);
	}
	catch (...)
	{
		std::filesystem::remove_all(tempRoot, ec);
		throw;
	}
	std::filesystem::remove_all(tempRoot, ec);
}
