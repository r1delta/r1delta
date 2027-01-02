//=============================================================================//
//
// Purpose: Client/server sound-script consistency checking.
//
// Fingerprint "<count>:<engineCrc>:<mapping>:<set>" (hex): 'mapping' is
// FNV-1a over (index, name hash) pairs, 'set' over the 256 bucket sums; a
// name's bucket is FNV1a32(lowercase name) & 255 and a bucket holds the sum
// of its names' hashes, so a pure index shift leaves every bucket unchanged
// while an added, removed or renamed alias changes exactly its own bucket.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier1/convar.h"
#include "tier1/cvar.h"
#include "engine/baseclientstate.h"
#include "engine/cmd.h"
#include "engine/net_chan.h"
#include "filesystem/addonmanager.h"
#include "filesystem/vpkmount.h"
#include "game/server/util_server.h"
#include "game/shared/parity_common.h"
#include "game/shared/persistentdata.h"
#include "game/shared/persistentdata_client.h"
#include "game/shared/sound_script_check.h"
#include "engine/audio/sound_audio_file.h"

#include <algorithm>
#include <iterator>
#include <filesystem>

static ConVar delta_soundtable_check("delta_soundtable_check", "1", FCVAR_GAMEDLL,
	"Clients whose sound scripts differ from this server's disconnect (0 = they only get a warning)");

constexpr int SOUNDSCRIPT_HASHES_PER_CHUNK = SOUNDSCRIPT_BUCKETS / SOUNDSCRIPT_UPLOAD_CHUNKS;
static_assert(SOUNDSCRIPT_HASHES_PER_CHUNK * 8 < sizeof(SoundScriptUploadChunk_t::value), "bucket chunk does not fit a convar value");

// A real content mismatch touches a handful of buckets; beyond this the
// verdict lists counts only.
constexpr int SOUNDSCRIPT_MAX_NAMED_BUCKETS = 8;
constexpr size_t SOUNDSCRIPT_MAX_NAMES_PER_BUCKET = 1024;

constexpr uint32 FNV32_OFFSET = 2166136261u;
constexpr uint32 FNV32_PRIME = 16777619u;

constexpr size_t SOUNDSCRIPT_COMMAND_SIZE = 512;

struct LocalAliasTable_t
{
	const uint8* m_pRecords = nullptr;
	int m_nCount = 0;
	uint32 m_nEngineCrc = 0;

	const char* NameAt(const int nIndex) const
	{
		return reinterpret_cast<const SoundAliasRecord_t*>(m_pRecords)[nIndex].m_pszName;
	}
};

static bool SoundScript_ReadLocalTable(LocalAliasTable_t& table)
{
	table.m_pRecords = SoundAlias_GetAliasRecords();
	table.m_nCount = SoundAlias_GetCount();
	table.m_nEngineCrc = SoundAlias_GetScriptCrc();

	return table.m_nCount > 0;
}

// FNV-1a over the case folded name: alias lookup is case-insensitive.
static uint32 SoundScript_HashName(const char* const pszName)
{
	uint32 nHash = FNV32_OFFSET;

	for (const unsigned char* c = reinterpret_cast<const unsigned char*>(pszName); *c; ++c)
	{
		const unsigned char cFolded = (*c >= 'A' && *c <= 'Z') ? static_cast<unsigned char>(*c - 'A' + 'a') : *c;
		nHash ^= cFolded;
		nHash *= FNV32_PRIME;
	}

	return nHash;
}

static int SoundScript_BucketOf(const char* const pszName)
{
	return static_cast<int>(SoundScript_HashName(pszName) & (SOUNDSCRIPT_BUCKETS - 1));
}

struct Fingerprint_t
{
	int m_nAliases = 0;
	uint32 m_nEngineCrc = 0;
	uint32 m_nMapping = 0; // index -> name; what the wire depends on
	uint32 m_nSet = 0;     // name multiset; order independent
};

