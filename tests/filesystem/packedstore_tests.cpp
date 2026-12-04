//===========================================================================//
//
// Purpose: Tests of the VPK reader and its index cache on generated archives.
//
// Ported from the original R1Delta (tests/r1o_vpk_tests.cpp). Not ported:
// the TFO runtime path resolver cases (the SDK loads the game's own modules
// and has no resolver). The R1 map VPK load flag repair cases became the
// visibility cases of TestLoadFlagVisibility (the reader applies the rule
// that repair fed to R1's reader).
//
//===========================================================================//
#include "tier0/platform.h"
#include "core/stdafx.h"
#include "vpklib/packedstore.h"
#include "vpklib/packedstore_cache.h"
#include "vpklib/packedstore_prefetch.h"
#include "filesystem_tests.h"
#include "thirdparty/zstd/zstd.h"

#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>

static constexpr uint16 TEST_CHUNK_TERMINATOR = 0xFFFF;

// Load flags of an ordinary visible entry in the shipped directory files.
static constexpr uint32 TEST_LOAD_FLAGS_VISIBLE = 0x101;

struct TestEntrySpec_t
{
	std::string m_Extension;
	std::string m_Directory;
	std::string m_FileName;
	std::vector<uint8> m_Preload;
	std::vector<uint8> m_Payload;
	bool m_bCompress = false;
	std::optional<uint64> m_DeclaredSize;
	uint32 m_nLoadFlags = TEST_LOAD_FLAGS_VISIBLE;
};

template <typename T>
static void Append(std::vector<uint8>& vecOutput, const T& value)
{
	const uint8* const pBytes = reinterpret_cast<const uint8*>(&value);
	vecOutput.insert(vecOutput.end(), pBytes, pBytes + sizeof(value));
}

static void AppendString(std::vector<uint8>& vecOutput, const std::string& svValue)
{
	vecOutput.insert(vecOutput.end(), svValue.begin(), svValue.end());
	vecOutput.push_back(0);
}

static std::vector<uint8> EncodePayload(const TestEntrySpec_t& entry)
{
	if (!entry.m_bCompress)
		return entry.m_Payload;

	std::vector<uint8> vecEncoded(sizeof(VPK_ZSTD_CHUNK_MARKER) + ZSTD_compressBound(entry.m_Payload.size()));
	memcpy(vecEncoded.data(), &VPK_ZSTD_CHUNK_MARKER, sizeof(VPK_ZSTD_CHUNK_MARKER));

	const size_t nResult = ZSTD_compress(vecEncoded.data() + sizeof(VPK_ZSTD_CHUNK_MARKER),
		vecEncoded.size() - sizeof(VPK_ZSTD_CHUNK_MARKER), entry.m_Payload.data(), entry.m_Payload.size(), 1);

	if (ZSTD_isError(nResult))
		throw std::runtime_error(ZSTD_getErrorName(nResult));

	vecEncoded.resize(sizeof(VPK_ZSTD_CHUNK_MARKER) + nResult);
	return vecEncoded;
}

static void WriteBytes(const std::filesystem::path& path, const std::vector<uint8>& vecBytes)
{
	std::ofstream stream(path, std::ios::binary | std::ios::trunc);
	if (!stream)
		throw std::runtime_error("failed to create test file");

	stream.write(reinterpret_cast<const char*>(vecBytes.data()), static_cast<std::streamsize>(vecBytes.size()));
	if (!stream)
		throw std::runtime_error("failed to write test file");
}

static void WriteArchive(const std::filesystem::path& path, const std::vector<TestEntrySpec_t>& vecEntries,
	std::vector<uint8>& vecPack, const std::vector<uint8>& vecFixedTreePrefix = {})
{
	std::vector<uint8> vecTree = vecFixedTreePrefix;

	for (const TestEntrySpec_t& entry : vecEntries)
	{
		AppendString(vecTree, entry.m_Extension);
		AppendString(vecTree, entry.m_Directory);
		AppendString(vecTree, entry.m_FileName);

		Append(vecTree, uint32{});
		Append(vecTree, static_cast<uint16>(entry.m_Preload.size()));
		Append(vecTree, VPK_DELTA_PACK_INDEX);

		const std::vector<uint8> vecEncoded = EncodePayload(entry);
		const uint64 nOffset = vecPack.size();
		vecPack.insert(vecPack.end(), vecEncoded.begin(), vecEncoded.end());

		Append(vecTree, entry.m_nLoadFlags);
		Append(vecTree, uint16{});
		Append(vecTree, nOffset);
		Append(vecTree, static_cast<uint64>(vecEncoded.size()));
		Append(vecTree, entry.m_DeclaredSize.value_or(static_cast<uint64>(entry.m_Payload.size())));
		Append(vecTree, TEST_CHUNK_TERMINATOR);
		vecTree.insert(vecTree.end(), entry.m_Preload.begin(), entry.m_Preload.end());

		AppendString(vecTree, "");
		AppendString(vecTree, "");
	}
	AppendString(vecTree, "");

	std::vector<uint8> vecArchive;
	Append(vecArchive, VPK_HEADER_MARKER);
	Append(vecArchive, VPK_MAJOR_VERSION);
	Append(vecArchive, VPK_MINOR_VERSION);
	Append(vecArchive, static_cast<uint32>(vecTree.size()));
	Append(vecArchive, uint32{});
	vecArchive.insert(vecArchive.end(), vecTree.begin(), vecTree.end());
	WriteBytes(path, vecArchive);
}

static std::vector<uint8> ReadAll(CPackedStoreFile& file)
{
	std::vector<uint8> vecOutput(static_cast<size_t>(file.Size()));
	const int64 nRead = file.Read(vecOutput.data(), static_cast<int64>(vecOutput.size()));
	vecOutput.resize(nRead > 0 ? static_cast<size_t>(nRead) : 0);
	return vecOutput;
}

static std::string ReadAllText(const std::shared_ptr<const CPackedStore>& pStore, const char* pszPath)
{
	std::unique_ptr<CPackedStoreFile> pFile = CPackedStoreFile::Open(pStore, pszPath);
	if (!pFile)
		return "<missing>";

	const std::vector<uint8> vecData = ReadAll(*pFile);
	return std::string(vecData.begin(), vecData.end());
}

static void CreateFixture(const std::filesystem::path& root)
{
	const std::filesystem::path vpk = root / "vpk";
	std::filesystem::create_directories(vpk);

	std::vector<uint8> vecPack;
	std::vector<uint8> vecServerPack{ 'l', 'e', 'f', 't', '-', 'r', 'i', 'g', 'h', 't' };

	// Literal directory tree bytes, independent of WriteArchive. The 0x1337
	// pack index belongs to the entry, followed by two 30-byte chunk
	// descriptors (load flags 0x101) separated by 0x0000 and terminated by
	// 0xFFFF. A parser that takes the separator for another pack index cannot
	// read this.
	const std::vector<uint8> vecFixedMultiChunkTree{
		0x74, 0x78, 0x74, 0x00, 0x73, 0x63, 0x72, 0x69, 0x70, 0x74, 0x73, 0x2F,
		0x75, 0x6E, 0x69, 0x74, 0x00, 0x6D, 0x75, 0x6C, 0x74, 0x69, 0x63, 0x68,
		0x75, 0x6E, 0x6B, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x37, 0x13,
		0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x00, 0x00,
		0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00,
	};

	const std::vector<uint8> vecHelloPreload{ 'p', 'r', 'e', '-' };
	const std::vector<uint8> vecHelloPayload{ 'l', 'i', 'n', 'e', '1', '\n', 'l', 'i', 'n', 'e', '2', '\n' };

	WriteArchive(vpk / "client_unit.bsp.pak000_dir.vpk",
		{ { "txt", "scripts/unit", "duplicate", {}, { 'o', 't', 'h', 'e', 'r' }, false } },
		vecPack);
	WriteArchive(vpk / "englishclient_unit.bsp.pak000_dir.vpk",
		{
			{ "txt", "scripts/unit", "duplicate", {}, { 'e', 'n', 'g', 'l', 'i', 's', 'h' }, false },
			{ "txt", "scripts/unit", "hello", vecHelloPreload, vecHelloPayload, true },
			{ "txt", "scripts/unit", "badsize", {}, { 'b', 'a', 'd' }, true, uint64{ 4 } },
			{ "bin", " ", "root", {}, { 0, 1, 2, 3 }, false },
		},
		vecPack);
	WriteArchive(vpk / "englishserver_unit.bsp.pak000_dir.vpk",
		{
			{ "txt", "scripts/unit", "duplicate", {}, { 's', 'e', 'r', 'v', 'e', 'r' }, false },
			{ "txt", "scripts/unit", "hello", vecHelloPreload, vecHelloPayload, true },
			{ "txt", "scripts/unit", "badsize", {}, { 'b', 'a', 'd' }, true, uint64{ 4 } },
			{ "bin", " ", "root", {}, { 0, 1, 2, 3 }, false },
		},
		vecServerPack, vecFixedMultiChunkTree);
	WriteArchive(vpk / "englishserver_ignored.bsp.pak000_dir.vpk.part",
		{ { "txt", "scripts/unit", "partial_download", {}, { 'b', 'a', 'd' }, false } },
		vecServerPack);

	std::vector<uint8> vecMalformed;
	Append(vecMalformed, VPK_HEADER_MARKER);
	Append(vecMalformed, VPK_MAJOR_VERSION);
	Append(vecMalformed, VPK_MINOR_VERSION);
	Append(vecMalformed, uint32{ 1 });
	Append(vecMalformed, uint32{});
	vecMalformed.push_back('x');
	WriteBytes(vpk / "zzzmalformed.pak000_dir.vpk", vecMalformed);

	WriteBytes(vpk / "client_mp_delta_common.bsp.pak000_000.vpk", vecPack);
	WriteBytes(vpk / "server_mp_delta_common.bsp.pak000_000.vpk", vecServerPack);
}