static bool SoundScript_Summarize(const LocalAliasTable_t& table, Fingerprint_t& fingerprint, uint32 (&buckets)[SOUNDSCRIPT_BUCKETS])
{
	memset(buckets, 0, sizeof(buckets));
	uint32 nMapping = FNV32_OFFSET;

	for (int i = 0; i < table.m_nCount; ++i)
	{
		const char* const pszName = table.NameAt(i);

		if (!pszName)
			return false;

		const uint32 nHash = SoundScript_HashName(pszName);
		nMapping = (nMapping ^ static_cast<uint32>(i)) * FNV32_PRIME;
		nMapping = (nMapping ^ nHash) * FNV32_PRIME;
		buckets[nHash & (SOUNDSCRIPT_BUCKETS - 1)] += nHash;
	}

	uint32 nSet = FNV32_OFFSET;
	for (const uint32 nBucket : buckets)
		nSet = (nSet ^ nBucket) * FNV32_PRIME;

	fingerprint.m_nAliases = table.m_nCount;
	fingerprint.m_nEngineCrc = table.m_nEngineCrc;
	fingerprint.m_nMapping = nMapping;
	fingerprint.m_nSet = nSet;
	return true;
}

static void SoundScript_FormatFingerprint(const Fingerprint_t& value, char* const pszOut, const size_t nOutSize)
{
	snprintf(pszOut, nOutSize, "%d:%08x:%08x:%08x", value.m_nAliases, value.m_nEngineCrc, value.m_nMapping, value.m_nSet);
}

bool SoundScriptCheck_FormatLocalFingerprint(char* const pszOut, const size_t nOutSize)
{
	LocalAliasTable_t table;
	Fingerprint_t fingerprint;
	uint32 buckets[SOUNDSCRIPT_BUCKETS];

	if (!SoundScript_ReadLocalTable(table) || !SoundScript_Summarize(table, fingerprint, buckets))
		return false;

	SoundScript_FormatFingerprint(fingerprint, pszOut, nOutSize);
	return true;
}

void SoundScriptCheck_PrintLocalFingerprint(const char* const pszLabel)
{
	char szFingerprint[64];
	if (!SoundScriptCheck_FormatLocalFingerprint(szFingerprint, sizeof(szFingerprint)))
	{
		Msg(eDLL_T::AUDIO, "%s: native sound scripts are not loaded\n", pszLabel);
		return;
	}
	Msg(eDLL_T::AUDIO, "%s: %d native aliases, crc %08x, fingerprint %s\n",
		pszLabel, SoundAlias_GetCount(), SoundAlias_GetScriptCrc(), szFingerprint);
}

static bool SoundScript_ParseFingerprint(const char* const pszText, Fingerprint_t& out)
{
	Fingerprint_t value;

	if (!pszText || sscanf_s(pszText, "%d:%x:%x:%x", &value.m_nAliases, &value.m_nEngineCrc, &value.m_nMapping, &value.m_nSet) != 4
		|| value.m_nAliases <= 0)
		return false;

	out = value;
	return true;
}

// The engine CRC also hashes which script file declared each alias; playback
// only depends on the index -> name mapping.
static bool SoundScript_SameMapping(const Fingerprint_t& a, const Fingerprint_t& b)
{
	return a.m_nAliases == b.m_nAliases && a.m_nMapping == b.m_nMapping;
}