static void TestLookupAndPrecedence(const std::shared_ptr<const CPackedStore>& pServer, const std::shared_ptr<const CPackedStore>& pClient)
{
	Check(pServer->HasFile("SCRIPTS\\UNIT\\DUPLICATE.TXT"), "case and slash normalization");
	Check(!pServer->HasFile("scripts/unit/missing.txt"), "missing entry");
	Check(!pServer->HasFile("scripts/unit/partial_download.txt"), "partial download archive ignored");
	Check(!pClient->HasFile("malformed/entry.txt"), "malformed archive rejected");
	Check(pServer->HasFile("scripts/unit/badsize.txt"), "bad-size entry remains indexed");

	// Chunks decode when read, so a size mismatch surfaces as a failed read.
	std::unique_ptr<CPackedStoreFile> pBadSize = CPackedStoreFile::Open(pServer, "scripts/unit/badsize.txt");
	Check(pBadSize != nullptr, "bad-size entry opens");
	if (pBadSize)
	{
		Check(ReadAll(*pBadSize).empty(), "decoded-size mismatch returns no bytes");
		Check(!pBadSize->IsOk(), "decoded-size mismatch marks the file failed");
	}

	Check(ReadAllText(pServer, "scripts/unit/duplicate.txt") == "server", "English server archive precedence");
	Check(ReadAllText(pClient, "scripts/unit/duplicate.txt") == "english", "English client archive precedence");
	Check(!pClient->HasFile("scripts/unit/multichunk.txt"), "client store excludes server archives");
}

static void TestConcurrentCompressedFirstOpen(const std::shared_ptr<const CPackedStore>& pStore)
{
	std::atomic_bool bOk{ true };
	std::vector<std::thread> vecWorkers;

	for (int i = 0; i < 12; ++i)
	{
		vecWorkers.emplace_back([&]()
		{
			if (ReadAllText(pStore, "scripts/unit/hello.txt") != "pre-line1\nline2\n")
				bOk.store(false, std::memory_order_relaxed);
		});
	}

	for (std::thread& worker : vecWorkers)
		worker.join();

	Check(bOk.load(std::memory_order_relaxed), "concurrent first compressed opens");
}

static void TestCompressedAndPreloadEntry(const std::shared_ptr<const CPackedStore>& pStore)
{
	const std::string svExpected = "pre-line1\nline2\n";
	uint64 nSize = 0;
	Check(pStore->GetFileSize("scripts/unit/hello.txt", nSize), "compressed entry size lookup");
	Check(nSize == svExpected.size(), "compressed entry decompressed size");

	std::unique_ptr<CPackedStoreFile> pFile = CPackedStoreFile::Open(pStore, "scripts/unit/hello.txt");
	Check(pFile != nullptr, "open compressed entry");
	if (!pFile)
		return;

	char szLine[32]{};
	const char* pszResult = pFile->ReadLine(szLine, sizeof(szLine));
	Check(pszResult == szLine && std::string(szLine) == "pre-line1\n", "preload and compressed chunk concatenate");
	pszResult = pFile->ReadLine(szLine, sizeof(szLine));
	Check(pszResult == szLine && std::string(szLine) == "line2\n", "read second line");
	Check(pFile->ReadLine(szLine, sizeof(szLine)) == nullptr, "read eof line result");
	Check(pFile->EndOfFile(), "end of file state");
}

static void TestFixedMultiChunkEntry(const std::shared_ptr<const CPackedStore>& pStore)
{
	Check(ReadAllText(pStore, "scripts/unit/multichunk.txt") == "left-right", "entry-level pack index applies to every chunk");
}

//-----------------------------------------------------------------------------
// Titanfall 2 trees write the entry's archive index between its chunks
// instead of 0 (englishclient_mp_eden: models/colony/antenna_01_colony.mdl in
// archive 2). A separator naming another archive is rejected.
//-----------------------------------------------------------------------------
static void WriteTwoChunkArchive(const std::filesystem::path& dirFile, const uint16 nArchive, const uint16 nSeparator)
{
	std::vector<uint8> vecTree;
	AppendString(vecTree, "txt");
	AppendString(vecTree, "r2");
	AppendString(vecTree, "twochunk");
	Append(vecTree, uint32{});
	Append(vecTree, uint16{});
	Append(vecTree, nArchive);
	for (const uint64 nOffset : { uint64{ 0 }, uint64{ 5 } })
	{
		Append(vecTree, TEST_LOAD_FLAGS_VISIBLE);
		Append(vecTree, uint16{});
		Append(vecTree, nOffset);
		Append(vecTree, uint64{ 5 });
		Append(vecTree, uint64{ 5 });
		Append(vecTree, nOffset ? TEST_CHUNK_TERMINATOR : nSeparator);
	}
	AppendString(vecTree, "");
	AppendString(vecTree, "");
	AppendString(vecTree, "");

	std::vector<uint8> vecArchive;
	Append(vecArchive, VPK_HEADER_MARKER);
	Append(vecArchive, VPK_MAJOR_VERSION);
	Append(vecArchive, VPK_MINOR_VERSION);
	Append(vecArchive, static_cast<uint32>(vecTree.size()));
	Append(vecArchive, uint32{});
	vecArchive.insert(vecArchive.end(), vecTree.begin(), vecTree.end());
	WriteBytes(dirFile, vecArchive);
}

static void TestArchiveIndexSeparator(const std::filesystem::path& root)
{
	const std::filesystem::path vpk = root / "vpk_r2";
	std::filesystem::create_directories(vpk);

	const std::vector<uint8> vecPack{ 'f', 'r', 'o', 'n', 't', '-', 'b', 'a', 'c', 'k' };
	WriteBytes(vpk / "client_mp_r2.bsp.pak000_002.vpk", vecPack);
	WriteBytes(vpk / "client_mp_r1.bsp.pak000_002.vpk", vecPack);

	WriteTwoChunkArchive(vpk / "englishclient_mp_r2.bsp.pak000_dir.vpk", 2, 2);
	const std::shared_ptr<const CPackedStore> pR2 = CPackedStore::CreateFromArchive(vpk / "englishclient_mp_r2.bsp.pak000_dir.vpk");
	Check(pR2 != nullptr, "tree with the entry's archive index as chunk separator parses");
	if (pR2)
		Check(ReadAllText(pR2, "r2/twochunk.txt") == "front-back", "two-chunk entry in archive 2 reads both chunks");

	WriteTwoChunkArchive(vpk / "englishclient_mp_r1.bsp.pak000_dir.vpk", 2, 0);
	const std::shared_ptr<const CPackedStore> pR1 = CPackedStore::CreateFromArchive(vpk / "englishclient_mp_r1.bsp.pak000_dir.vpk");
	Check(pR1 != nullptr && ReadAllText(pR1, "r2/twochunk.txt") == "front-back", "separator 0 in archive 2 (Titanfall 1 trees) still reads");

	WriteTwoChunkArchive(vpk / "englishclient_mp_bad.bsp.pak000_dir.vpk", 2, 3);
	Check(CPackedStore::CreateFromArchive(vpk / "englishclient_mp_bad.bsp.pak000_dir.vpk") == nullptr,
		"separator naming another archive than the entry's is rejected");
}

static void TestSeekTellAndRead(const std::shared_ptr<const CPackedStore>& pStore)
{
	std::unique_ptr<CPackedStoreFile> pFile = CPackedStoreFile::Open(pStore, "scripts/unit/hello.txt");
	Check(pFile != nullptr, "open seek entry");
	if (!pFile)
		return;

	pFile->Seek(4, SEEK_SET);
	Check(pFile->Tell() == 4, "tell after start seek");
	pFile->Seek(2, SEEK_CUR);
	Check(pFile->Tell() == 6, "tell after current seek");
	pFile->Seek(123, 99);
	Check(pFile->Tell() == 6, "invalid origin leaves position unchanged");
	pFile->Seek(-1000, SEEK_SET);
	Check(pFile->Tell() == 0, "negative seek clamps to zero");
	pFile->Seek(-6, SEEK_END);

	char szTail[8]{};
	const int64 nRead = pFile->Read(szTail, 6);
	Check(nRead == 6 && std::string(szTail, szTail + 6) == "line2\n", "tail read value");
}

static void TestRootEntryAndConcurrentOpens(const std::shared_ptr<const CPackedStore>& pStore)
{
	std::unique_ptr<CPackedStoreFile> pRoot = CPackedStoreFile::Open(pStore, "ROOT.BIN");
	Check(pRoot != nullptr, "open root entry");
	if (pRoot)
		Check(ReadAll(*pRoot) == std::vector<uint8>({ 0, 1, 2, 3 }), "root entry bytes");

	std::atomic_bool bOk{ true };
	std::vector<std::thread> vecWorkers;

	for (int i = 0; i < 8; ++i)
	{
		vecWorkers.emplace_back([&]()
		{
			for (int nRun = 0; nRun < 50; ++nRun)
			{
				if (ReadAllText(pStore, "scripts/unit/duplicate.txt") != "server")
				{
					bOk.store(false, std::memory_order_relaxed);
					return;
				}
			}
		});
	}

	for (std::thread& worker : vecWorkers)
		worker.join();

	Check(bOk.load(std::memory_order_relaxed), "concurrent open read close");
}

static void TestFindFiles(const std::shared_ptr<const CPackedStore>& pStore)
{
	std::vector<std::string> vecFiles;
	std::vector<std::string> vecDirs;
	pStore->FindFiles("scripts", "*", vecFiles, &vecDirs);
	Check(vecFiles.empty() && vecDirs.size() == 1 && vecDirs[0] == "unit", "directory listing of an inner directory");

	vecFiles.clear();
	pStore->FindFiles("SCRIPTS\\UNIT", "d*.TXT", vecFiles);
	Check(vecFiles.size() == 1 && vecFiles[0] == "duplicate.txt", "wildcard listing is case-insensitive");
}