static int SoundScript_HexDigit(const char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

static bool SoundScript_NameLess(const string& a, const string& b)
{
	return _stricmp(a.c_str(), b.c_str()) < 0;
}

//-----------------------------------------------------------------------------
// Client
//-----------------------------------------------------------------------------
struct SoundScriptClientState_t
{
	ConVar* m_pMarker = nullptr;
	bool m_bPrepared = false;
	SoundScriptUploadChunk_t m_Chunks[SOUNDSCRIPT_UPLOAD_CHUNKS] = {};
	bool m_bAwaitingVerdict = false;
	vector<pair<int, string>> m_ServerNames;
};

static SoundScriptClientState_t s_SoundClient;
static string s_svSoundScriptAutoDisabledAddr;
static uint64 s_nSoundScriptAutoDisabledRevision = 0;

static string SoundScript_CurrentServerAddress()
{
	if (!g_pClientState)
		return {};

	const CNetChan* const pChannel = g_pClientState->GetNetChannel();
	const char* const pszAddr = pChannel ? pChannel->GetAddress() : nullptr;
	return pszAddr ? string(pszAddr) : string();
}

static bool SoundScript_IsLoopbackAddress(const string& svAddr)
{
	return svAddr == "loopback"
		|| svAddr.rfind("[::1]", 0) == 0
		|| svAddr.rfind("127.0.0.1", 0) == 0;
}

static bool SoundScript_HasRegularFileUnder(const std::filesystem::path& dir)
{
	std::error_code ec;
	if (!std::filesystem::is_directory(dir, ec) || ec)
		return false;

	std::filesystem::recursive_directory_iterator it(dir, ec);
	for (const std::filesystem::recursive_directory_iterator end; !ec && it != end; it.increment(ec))
	{
		std::error_code fileEc;
		if (it->is_regular_file(fileEc) && !fileEc)
			return true;
	}

	return false;
}

static bool SoundScript_HasGameSoundsFile(const std::filesystem::path& scriptsDir)
{
	std::error_code ec;
	if (!std::filesystem::is_directory(scriptsDir, ec) || ec)
		return false;

	std::filesystem::directory_iterator it(scriptsDir, ec);
	for (const std::filesystem::directory_iterator end; !ec && it != end; it.increment(ec))
	{
		std::error_code fileEc;
		if (!it->is_regular_file(fileEc) || fileEc)
			continue;

		const string svName = VPK_PathToString(it->path().filename());
		if (svName.size() >= 11 && _strnicmp(svName.c_str(), "game_sounds", 11) == 0)
			return true;
	}

	return false;
}

static bool SoundScript_AddonOverridesSounds(const AddonInfo_t& addon)
{
	const string svAddonsDir = Addons_GetDirectory();
	if (svAddonsDir.empty())
		return false;

	const std::filesystem::path addonPath = std::filesystem::path(svAddonsDir) / addon.m_Name;
	if (!addon.m_bIsArchive)
	{
		return SoundScript_HasRegularFileUnder(addonPath / "scripts" / "sounds")
			|| SoundScript_HasRegularFileUnder(addonPath / "scripts" / "addon_sounds")
			|| SoundScript_HasGameSoundsFile(addonPath / "scripts")
			|| SoundScript_HasRegularFileUnder(addonPath / "overrides" / "scripts" / "sounds")
			|| SoundScript_HasRegularFileUnder(addonPath / "overrides" / "scripts" / "addon_sounds")
			|| SoundScript_HasGameSoundsFile(addonPath / "overrides" / "scripts");
	}

	std::shared_ptr<const CPackedStore> pStore = VPKMount_FindAddonStore(addonPath);
	if (!pStore)
		pStore = CPackedStore::CreateFromArchive(addonPath);
	if (!pStore)
		return false;

	for (const auto& [svKey, _] : pStore->GetEntries())
	{
		if (svKey.rfind("scripts/sounds/", 0) == 0
			|| svKey.rfind("scripts/addon_sounds/", 0) == 0
			|| svKey.rfind("scripts/game_sounds", 0) == 0
			|| svKey.rfind("overrides/scripts/sounds/", 0) == 0
			|| svKey.rfind("overrides/scripts/addon_sounds/", 0) == 0
			|| svKey.rfind("overrides/scripts/game_sounds", 0) == 0)
		{
			return true;
		}
	}

	return false;
}

static bool SoundScript_TryAutoDisableAndRetry()
{
	if (IsDedicated())
		return false;

	const string svAddr = SoundScript_CurrentServerAddress();
	if (SoundScript_IsLoopbackAddress(svAddr))
		return false;

	if (!s_svSoundScriptAutoDisabledAddr.empty()
		&& s_svSoundScriptAutoDisabledAddr == svAddr
		&& s_nSoundScriptAutoDisabledRevision == Addons_GetRevision())
	{
		return false;
	}

	vector<AddonInfo_t> vecAddons;
	if (!Addons_GetList(vecAddons))
		return false;

	vector<string> vecDisabled;
	for (const AddonInfo_t& addon : vecAddons)
	{
		if (!addon.m_bEnabled || !SoundScript_AddonOverridesSounds(addon))
			continue;

		if (Addons_SetEnabled(addon.m_Name.c_str(), false))
			vecDisabled.push_back(addon.m_Name);
	}

	if (vecDisabled.empty())
		return false;

	Addons_Apply();
	S_LoadGameSoundManifest();
	Addons_RequestScriptReload();
	s_svSoundScriptAutoDisabledAddr = svAddr;
	s_nSoundScriptAutoDisabledRevision = Addons_GetRevision();

	string svList;
	for (size_t i = 0; i < vecDisabled.size(); ++i)
	{
		if (i)
			svList += ", ";
		svList += vecDisabled[i];
	}

	Parity_Report(true, "R1Delta sound scripts: disabled incompatible sound mod(s): %s; retrying connection\n", svList.c_str());
	Cbuf_AddDeferredText(ECommandTarget_t::CBUF_FIRST_PLAYER, "retry\n");
	return true;
}

static void SoundScript_PrintNames(const char* const pszHeading, const vector<string>& names)
{
	if (names.empty())
		return;

	Parity_Report(true, "%s (%zu):\n", pszHeading, names.size());

	for (const string& svName : names)
		Parity_Report(false, "    %s\n", svName.c_str());
}

static void SoundScript_ClientVerdict(const CCommand& args)
{
	s_SoundClient.m_bAwaitingVerdict = false;
	vector<pair<int, string>> received = std::move(s_SoundClient.m_ServerNames);
	s_SoundClient.m_ServerNames.clear();

	const bool bEnforce = atoi(args.Arg(2)) != 0;
	Fingerprint_t server;

	if (!SoundScript_ParseFingerprint(args.Arg(3), server))
	{
		Warning(eDLL_T::CLIENT, "R1Delta sound scripts: the server sent an unreadable verdict \"%s\"\n", args.Arg(3));
		return;
	}

	const int nDifferingBuckets = atoi(args.Arg(4));
	bool bListed[SOUNDSCRIPT_BUCKETS] = {};
	int nListedCount = 0;

	for (const char* c = args.Arg(5); *c;)
	{
		char* pszEnd = nullptr;
		const long nBucket = strtol(c, &pszEnd, 10);

		if (pszEnd == c)
			break;

		if (nBucket >= 0 && nBucket < SOUNDSCRIPT_BUCKETS && !bListed[nBucket])
		{
			bListed[nBucket] = true;
			++nListedCount;
		}

		c = *pszEnd == ',' ? pszEnd + 1 : pszEnd;
	}

	LocalAliasTable_t table;
	Fingerprint_t local;
	uint32 buckets[SOUNDSCRIPT_BUCKETS];

	if (!SoundScript_ReadLocalTable(table) || !SoundScript_Summarize(table, local, buckets))
	{
		Warning(eDLL_T::CLIENT, "R1Delta sound scripts: cannot read the local alias table to compare with the server\n");
		return;
	}

	// Equal names share a bucket, so one multiset difference over every listed
	// bucket names both sides exactly.
	vector<string> mine;
	for (int i = 0; i < table.m_nCount; ++i)
	{
		const char* const pszName = table.NameAt(i);

		if (bListed[SoundScript_BucketOf(pszName)])
			mine.emplace_back(pszName);
	}

	vector<string> theirs;
	theirs.reserve(received.size());

	for (pair<int, string>& entry : received)
	{
		if (bListed[entry.first])
			theirs.push_back(std::move(entry.second));
	}

	std::sort(mine.begin(), mine.end(), SoundScript_NameLess);
	std::sort(theirs.begin(), theirs.end(), SoundScript_NameLess);

	vector<string> clientOnly;
	vector<string> serverOnly;
	std::set_difference(mine.begin(), mine.end(), theirs.begin(), theirs.end(), std::back_inserter(clientOnly), SoundScript_NameLess);
	std::set_difference(theirs.begin(), theirs.end(), mine.begin(), mine.end(), std::back_inserter(serverOnly), SoundScript_NameLess);

	const char* const pszLead = bEnforce ? "Client/server sounds do not match, disconnecting" : "Client/server sounds do not match";
	char szReason[PARITY_MAX_REASON + 1] = {};

	if (!clientOnly.empty() || !serverOnly.empty())
	{
		const size_t nBudget = clientOnly.empty() || serverOnly.empty() ? 150 : 70;
		string svDetail;

		if (!clientOnly.empty())
			svDetail += "you have " + Parity_QuotedList(clientOnly, nBudget) + " that the server doesn't have";

		if (!serverOnly.empty())
		{
			if (!svDetail.empty())
				svDetail += "; ";
			svDetail += "the server has " + Parity_QuotedList(serverOnly, nBudget) + " that your client doesn't have";
		}

		snprintf(szReason, sizeof(szReason), "%s (%s)", pszLead, svDetail.c_str());
	}
	else if (server.m_nSet == local.m_nSet)
	{
		snprintf(szReason, sizeof(szReason),
			"%s (same %d sounds, loaded in a different order; remove sound script mods the server does not run)",
			pszLead, local.m_nAliases);
	}
	else
	{
		snprintf(szReason, sizeof(szReason), "%s (you have %d sounds, the server has %d)",
			pszLead, local.m_nAliases, server.m_nAliases);
	}

	SoundScriptCheck_PrintLocalFingerprint("R1Delta sound scripts: this client");
	Parity_Report(true, "R1Delta sound scripts: %s\n", szReason);
	Parity_Report(true, "R1Delta sound scripts: client %d aliases (crc %08x), server %d aliases (crc %08x)\n",
		local.m_nAliases, local.m_nEngineCrc, server.m_nAliases, server.m_nEngineCrc);
	SoundScript_PrintNames("Sounds only on this client", clientOnly);
	SoundScript_PrintNames("Sounds only on the server", serverOnly);

	if (nDifferingBuckets > nListedCount)
	{
		Warning(eDLL_T::CLIENT, "R1Delta sound scripts: %d of %d differing name groups were not listed\n",
			nDifferingBuckets - nListedCount, nDifferingBuckets);
	}

	if (bEnforce)
	{
		const bool bClientSideMismatch = !clientOnly.empty()
			|| server.m_nSet == local.m_nSet
			|| local.m_nAliases > server.m_nAliases;
		if (bClientSideMismatch && SoundScript_TryAutoDisableAndRetry())
			return;

		Parity_DisconnectWithReason(szReason);
	}
}

static void SoundScript_Command_f(const CCommand& args)
{
	if (args.ArgC() < 2 || !s_SoundClient.m_bAwaitingVerdict)
		return;

	const char* const pszVerb = args.Arg(1);

	if (strcmp(pszVerb, "names") == 0 && args.ArgC() == 4)
	{
		const int nBucket = atoi(args.Arg(2));

		if (nBucket < 0 || nBucket >= SOUNDSCRIPT_BUCKETS)
			return;

		for (string& svName : Parity_DecodeNameList(args.Arg(3), SOUNDSCRIPT_MAX_NAMES_PER_BUCKET))
		{
			if (s_SoundClient.m_ServerNames.size() < SOUNDSCRIPT_MAX_NAMED_BUCKETS * SOUNDSCRIPT_MAX_NAMES_PER_BUCKET)
				s_SoundClient.m_ServerNames.emplace_back(nBucket, std::move(svName));
		}
	}
	else if (strcmp(pszVerb, "done") == 0 && args.ArgC() == 6)
	{
		SoundScript_ClientVerdict(args);
	}
}

void SoundScriptCheck_RegisterClient()
{
	s_SoundClient.m_pMarker = new ConVar(SOUNDSCRIPT_MARKER_CONVAR, "", FCVAR_USERINFO | FCVAR_PERSIST | FCVAR_DONTRECORD,
		"R1Delta sound-script fingerprint sent to servers");
	new ConCommand(SOUNDSCRIPT_COMMAND, SoundScript_Command_f,
		"Server reply in the R1Delta sound-script parity check", FCVAR_SERVER_CAN_EXECUTE);
}

//-----------------------------------------------------------------------------
// Purpose: sets the marker without the engine sending it on its own: it has
//          to arrive in the signon message, with the bucket chunks
//-----------------------------------------------------------------------------
static void SoundScript_SetMarker(const char* const pszValue)
{
	if (strcmp(s_SoundClient.m_pMarker->GetString(), pszValue) == 0)
		return;

	const bool bPreviousNoSend = PData_ClientSetNoSend(true);
	s_SoundClient.m_pMarker->SetValue(pszValue);
	PData_ClientSetNoSend(bPreviousNoSend);
}

void SoundScriptCheck_ClientConnecting()
{
	s_SoundClient.m_bPrepared = false;
	s_SoundClient.m_bAwaitingVerdict = false;
	s_SoundClient.m_ServerNames.clear();

	if (!s_SoundClient.m_pMarker)
		return;

	LocalAliasTable_t table;
	Fingerprint_t local;
	uint32 buckets[SOUNDSCRIPT_BUCKETS];

	if (!SoundScript_ReadLocalTable(table) || !SoundScript_Summarize(table, local, buckets))
	{
		Warning(eDLL_T::CLIENT, "R1Delta sound scripts: cannot read the local alias table; servers cannot check sound parity\n");
		SoundScript_SetMarker("");
		return;
	}

	char szFingerprint[64];
	SoundScript_FormatFingerprint(local, szFingerprint, sizeof(szFingerprint));
	SoundScript_SetMarker(szFingerprint);

	for (int nChunk = 0; nChunk < SOUNDSCRIPT_UPLOAD_CHUNKS; ++nChunk)
	{
		SoundScriptUploadChunk_t& out = s_SoundClient.m_Chunks[nChunk];
		snprintf(out.name, sizeof(out.name), "%s%d", SOUNDSCRIPT_MARKER_CONVAR, nChunk);

		for (int i = 0; i < SOUNDSCRIPT_HASHES_PER_CHUNK; ++i)
			snprintf(out.value + i * 8, sizeof(out.value) - static_cast<size_t>(i) * 8, "%08x", buckets[nChunk * SOUNDSCRIPT_HASHES_PER_CHUNK + i]);
	}

	s_SoundClient.m_bPrepared = true;
}

int SoundScriptCheck_ClientUploadChunks(const bool bMessageCarriesMarker, SoundScriptUploadChunk_t (&out)[SOUNDSCRIPT_UPLOAD_CHUNKS])
{
	if (!bMessageCarriesMarker || !s_SoundClient.m_bPrepared)
		return 0;

	std::copy(std::begin(s_SoundClient.m_Chunks), std::end(s_SoundClient.m_Chunks), std::begin(out));
	s_SoundClient.m_bAwaitingVerdict = true;
	s_SoundClient.m_ServerNames.clear();

	return SOUNDSCRIPT_UPLOAD_CHUNKS;
}

//-----------------------------------------------------------------------------
// Server
//-----------------------------------------------------------------------------
bool SoundScriptUpload_t::Accept(const char* const pszName, const char* const pszValue)
{
	constexpr size_t nPrefixLength = sizeof(SOUNDSCRIPT_MARKER_CONVAR) - 1;

	if (!pszName || strncmp(pszName, SOUNDSCRIPT_MARKER_CONVAR, nPrefixLength) != 0)
		return false;

	const char* const pszSuffix = pszName + nPrefixLength;

	if (!*pszSuffix)
	{
		if (pszValue && *pszValue)
		{
			strncpy_s(m_szFingerprint, pszValue, _TRUNCATE);
			m_bPresent = true;
		}

		return true;
	}

	if (pszSuffix[0] < '0' || pszSuffix[0] >= '0' + SOUNDSCRIPT_UPLOAD_CHUNKS || pszSuffix[1]
		|| !pszValue || strlen(pszValue) != SOUNDSCRIPT_HASHES_PER_CHUNK * 8)
		return true;

	const int nChunk = pszSuffix[0] - '0';
	uint32 parsed[SOUNDSCRIPT_HASHES_PER_CHUNK];

	for (int i = 0; i < SOUNDSCRIPT_HASHES_PER_CHUNK; ++i)
	{
		uint32 nWord = 0;

		for (int nDigit = 0; nDigit < 8; ++nDigit)
		{
			const int nNibble = SoundScript_HexDigit(pszValue[i * 8 + nDigit]);

			if (nNibble < 0)
				return true;

			nWord = (nWord << 4) | static_cast<uint32>(nNibble);
		}

		parsed[i] = nWord;
	}

	memcpy(m_Buckets + nChunk * SOUNDSCRIPT_HASHES_PER_CHUNK, parsed, sizeof(parsed));
	m_nChunkMask |= 1u << nChunk;
	return true;
}

void SoundScriptCheck_ServerCheck(const int nSlot, const SoundScriptUpload_t& upload)
{
	if (!upload.m_bPresent)
		return;

	Fingerprint_t remote;

	if (!SoundScript_ParseFingerprint(upload.m_szFingerprint, remote))
	{
		Warning(eDLL_T::SERVER, "R1Delta sound scripts: client in slot %d sent an unreadable fingerprint \"%s\"\n",
			nSlot, upload.m_szFingerprint);
		return;
	}

	LocalAliasTable_t table;
	Fingerprint_t local;
	uint32 buckets[SOUNDSCRIPT_BUCKETS];

	if (!SoundScript_ReadLocalTable(table) || !SoundScript_Summarize(table, local, buckets))
	{
		Warning(eDLL_T::SERVER, "R1Delta sound scripts: this server's alias table is unreadable; parity check skipped\n");
		return;
	}

	if (SoundScript_SameMapping(local, remote))
		return;

	int slotOfBucket[SOUNDSCRIPT_BUCKETS];
	std::fill(std::begin(slotOfBucket), std::end(slotOfBucket), -1);
	vector<int> named;
	int nDiffering = 0;

	if (upload.HasAllBuckets())
	{
		for (int nBucket = 0; nBucket < SOUNDSCRIPT_BUCKETS; ++nBucket)
		{
			if (buckets[nBucket] == upload.m_Buckets[nBucket])
				continue;

			++nDiffering;

			if (static_cast<int>(named.size()) < SOUNDSCRIPT_MAX_NAMED_BUCKETS)
			{
				slotOfBucket[nBucket] = static_cast<int>(named.size());
				named.push_back(nBucket);
			}
		}
	}

	vector<vector<const char*>> names(named.size());

	for (int i = 0; i < table.m_nCount; ++i)
	{
		const char* const pszName = table.NameAt(i);
		const int nNamedSlot = slotOfBucket[SoundScript_BucketOf(pszName)];

		if (nNamedSlot >= 0 && names[static_cast<size_t>(nNamedSlot)].size() <= SOUNDSCRIPT_MAX_NAMES_PER_BUCKET)
			names[static_cast<size_t>(nNamedSlot)].push_back(pszName);
	}

	string svListed;

	for (size_t i = 0; i < named.size(); ++i)
	{
		if (names[i].size() > SOUNDSCRIPT_MAX_NAMES_PER_BUCKET)
			continue;

		char szPrefix[64];
		snprintf(szPrefix, sizeof(szPrefix), "%s names %d", SOUNDSCRIPT_COMMAND, named[i]);
		Parity_SendEncodedNames(nSlot, szPrefix, names[i]);

		if (!svListed.empty())
			svListed.push_back(',');

		svListed += std::to_string(named[i]);
	}

	const bool bEnforce = Parity_ServerConVarEnabled("delta_soundtable_check");
	char szFingerprint[64];
	SoundScript_FormatFingerprint(local, szFingerprint, sizeof(szFingerprint));

	char szCommand[SOUNDSCRIPT_COMMAND_SIZE];
	snprintf(szCommand, sizeof(szCommand), "%s done %d \"%s\" %d \"%s\"",
		SOUNDSCRIPT_COMMAND, bEnforce ? 1 : 0, szFingerprint, nDiffering, svListed.c_str());
	UTIL_ClientCommand(nSlot, szCommand);

	const string svDetail = remote.m_nSet == local.m_nSet ? string("same aliases in a different order")
		: std::to_string(nDiffering) + " name group(s) differ";

	SoundScriptCheck_PrintLocalFingerprint("R1Delta sound scripts: this server");
	Parity_Report(true, "R1Delta sound scripts: client in slot %d does not match this server (client %d aliases, server %d; %s)%s\n",
		nSlot, remote.m_nAliases, local.m_nAliases, svDetail.c_str(), bEnforce ? "; the client will disconnect" : "");
}