static void TestIndexCache(const std::filesystem::path& root)
{
	const std::filesystem::path vpk = root / "vpk";

	VPKIndexStats_t stats;
	const std::shared_ptr<const CPackedStore> pReloaded = CPackedStore::CreateFromDirectory(vpk, EPackedStoreTargets::STORE_TARGET_SERVER, "english", &stats);
	Check(pReloaded && stats.m_bFromCache, "second index build is served from the cache");
	Check(pReloaded && ReadAllText(pReloaded, "scripts/unit/hello.txt") == "pre-line1\nline2\n", "cached index reads");

	std::vector<VPKArchiveStamp_t> vecArchives(1);
	Check(VPKCache_GetArchiveStamp(vpk / "englishserver_unit.bsp.pak000_dir.vpk", vecArchives[0]), "cache archive metadata");

	const std::string svRootKey = VPKCache_GetRootKey(vpk) + "|server|english";
	const std::filesystem::path cachePath = stats.m_CachePath;
	Check(std::filesystem::is_regular_file(cachePath), "index cache created");

	VPKEntryMap_t loaded;
	Check(VPKCache_Load(cachePath, svRootKey, vecArchives, loaded), "index cache reload");
	Check(loaded.size() == 5, "index cache entry count");

	const auto duplicate = loaded.find(std::string_view("scripts/unit/duplicate.txt"));
	Check(duplicate != loaded.end() && duplicate->second.m_nArchiveIndex == 0, "index cache preserves archive precedence");

	std::vector<uint8> vecOriginal;
	{
		std::ifstream stream(cachePath, std::ios::binary);
		vecOriginal.assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
	}

	Check(vecOriginal.size() > 32, "index cache has payload");
	if (vecOriginal.size() > 32)
	{
		std::vector<uint8> vecCorrupted = vecOriginal;
		vecCorrupted[vecCorrupted.size() / 2] ^= 0x80;
		WriteBytes(cachePath, vecCorrupted);

		VPKEntryMap_t unchanged;
		unchanged.emplace("sentinel", VPKEntryBlock_t{});
		Check(!VPKCache_Load(cachePath, svRootKey, vecArchives, unchanged), "corrupt index cache rejected");
		Check(unchanged.size() == 1 && unchanged.count(std::string_view("sentinel")) == 1, "corrupt cache does not partially mutate index");

		WriteBytes(cachePath, vecOriginal);
		loaded.clear();
		Check(VPKCache_Load(cachePath, svRootKey, vecArchives, loaded), "restored index cache reload");
	}

	std::vector<VPKArchiveStamp_t> vecStale = vecArchives;
	++vecStale[0].m_nSize;

	VPKEntryMap_t staleTarget;
	staleTarget.emplace("sentinel", VPKEntryBlock_t{});
	Check(!VPKCache_Load(cachePath, svRootKey, vecStale, staleTarget), "stale archive metadata rejects cache");
	Check(staleTarget.size() == 1 && staleTarget.count(std::string_view("sentinel")) == 1, "stale cache does not partially mutate index");
}

//-----------------------------------------------------------------------------
// Entries without load flag 0x100 are not visible and the next archive serves
// the path, as in R1's reader; the mp_mia/mp_nest2 legacy class trees invert
// that bit where 0x400 is set and show bare inactive model records.
//-----------------------------------------------------------------------------
static void TestLoadFlagVisibility(const std::filesystem::path& root)
{
	const std::filesystem::path vpk = root / "vpk_flags";
	std::filesystem::create_directories(vpk);

	std::vector<uint8> vecPack;
	const auto text = [](const char* pszText) { return std::vector<uint8>(pszText, pszText + strlen(pszText)); };

	// Order: '_common.' first, then by name (mp_mia before mp_zzz).
	WriteArchive(vpk / "englishclient_mp_common.bsp.pak000_dir.vpk",
		{
			{ "txt", "flags", "shown", {}, text("common"), false, std::nullopt, 0x101 },
			{ "txt", "flags", "hidden", {}, text("stale"), false, std::nullopt, 0x001 },
			{ "txt", "flags", "hiddenclass", {}, text("stale"), false, std::nullopt, 0x401 },
			{ "txt", "flags", "visibleclass", {}, text("common"), false, std::nullopt, 0x501 },
			{ "txt", "flags", "gone", {}, text("stale"), false, std::nullopt, 0x001 },
		},
		vecPack);
	WriteArchive(vpk / "englishclient_mp_mia.bsp.pak000_dir.vpk",
		{
			{ "txt", "legacy", "invertedhidden", {}, text("stale"), false, std::nullopt, 0x501 },
			{ "txt", "legacy", "invertedshown", {}, text("mia"), false, std::nullopt, 0x401 },
			{ "mdl", "legacy", "model", {}, text("mia"), false, std::nullopt, 0x001 },
			{ "vtx", "legacy", "model.dx11", {}, text("mia"), false, std::nullopt, 0x001 },
			{ "txt", "legacy", "plain", {}, text("stale"), false, std::nullopt, 0x001 },
		},
		vecPack);
	WriteArchive(vpk / "englishclient_mp_nonlegacy.bsp.pak000_dir.vpk",
		{
			{ "mdl", "nonlegacy", "model", {}, text("stale"), false, std::nullopt, 0x001 },
		},
		vecPack);
	WriteArchive(vpk / "englishclient_mp_zzz.bsp.pak000_dir.vpk",
		{
			{ "txt", "flags", "hidden", {}, text("map"), false, std::nullopt, 0x101 },
			{ "txt", "flags", "hiddenclass", {}, text("map"), false, std::nullopt, 0x101 },
			{ "txt", "legacy", "invertedhidden", {}, text("map"), false, std::nullopt, 0x101 },
		},
		vecPack);
	WriteBytes(vpk / "client_mp_delta_common.bsp.pak000_000.vpk", vecPack);

	const std::shared_ptr<const CPackedStore> pStore =
		CPackedStore::CreateFromDirectory(vpk, EPackedStoreTargets::STORE_TARGET_CLIENT, "english");
	Check(pStore != nullptr, "load flag store builds");
	if (!pStore)
		return;

	Check(ReadAllText(pStore, "flags/shown.txt") == "common", "0x101 entry is visible");
	Check(ReadAllText(pStore, "flags/hidden.txt") == "map", "0x001 entry falls through to the next archive");
	Check(ReadAllText(pStore, "flags/hiddenclass.txt") == "map", "0x401 entry outside a legacy tree is not visible");
	Check(ReadAllText(pStore, "flags/visibleclass.txt") == "common", "0x501 entry outside a legacy tree is visible");
	Check(!pStore->HasFile("flags/gone.txt"), "entry visible in no archive is missing");
	Check(ReadAllText(pStore, "legacy/invertedhidden.txt") == "map", "0x501 entry in a legacy tree is not visible");
	Check(ReadAllText(pStore, "legacy/invertedshown.txt") == "mia", "0x401 entry in a legacy tree is visible");
	Check(pStore->HasFile("legacy/model.mdl") && pStore->HasFile("legacy/model.dx11.vtx"),
		"inactive model records in a legacy tree are visible");
	Check(!pStore->HasFile("legacy/plain.txt"), "inactive non-model record in a legacy tree is not visible");
	Check(!pStore->HasFile("nonlegacy/model.mdl"), "inactive model record outside a legacy tree is not visible");

	std::vector<std::string> vecFiles;
	pStore->FindFiles("flags", "*", vecFiles);
	Check(std::find(vecFiles.begin(), vecFiles.end(), "gone.txt") == vecFiles.end(), "invisible entry is not listed");
}

static void TestMultiStorePrefetch(const std::filesystem::path& root)
{
	const std::filesystem::path dir = root / "vpk_prefetch_multi";
	const std::filesystem::path addonDir = dir / "addons";
	std::filesystem::create_directories(addonDir);

	const auto makePayload = [](const char* pszTag)
	{
		std::vector<uint8> vec;
		for (int i = 0; i < 64; ++i)
		{
			const std::string line = std::string(pszTag) + "_" + std::to_string(i) + "\n";
			vec.insert(vec.end(), line.begin(), line.end());
		}
		return vec;
	};

	const std::vector<uint8> vecBasePayload = makePayload("base_chunk");
	const std::vector<uint8> vecAddonPayload = makePayload("addon_chunk");

	std::vector<uint8> vecPack;
	WriteArchive(dir / "englishclient_mp_common.bsp.pak000_dir.vpk",
		{ { "txt", "prefetch", "base", {}, vecBasePayload, true } },
		vecPack);
	WriteArchive(addonDir / "kc_addon_dir.vpk",
		{ { "txt", "prefetch", "addon", {}, vecAddonPayload, true } },
		vecPack);
	WriteBytes(dir / "client_mp_delta_common.bsp.pak000_000.vpk", vecPack);

	const std::shared_ptr<const CPackedStore> pBase =
		CPackedStore::CreateFromDirectory(dir, EPackedStoreTargets::STORE_TARGET_CLIENT, "english");
	const std::shared_ptr<const CPackedStore> pAddon =
		CPackedStore::CreateFromArchive(addonDir / "kc_addon_dir.vpk", dir);
	Check(pBase && pAddon, "multi-store prefetch fixture builds");
	if (!pBase || !pAddon)
		return;

	const std::vector<std::shared_ptr<const CPackedStore>> vecStores{ pBase, pAddon };
	const std::string svRootKey = VPKCache_GetRootKey(dir);

	// Pass 1: record chunks from both base and addon stores.
	VPKPrefetch_Begin(vecStores, svRootKey, "mp_multi_test", 2, 16ULL * 1024 * 1024, false);
	const std::string svBaseExpected(vecBasePayload.begin(), vecBasePayload.end());
	const std::string svAddonExpected(vecAddonPayload.begin(), vecAddonPayload.end());
	Check(ReadAllText(pBase, "prefetch/base.txt") == svBaseExpected, "multi-store pass 1 base read");
	Check(ReadAllText(pAddon, "prefetch/addon.txt") == svAddonExpected, "multi-store pass 1 addon read");
	VPKPrefetchStats_t stats1;
	Check(VPKPrefetch_End(true, stats1), "multi-store pass 1 ends");
	Check(stats1.m_nRecorded == 2 && stats1.m_bStored, "multi-store pass 1 records base + addon chunks");

	// Pass 2: prefetch both stores with verify mode enabled.
	VPKPrefetch_Begin(vecStores, svRootKey, "mp_multi_test", 2, 16ULL * 1024 * 1024, true);
	Check(ReadAllText(pBase, "prefetch/base.txt") == svBaseExpected, "multi-store pass 2 base read");
	Check(ReadAllText(pAddon, "prefetch/addon.txt") == svAddonExpected, "multi-store pass 2 addon read");
	VPKPrefetchStats_t stats2;
	Check(VPKPrefetch_End(true, stats2), "multi-store pass 2 ends");
	Check(stats2.m_nListed == 2 && stats2.m_nVerifyMismatches == 0, "multi-store pass 2 lists both chunks with zero verify mismatches");

	// Pass 3: changing the mounted store set invalidates the cached list cleanly.
	VPKPrefetch_Begin(pBase, svRootKey, "mp_multi_test", 2, 16ULL * 1024 * 1024, false);
	VPKPrefetchStats_t stats3;
	Check(VPKPrefetch_End(false, stats3), "multi-store pass 3 ends");
	Check(stats3.m_nListed == 0, "changed store set invalidates cached prefetch list");
}

static void TestServerFallbackToClient(const std::filesystem::path& root)
{
	const auto runCase = [](const std::filesystem::path& dir, const char* pszLabel, const auto& setupServerPack)
	{
		std::filesystem::remove_all(dir);
		std::filesystem::create_directories(dir);

		std::vector<uint8> vecClientPack;
		std::vector<uint8> vecUnusedServerPack;
		const auto text = [](const char* pszText) { return std::vector<uint8>(pszText, pszText + strlen(pszText)); };

		WriteArchive(dir / "englishclient_unit.bsp.pak000_dir.vpk",
			{ { "txt", "scripts/unit", "whoami", {}, text("client-fallback"), false } },
			vecClientPack);
		WriteArchive(dir / "englishserver_unit.bsp.pak000_dir.vpk",
			{ { "txt", "scripts/unit", "whoami", {}, text("server-broken"), false } },
			vecUnusedServerPack);
		WriteBytes(dir / "client_mp_delta_common.bsp.pak000_000.vpk", vecClientPack);

		setupServerPack(dir);

		const std::shared_ptr<const CPackedStore> pServer =
			CPackedStore::CreateFromDirectory(dir, EPackedStoreTargets::STORE_TARGET_SERVER, "english");
		Check(pServer != nullptr && ReadAllText(pServer, "scripts/unit/whoami.txt") == "client-fallback", pszLabel);
	};

	runCase(root / "vpk_fallback_missing", "server falls back to client VPK when server delta pack is missing",
		[](const std::filesystem::path&) {});
	runCase(root / "vpk_fallback_empty", "server falls back to client VPK when server delta pack is empty",
		[](const std::filesystem::path& dir) { WriteBytes(dir / "server_mp_delta_common.bsp.pak000_000.vpk", {}); });
	runCase(root / "vpk_fallback_alias", "server falls back to client VPK when server delta pack aliases client pack",
		[](const std::filesystem::path& dir)
		{
			std::error_code ec;
			std::filesystem::create_hard_link(dir / "client_mp_delta_common.bsp.pak000_000.vpk",
				dir / "server_mp_delta_common.bsp.pak000_000.vpk", ec);
			Check(!ec, "hard link fixture created");
		});
}

static void TestLanguageSelection(const std::filesystem::path& root)
{
	const std::filesystem::path dir = root / "vpk_languages";
	std::filesystem::create_directories(dir);
	const auto text = [](const std::string& svText) { return std::vector<uint8>(svText.begin(), svText.end()); };

	const auto writeSet = [&](const char* pszTarget)
	{
		const std::string svTarget(pszTarget);
		std::vector<uint8> vecPack;
		WriteArchive(dir / ("english" + svTarget + "_mp_common.bsp.pak000_dir.vpk"),
			{
				{ "ogg", "sound/dialogue", "shared", {}, text(svTarget + "-english"), true },
				{ "ogg", "sound/dialogue", "fallback", {}, text(svTarget + "-fallback"), true },
				{ "ogg", "sound/dialogue", "map", {}, text("english-common"), false },
			}, vecPack);
		WriteArchive(dir / ("russian" + svTarget + "_mp_common.bsp.pak000_dir.vpk"),
			{
				{ "ogg", "sound/dialogue", "shared", {}, text(svTarget + "-russian"), true },
				{ "ogg", "sound/dialogue", "only_russian", {}, text("russian-only"), false },
			}, vecPack);
		WriteArchive(dir / ("russian" + svTarget + "_mp_zzz.bsp.pak000_dir.vpk"),
			{ { "ogg", "sound/dialogue", "map", {}, text("russian-map"), false } }, vecPack);
		WriteArchive(dir / ("french" + svTarget + "_mp_common.bsp.pak000_dir.vpk"),
			{
				{ "ogg", "sound/dialogue", "shared", {}, text("wrong-french"), false },
				{ "ogg", "sound/dialogue", "only_french", {}, text("wrong-french"), false },
			}, vecPack);
		WriteArchive(dir / (svTarget + "_mp_common.bsp.pak000_dir.vpk"),
			{
				{ "ogg", "sound/dialogue", "shared", {}, text("neutral-shadow"), false },
				{ "ogg", "sound/dialogue", "neutral", {}, text("neutral-only"), false },
			}, vecPack);
		WriteBytes(dir / (svTarget + "_mp_delta_common.bsp.pak000_000.vpk"), vecPack);
	};
	writeSet("client");
	writeSet("server");

	for (const EPackedStoreTargets target : { EPackedStoreTargets::STORE_TARGET_CLIENT, EPackedStoreTargets::STORE_TARGET_SERVER })
	{
		const std::string svTarget = target == EPackedStoreTargets::STORE_TARGET_CLIENT ? "client" : "server";
		VPKIndexStats_t russianStats;
		const auto pRussian = CPackedStore::CreateFromDirectory(dir, target, "russian", &russianStats);
		const auto pEnglish = CPackedStore::CreateFromDirectory(dir, target, "english");
		const auto pUnavailable = CPackedStore::CreateFromDirectory(dir, target, "german");
		if (!pRussian || !pEnglish || !pUnavailable)
		{
			Check(false, "language fixture stores build");
			continue;
		}

		Check(ReadAllText(pRussian, "sound/dialogue/shared.ogg") == svTarget + "-russian",
			"selected language wins the same audio path without crossing client/server targets");
		Check(ReadAllText(pRussian, "sound/dialogue/fallback.ogg") == svTarget + "-fallback",
			"missing localized audio falls back to English");
		Check(ReadAllText(pRussian, "sound/dialogue/map.ogg") == "russian-map",
			"selected-language map entry wins an English common entry");
		Check(ReadAllText(pRussian, "sound/dialogue/neutral.ogg") == "neutral-only",
			"unprefixed content remains available");
		Check(ReadAllText(pRussian, "sound/dialogue/only_russian.ogg") == "russian-only",
			"localized-only content is available in the selected language");
		Check(!pRussian->HasFile("sound/dialogue/only_french.ogg"), "unrelated language cannot fill a missing audio path");
		Check(ReadAllText(pEnglish, "sound/dialogue/shared.ogg") == svTarget + "-english",
			"English remains selected on a subsequent launch");
		Check(!pEnglish->HasFile("sound/dialogue/only_russian.ogg"), "English cannot leak localized-only content");
		Check(ReadAllText(pUnavailable, "sound/dialogue/shared.ogg") == svTarget + "-english"
			&& !pUnavailable->HasFile("sound/dialogue/only_french.ogg"),
			"an unavailable language falls back to English rather than another installed language");

		VPKIndexStats_t reloadedStats;
		const auto pReloaded = CPackedStore::CreateFromDirectory(dir, target, "RUSSIAN", &reloadedStats);
		Check(pReloaded && reloadedStats.m_bFromCache
			&& ReadAllText(pReloaded, "sound/dialogue/shared.ogg") == svTarget + "-russian",
			"case-insensitive language cache preserves localized bytes after another language was loaded");
	}
}

void PackedStore_RunTests()
{
	const std::filesystem::path root = std::filesystem::temp_directory_path()
		/ ("r1delta_vpk_tests_" + std::to_string(GetCurrentProcessId()));

	std::filesystem::remove_all(root);
	CreateFixture(root);

	// Updates both the CRT and the process environment.
	_wputenv_s(VPK_CACHE_DIR_ENV, (root / "cache").wstring().c_str());

	try
	{
		VPKIndexStats_t stats;
		const std::shared_ptr<const CPackedStore> pServer =
			CPackedStore::CreateFromDirectory(root / "vpk", EPackedStoreTargets::STORE_TARGET_SERVER, "english", &stats);
		const std::shared_ptr<const CPackedStore> pClient =
			CPackedStore::CreateFromDirectory(root / "vpk", EPackedStoreTargets::STORE_TARGET_CLIENT, "english");

		Check(pServer && pClient, "stores build");
		if (pServer && pClient)
		{
			Check(!stats.m_bFromCache && stats.m_bCacheStored, "first index build stores the cache");
			Check(stats.m_nArchiveCount == 1 && pServer->GetEntryCount() == 5, "server store indexes the server archive");

			TestConcurrentCompressedFirstOpen(pServer);
			TestLookupAndPrecedence(pServer, pClient);
			TestCompressedAndPreloadEntry(pServer);
			TestFixedMultiChunkEntry(pServer);
			TestSeekTellAndRead(pServer);
			TestRootEntryAndConcurrentOpens(pServer);
			TestFindFiles(pServer);
			TestIndexCache(root);
			TestLoadFlagVisibility(root);
			TestArchiveIndexSeparator(root);
			TestMultiStorePrefetch(root);
			TestServerFallbackToClient(root);
			TestLanguageSelection(root);
		}
	}
	catch (...)
	{
		std::filesystem::remove_all(root);
		throw;
	}

	std::filesystem::remove_all(root);
}
