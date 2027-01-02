//=============================================================================//
//
// Purpose: Engine integration for signed-addon automatic download (FastDL).
//          Strictly enforces ECDSA P-256 signature verification; unsigned
//          addons are never accepted.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier0/platform.h"
#include "tier0/callbacks.h"
#include "tier1/convar.h"
#include "tier1/cvar.h"
#include "engine/cmd.h"
#include "engine/host.h"
#include "engine/fastdl.h"
#include "inetchannel.h"
#include "filesystem/addons.h"
#include "filesystem/addonmanager.h"
#include "filesystem/fastdl_crypto.h"
#include "filesystem/fastdl_http.h"
#include "filesystem/fastdl_manifest.h"
#include "game/shared/dynamic_weapons.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

static constexpr int FASTDL_MAX_AUTO_RETRIES_PER_CONNECT = 1;
static constexpr uint64 FASTDL_MIN_MAX_MB = 1;
static constexpr uint64 FASTDL_MAX_MAX_MB = 8192;
static constexpr int FASTDL_PROGRESS_LOG_INTERVAL_MS = 2000;

//-----------------------------------------------------------------------------
// ConVars (registered on both client and server; sv_downloadurl and
// cl_allowdownload already exist in engine.dll and are queried via g_pCVar)
//-----------------------------------------------------------------------------
static ConVar delta_required_addons("delta_required_addons", "", FCVAR_GAMEDLL,
	"Comma-separated signed addon IDs required by this server (id or id:sha256prefix, or 'auto' for enabled FastDL addons)");
static ConVar delta_installed_addons("delta_installed_addons", "", FCVAR_USERINFO | FCVAR_DONTRECORD,
	"Signed FastDL addons installed and enabled on this client (sent at connect)");
static ConVar delta_fastdl_enabled("delta_fastdl_enabled", "1", FCVAR_ARCHIVE,
	"Allow automatic download of signed required addons from servers (0 disables; unsigned addons are always refused)");
static ConVar delta_fastdl_max_mb("delta_fastdl_max_mb", "2048", FCVAR_ARCHIVE,
	"Maximum size in MiB of a single signed FastDL addon archive");
static ConVar delta_fastdl_allow_http("delta_fastdl_allow_http", "1", FCVAR_ARCHIVE,
	"Allow plain HTTP in addition to HTTPS for signed FastDL downloads (ECDSA signatures are always required)");
static ConVar delta_fastdl_dev_pubkey("delta_fastdl_dev_pubkey", "", FCVAR_NONE,
	"Optional dev/test ECDSA P-256 public key (<hex128> or <key_id>:<hex128>); unsigned addons remain strictly refused");

//-----------------------------------------------------------------------------
// Background worker state (mutex-guarded; completed jobs applied on main thread)
//-----------------------------------------------------------------------------
struct FastDlJobState_t
{
	std::mutex m_Mutex;
	std::thread m_Worker;
	std::atomic<bool> m_bRunning{ false };
	std::atomic<bool> m_bCancel{ false };
	std::atomic<bool> m_bFinished{ false };

	bool m_bAutoRetry = false;
	FastDlProgress_t m_Progress;
	std::vector<FastDlInstallResult_t> m_vecResults;
	// What the download dialog shows; only a connect's download fills it.
	FastDlClientStatus_t m_ClientStatus;
};

static FastDlJobState_t s_Job;
static int s_nAutoRetryCount = 0;
static int s_nWeaponRecoveryRetryCount = 0;
static bool s_bIssuingFastDlRetry = false;

//-----------------------------------------------------------------------------
// Purpose: reads an engine convar's string safely
//-----------------------------------------------------------------------------
static std::string FastDL_ReadEngineConVarString(const char* const pszName)
{
	if (!g_pCVar)
		return {};

	const ConVar* const pVar = g_pCVar->FindVar(pszName);
	if (!pVar || !pVar->GetString())
		return {};

	return pVar->GetString();
}

static bool FastDL_IsClientDownloadAllowed()
{
	if (delta_fastdl_enabled.GetInt() == 0)
		return false;

	if (g_pCVar)
	{
		const ConVar* const pAllow = g_pCVar->FindVar("cl_allowdownload");
		if (pAllow && pAllow->GetInt() == 0)
			return false;
	}

	return true;
}

static uint64 FastDL_GetMaxArchiveBytes()
{
	const int64 nMb = std::clamp<int64>(delta_fastdl_max_mb.GetInt(),
		static_cast<int64>(FASTDL_MIN_MAX_MB), static_cast<int64>(FASTDL_MAX_MAX_MB));
	return static_cast<uint64>(nMb) * 1024ull * 1024ull;
}

//-----------------------------------------------------------------------------
// Purpose: scans installed FastDL receipts that are currently enabled in
//          addonlist.txt and publishes them into delta_installed_addons
//-----------------------------------------------------------------------------
static std::vector<FastDlReceipt_t> FastDL_GetEnabledReceipts()
{
	const std::string svAddonsDir = Addons_GetDirectory();
	if (svAddonsDir.empty())
		return {};

	std::vector<FastDlReceipt_t> vecReceipts = FastDL_ScanReceipts(std::filesystem::u8path(svAddonsDir));
	if (vecReceipts.empty())
		return {};

	std::vector<AddonInfo_t> vecAddons;
	if (!Addons_GetList(vecAddons))
		return vecReceipts;

	std::vector<FastDlReceipt_t> vecEnabled;
	for (FastDlReceipt_t& receipt : vecReceipts)
	{
		const bool bEnabled = std::any_of(vecAddons.begin(), vecAddons.end(),
			[&receipt](const AddonInfo_t& info)
			{
				return info.m_bEnabled && _stricmp(info.m_Name.c_str(), receipt.m_svInstalledName.c_str()) == 0;
			});

		if (bEnabled)
			vecEnabled.push_back(std::move(receipt));
	}

	return vecEnabled;
}

static void FastDL_ClientRefreshInstalledConVar()
{
	if (IsDedicated())
		return;

	const std::vector<FastDlReceipt_t> vecEnabled = FastDL_GetEnabledReceipts();
	const std::string svToken = FastDL_FormatInstalledToken(vecEnabled);
	delta_installed_addons.SetValue(svToken.c_str());
}

//-----------------------------------------------------------------------------
// Purpose: finds a connecting client's userinfo convar value
//-----------------------------------------------------------------------------
static const char* FastDL_FindConnectConVar(const CUtlVector<NET_SetConVar::cvar_t>* const pConVars, const char* const pszName)
{
	if (!pConVars)
		return nullptr;

	for (int i = 0; i < pConVars->Count(); ++i)
	{
		const NET_SetConVar::cvar_t& var = (*pConVars)[i];
		if (strncmp(var.name, pszName, sizeof(var.name)) == 0)
			return var.value;
	}

	return nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: builds the server's required signed-addon list
//-----------------------------------------------------------------------------
static std::vector<FastDlRequiredAddon_t> FastDL_GetServerRequiredAddons()
{
	const char* const pszSpec = delta_required_addons.GetString();
	if (!pszSpec || !*pszSpec)
		return {};

	if (_stricmp(pszSpec, "auto") == 0)
	{
		// Cache enabled FastDL receipts by Addons_GetRevision() so player
		// joins never synchronously scan the addons directory on every connect.
		static std::mutex s_AutoCacheMutex;
		static uint64 s_nAutoCachedRevision = UINT64_MAX;
		static std::vector<FastDlRequiredAddon_t> s_vecAutoCached;

		const uint64 nRevision = Addons_GetRevision();
		std::lock_guard<std::mutex> lock(s_AutoCacheMutex);
		if (s_nAutoCachedRevision != nRevision)
		{
			s_vecAutoCached.clear();
			for (const FastDlReceipt_t& r : FastDL_GetEnabledReceipts())
			{
				s_vecAutoCached.push_back({ r.m_svAddonId, r.m_svSha256.substr(0, FASTDL_SHA256_PIN_HEX_LEN) });
			}
			s_nAutoCachedRevision = nRevision;
		}
		return s_vecAutoCached;
	}

	std::vector<FastDlRequiredAddon_t> vecRequired;
	if (!FastDL_ParseRequiredAddonsSpec(pszSpec, vecRequired))
	{
		Warning(eDLL_T::ENGINE, "[FastDL] Invalid delta_required_addons specification: \"%s\"\n", pszSpec);
		return {};
	}

	return vecRequired;
}

//-----------------------------------------------------------------------------
// Purpose: server connect gate (runs inside CBaseClient::Connect before signon)
//-----------------------------------------------------------------------------
bool FastDL_ServerCheckConnect(INetChannel* const pNetChannel, const CUtlVector<NET_SetConVar::cvar_t>* const pConVars,
	char* const pszRejectReason, const int nRejectReasonLength)
{
	const std::vector<FastDlRequiredAddon_t> vecRequired = FastDL_GetServerRequiredAddons();
	if (vecRequired.empty())
		return true;

	// Listen server host joins its own server directly.
	if (!IsDedicated() && pNetChannel)
	{
		const char* const pszAddress = pNetChannel->GetAddress();
		if (pszAddress && (strcmp(pszAddress, "loopback") == 0 || strncmp(pszAddress, "[::1]", 5) == 0))
			return true;
	}

	const char* const pszClientToken = FastDL_FindConnectConVar(pConVars, "delta_installed_addons");
	const std::string_view svToken = pszClientToken ? std::string_view(pszClientToken) : std::string_view{};

	std::vector<FastDlRequiredAddon_t> vecMissing;
	for (const FastDlRequiredAddon_t& req : vecRequired)
	{
		if (!FastDL_ClientHasRequiredAddon(svToken, req))
			vecMissing.push_back(req);
	}

	if (vecMissing.empty())
		return true;

	std::string svDownloadUrl = FastDL_ReadEngineConVarString("sv_downloadurl");
	if (!svDownloadUrl.empty() && !FastDL_IsValidBaseUrl(svDownloadUrl, true))
	{
		Warning(eDLL_T::ENGINE, "[FastDL] Ignoring invalid sv_downloadurl \"%s\"\n", svDownloadUrl.c_str());
		svDownloadUrl.clear();
	}

	const std::string svReject = FastDL_FormatRejectReason(svDownloadUrl, vecMissing,
		nRejectReasonLength > 0 ? static_cast<size_t>(nRejectReasonLength) : 256u);
	snprintf(pszRejectReason, static_cast<size_t>(nRejectReasonLength), "%s", svReject.c_str());

	Msg(eDLL_T::ENGINE, "[FastDL] Client missing %zu required signed addon(s); sent FastDL reject directive.\n",
		vecMissing.size());
	return false;
}

//-----------------------------------------------------------------------------
// Purpose: starts a background download job for a list of signed addons
//-----------------------------------------------------------------------------
static bool FastDL_StartDownloadJob(const std::string& svBaseUrl,
	const std::vector<FastDlRequiredAddon_t>& vecAddons, const bool bAutoRetry)
{
	if (IsDedicated())
		return false;

	if (s_Job.m_bRunning.load(std::memory_order_acquire))
	{
		Warning(eDLL_T::FS, "[FastDL] A signed-addon download is already in progress.\n");
		return false;
	}

	if (s_Job.m_Worker.joinable())
		s_Job.m_Worker.join();

	const std::string svAddonsDir = Addons_GetDirectory();
	if (svAddonsDir.empty())
	{
		Warning(eDLL_T::FS, "[FastDL] Cannot download addons before the filesystem search paths are initialized.\n");
		return false;
	}

	const std::vector<FastDlTrustedKey_t> vecKeys = FastDL_GetTrustedKeys(delta_fastdl_dev_pubkey.GetString());
	const bool bAllowHttp = delta_fastdl_allow_http.GetInt() != 0;
	const uint64 nMaxBytes = FastDL_GetMaxArchiveBytes();

	s_Job.m_bCancel.store(false, std::memory_order_release);
	s_Job.m_bFinished.store(false, std::memory_order_release);
	s_Job.m_bRunning.store(true, std::memory_order_release);

	{
		std::lock_guard<std::mutex> lock(s_Job.m_Mutex);
		s_Job.m_bAutoRetry = bAutoRetry;
		s_Job.m_Progress = FastDlProgress_t{};
		s_Job.m_vecResults.clear();
		s_Job.m_ClientStatus = FastDlClientStatus_t{};

		// A console fetch reports in the console; a connect's download shows
		// the player what holds the connect up.
		if (bAutoRetry)
		{
			s_Job.m_ClientStatus.m_Phase = FastDlClientPhase_t::DOWNLOADING;

			for (const FastDlRequiredAddon_t& req : vecAddons)
				s_Job.m_ClientStatus.m_vecAddons.push_back({ req.m_svAddonId, {}, 0, 0 });
		}
	}

	Msg(eDLL_T::FS, "[FastDL] Starting signed-addon download of %zu addon(s) from %s\n",
		vecAddons.size(), svBaseUrl.c_str());

	s_Job.m_Worker = std::thread([svBaseUrl, vecAddons, svAddonsDir, vecKeys, bAllowHttp, nMaxBytes]()
	{
		std::vector<FastDlInstallResult_t> vecResults;
		vecResults.reserve(vecAddons.size());

		auto lastLog = std::chrono::steady_clock::now() - std::chrono::milliseconds(FASTDL_PROGRESS_LOG_INTERVAL_MS);
		int nLastPct = -1;

		FastDlDownloadOptions_t opts;
		opts.m_bAllowHttp = bAllowHttp;
		opts.m_nMaxArchiveBytes = nMaxBytes;
		opts.m_pCancel = &s_Job.m_bCancel;
		opts.m_ProgressCallback = [&lastLog, &nLastPct](const FastDlProgress_t& prog)
		{
			{
				std::lock_guard<std::mutex> lock(s_Job.m_Mutex);
				s_Job.m_Progress = prog;

				for (FastDlClientAddonStatus_t& addon : s_Job.m_ClientStatus.m_vecAddons)
				{
					if (addon.m_svAddonId != prog.m_svAddonId)
						continue;

					addon.m_svStage = prog.m_svStage;
					addon.m_nBytesDone = prog.m_nBytesDownloaded;
					addon.m_nTotalBytes = prog.m_nTotalBytes;

					if (!prog.m_svTitle.empty())
						addon.m_svTitle = prog.m_svTitle;
				}
			}

			if (prog.m_svStage == "downloading" && prog.m_nTotalBytes > 0)
			{
				const int nPct = static_cast<int>((prog.m_nBytesDownloaded * 100ull) / prog.m_nTotalBytes);
				const auto now = std::chrono::steady_clock::now();
				const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastLog).count();
				if (elapsed >= FASTDL_PROGRESS_LOG_INTERVAL_MS || (nPct >= nLastPct + 25) || nPct == 100)
				{
					lastLog = now;
					nLastPct = nPct;
					Msg(eDLL_T::FS, "[FastDL] Downloading '%s': %.1f / %.1f MiB (%d%%)\n",
						prog.m_svAddonId.c_str(),
						static_cast<double>(prog.m_nBytesDownloaded) / (1024.0 * 1024.0),
						static_cast<double>(prog.m_nTotalBytes) / (1024.0 * 1024.0),
						nPct);
				}
			}
		};

		const std::filesystem::path addonsPath = std::filesystem::u8path(svAddonsDir);

		for (const FastDlRequiredAddon_t& req : vecAddons)
		{
			if (s_Job.m_bCancel.load(std::memory_order_acquire))
				break;

			nLastPct = -1;
			FastDlInstallResult_t res = FastDL_FetchAndInstallSignedAddon(
				svBaseUrl, req.m_svAddonId, req.m_svSha256Prefix, addonsPath, vecKeys, opts);

			if (res.m_bSuccess)
			{
				Msg(eDLL_T::FS, "[FastDL] Verified signed addon '%s' v%s (%s)\n",
					res.m_svAddonId.c_str(), res.m_svVersion.c_str(),
					res.m_bAlreadyUpToDate ? "already up to date" : "installed");
			}
			else
			{
				Warning(eDLL_T::FS, "[FastDL] Refused/failed addon '%s': %s\n",
					res.m_svAddonId.c_str(), res.m_svError.c_str());
			}

			const bool bOk = res.m_bSuccess;

			if (!bOk)
			{
				std::lock_guard<std::mutex> lock(s_Job.m_Mutex);
				s_Job.m_ClientStatus.m_svFailedAddonId = res.m_svAddonId.empty() ? req.m_svAddonId : res.m_svAddonId;
				s_Job.m_ClientStatus.m_svError = res.m_svError;
			}

			vecResults.push_back(std::move(res));
			if (!bOk)
				break;
		}

		{
			std::lock_guard<std::mutex> lock(s_Job.m_Mutex);
			s_Job.m_vecResults = std::move(vecResults);
		}

		s_Job.m_bFinished.store(true, std::memory_order_release);
		s_Job.m_bRunning.store(false, std::memory_order_release);
	});

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: client connect preparation (called from CL_Connect_f)
//-----------------------------------------------------------------------------
void FastDL_ClientPrepareConnect(void)
{
	if (IsDedicated())
		return;

	FastDL_ClientRefreshInstalledConVar();

	if (s_bIssuingFastDlRetry)
	{
		s_bIssuingFastDlRetry = false;
	}
	else
	{
		// User-initiated connect resets both auto-retry guards independently.
		s_nAutoRetryCount = 0;
		s_nWeaponRecoveryRetryCount = 0;
	}
}

//-----------------------------------------------------------------------------
// Purpose: "A, B" of the addon IDs of a required-addon list
//-----------------------------------------------------------------------------
static std::string FastDL_JoinAddonIds(const std::vector<FastDlRequiredAddon_t>& vecAddons)
{
	std::string svIds;

	for (const FastDlRequiredAddon_t& req : vecAddons)
	{
		if (!svIds.empty())
			svIds += ", ";

		svIds += req.m_svAddonId;
	}

	return svIds;
}

//-----------------------------------------------------------------------------
// Purpose: the addons of the reason a server without sv_downloadurl sends
//          (FastDL_FormatRejectReason): "Missing required addons: <spec> (...)",
//          after the engine's "Connection rejected: "
//-----------------------------------------------------------------------------
static bool FastDL_ParseNoUrlReject(std::string_view svReason, std::vector<FastDlRequiredAddon_t>& vecAddons)
{
	constexpr std::string_view svPrefix = "Missing required addons: ";
	constexpr std::string_view svSuffix = " (server has no sv_downloadurl configured).";

	// The engine ends the reason with a line break.
	while (!svReason.empty() && (svReason.back() == '\n' || svReason.back() == '\r' || svReason.back() == ' '))
		svReason.remove_suffix(1);

	const size_t nStart = svReason.find(svPrefix);
	if (nStart == std::string_view::npos || !svReason.ends_with(svSuffix))
		return false;

	const size_t nSpecStart = nStart + svPrefix.size();
	if (nSpecStart > svReason.size() - svSuffix.size())
		return false;

	const std::string_view svSpec = svReason.substr(nSpecStart, svReason.size() - svSuffix.size() - nSpecStart);
	return FastDL_ParseRequiredAddonsSpec(svSpec, vecAddons) && !vecAddons.empty();
}

//-----------------------------------------------------------------------------
// Purpose: handles S2C_CONNREJECT directives on the client
//-----------------------------------------------------------------------------
bool FastDL_ClientOnConnReject(const char* const pszRejectReason, bool& bDownloading, std::string& svExplanation)
{
	bDownloading = false;
	svExplanation.clear();

	if (IsDedicated() || !pszRejectReason || !*pszRejectReason)
		return false;

	const bool bAllowHttp = delta_fastdl_allow_http.GetInt() != 0;
	FastDlRejectDirective_t directive;

	if (!FastDL_ParseRejectReason(pszRejectReason, bAllowHttp, directive))
	{
		std::vector<FastDlRequiredAddon_t> vecAddons;
		if (!FastDL_ParseNoUrlReject(pszRejectReason, vecAddons))
		{
			// Weapon roster mismatch: disable only the mods whose manifest
			// blocks this server, keep the compatible ones, then retry once.
			// Uses its own retry budget so a prior FastDL download retry does
			// not block weapon roster recovery during the same connect flow.
			bool bAdjusted = false;
			if (DynamicWeapons_ClientRecoverFromReject(pszRejectReason, bAdjusted, svExplanation))
			{
				if (s_nWeaponRecoveryRetryCount >= FASTDL_MAX_AUTO_RETRIES_PER_CONNECT)
				{
					Warning(eDLL_T::FS, "[FastDL] Server still reports a weapon roster mismatch after disabling incompatible mods; stopping to prevent a reconnect loop.\n");
					svExplanation += " The server still reports a weapon roster mismatch; join again after checking your mods.";
					return true;
				}

				++s_nWeaponRecoveryRetryCount;
				s_bIssuingFastDlRetry = true;
				Cbuf_AddDeferredText(ECommandTarget_t::CBUF_FIRST_PLAYER, "retry\n");
				return true;
			}

			return false;
		}

		svExplanation = "This server requires mods you do not have: " + FastDL_JoinAddonIds(vecAddons)
			+ ". The server offers no download address (sv_downloadurl), so they cannot be downloaded automatically. Install them, then join again.";
		return true;
	}

	const std::string svIds = FastDL_JoinAddonIds(directive.m_vecAddons);

	if (!FastDL_IsClientDownloadAllowed())
	{
		Warning(eDLL_T::FS, "[FastDL] Server requires signed addon(s), but FastDL is disabled (delta_fastdl_enabled / cl_allowdownload = 0).\n");
		svExplanation = "This server requires mods you do not have: " + svIds
			+ ". Automatic mod download is turned off (delta_fastdl_enabled or cl_allowdownload is 0). Turn it on, or install the mods, then join again.";
		return true;
	}

	if (s_nAutoRetryCount >= FASTDL_MAX_AUTO_RETRIES_PER_CONNECT)
	{
		Warning(eDLL_T::FS, "[FastDL] Server still reports missing required addons after automatic download; stopping to prevent a reconnect loop.\n");
		svExplanation = "This server still reports missing mods after they were downloaded: " + svIds
			+ ". The server may run another version of them. Join again to download them once more.";
		return true;
	}

	if (s_Job.m_bRunning.load(std::memory_order_acquire))
	{
		svExplanation = "This server requires mods you do not have: " + svIds
			+ ". Another mod download is still running; wait for it to end, then join again.";
		return true;
	}

	++s_nAutoRetryCount;

	if (!FastDL_StartDownloadJob(directive.m_svBaseUrl, directive.m_vecAddons, true))
	{
		svExplanation = "This server requires mods you do not have: " + svIds
			+ ". Their download could not start (see the console).";
		return true;
	}

	bDownloading = true;
	return true;
}

FastDlClientStatus_t FastDL_GetClientStatus()
{
	std::lock_guard<std::mutex> lock(s_Job.m_Mutex);
	return s_Job.m_ClientStatus;
}

void FastDL_ClientCloseDialog()
{
	FastDlClientPhase_t phase;
	{
		std::lock_guard<std::mutex> lock(s_Job.m_Mutex);
		phase = s_Job.m_ClientStatus.m_Phase;
		s_Job.m_ClientStatus = FastDlClientStatus_t{};
	}

	// The worker stops at its next check; its result then changes nothing.
	if (phase == FastDlClientPhase_t::DOWNLOADING && s_Job.m_bRunning.load(std::memory_order_acquire))
	{
		s_Job.m_bCancel.store(true, std::memory_order_release);
		Msg(eDLL_T::FS, "[FastDL] Download cancelled by the player.\n");
	}
}

//-----------------------------------------------------------------------------
// Purpose: updates client dialog status for main-thread post-download failures
//-----------------------------------------------------------------------------
static void FastDL_SetClientFailure(const std::string& svFailedAddonId, const std::string& svError)
{
	std::lock_guard<std::mutex> lock(s_Job.m_Mutex);
	if (s_Job.m_ClientStatus.m_Phase == FastDlClientPhase_t::DOWNLOADING)
	{
		s_Job.m_ClientStatus.m_Phase = FastDlClientPhase_t::FAILED;
		s_Job.m_ClientStatus.m_svFailedAddonId = svFailedAddonId;
		s_Job.m_ClientStatus.m_svError = svError;
	}
}

static void FastDL_ClearClientStatus()
{
	std::lock_guard<std::mutex> lock(s_Job.m_Mutex);
	if (s_Job.m_ClientStatus.m_Phase == FastDlClientPhase_t::DOWNLOADING)
		s_Job.m_ClientStatus = FastDlClientStatus_t{};
}

//-----------------------------------------------------------------------------
// Purpose: main-thread completion handler: enables, mounts, and retries connect
//-----------------------------------------------------------------------------
static void FastDL_OnHostFrame(double /*flRealTime*/)
{
	if (IsDedicated() || !s_Job.m_bFinished.exchange(false, std::memory_order_acq_rel))
		return;

	if (s_Job.m_Worker.joinable())
		s_Job.m_Worker.join();

	std::vector<FastDlInstallResult_t> vecResults;
	bool bAutoRetry = false;
	const bool bCancelled = s_Job.m_bCancel.load(std::memory_order_acquire);
	{
		std::lock_guard<std::mutex> lock(s_Job.m_Mutex);
		vecResults = std::move(s_Job.m_vecResults);
		bAutoRetry = s_Job.m_bAutoRetry;
	}

	if (bCancelled)
	{
		FastDL_ClearClientStatus();
		FastDL_ClientRefreshInstalledConVar();
		return;
	}

	if (vecResults.empty())
	{
		FastDL_ClearClientStatus();
		return;
	}

	bool bAllOk = true;
	for (const FastDlInstallResult_t& res : vecResults)
	{
		if (!res.m_bSuccess)
		{
			bAllOk = false;
			break;
		}
	}

	if (!bAllOk)
	{
		{
			std::lock_guard<std::mutex> lock(s_Job.m_Mutex);
			if (s_Job.m_ClientStatus.m_Phase == FastDlClientPhase_t::DOWNLOADING)
				s_Job.m_ClientStatus.m_Phase = FastDlClientPhase_t::FAILED;
		}

		Warning(eDLL_T::FS, "[FastDL] Signed-addon download did not complete; not reconnecting.\n");
		return;
	}

	for (const FastDlInstallResult_t& res : vecResults)
	{
		if (!res.m_svInstalledName.empty() && !Addons_SetEnabled(res.m_svInstalledName.c_str(), true))
		{
			const std::string svFailedId = res.m_svAddonId.empty() ? res.m_svInstalledName : res.m_svAddonId;
			const std::string svErr = "failed to enable downloaded addon '" + res.m_svInstalledName + "'";
			FastDL_SetClientFailure(svFailedId, svErr);
			Warning(eDLL_T::FS, "[FastDL] %s; not reconnecting.\n", svErr.c_str());
			FastDL_ClientRefreshInstalledConVar();
			return;
		}
	}

	if (!Addons_Apply())
	{
		std::string svFailedId;
		for (const FastDlInstallResult_t& res : vecResults)
		{
			if (!res.m_svAddonId.empty())
			{
				svFailedId = res.m_svAddonId;
				break;
			}
			if (!res.m_svInstalledName.empty())
			{
				svFailedId = res.m_svInstalledName;
				break;
			}
		}

		const std::string svErr = "failed to mount downloaded addon(s)";
		FastDL_SetClientFailure(svFailedId, svErr);
		Warning(eDLL_T::FS, "[FastDL] %s; not reconnecting.\n", svErr.c_str());
		FastDL_ClientRefreshInstalledConVar();
		return;
	}

	FastDL_ClearClientStatus();
	FastDL_ClientRefreshInstalledConVar();
	DynamicWeapons_PublishRosterToken();
	Addons_RequestScriptReload();

	if (bAutoRetry)
	{
		Msg(eDLL_T::FS, "[FastDL] All required signed addons installed and mounted; reconnecting to server...\n");
		s_bIssuingFastDlRetry = true;
		Cbuf_AddDeferredText(ECommandTarget_t::CBUF_FIRST_PLAYER, "retry\n");
	}
	else
	{
		Msg(eDLL_T::FS, "[FastDL] Signed addon(s) installed and mounted.\n");
	}
}

static void FastDL_OnHostShutdown()
{
	s_Job.m_bCancel.store(true, std::memory_order_release);
	if (s_Job.m_Worker.joinable())
		s_Job.m_Worker.join();
	s_Job.m_bFinished.store(false, std::memory_order_release);
	s_Job.m_bRunning.store(false, std::memory_order_release);

	std::lock_guard<std::mutex> lock(s_Job.m_Mutex);
	s_Job.m_vecResults.clear();
	s_Job.m_bAutoRetry = false;
	s_bIssuingFastDlRetry = false;
	s_nAutoRetryCount = 0;
	s_nWeaponRecoveryRetryCount = 0;
}

//-----------------------------------------------------------------------------
// Console commands
//-----------------------------------------------------------------------------
static void FastDL_Status_f(const CCommand& /*args*/)
{
	const std::vector<FastDlTrustedKey_t> vecKeys = FastDL_GetTrustedKeys(delta_fastdl_dev_pubkey.GetString());
	const std::vector<FastDlReceipt_t> vecEnabled = FastDL_GetEnabledReceipts();

	Msg(eDLL_T::FS, "[FastDL] enabled=%d allow_http=%d max_mb=%d trusted_keys=%zu signed_addons_enabled=%zu active_download=%d\n",
		FastDL_IsClientDownloadAllowed() ? 1 : 0,
		delta_fastdl_allow_http.GetInt() != 0 ? 1 : 0,
		delta_fastdl_max_mb.GetInt(),
		vecKeys.size(),
		vecEnabled.size(),
		s_Job.m_bRunning.load(std::memory_order_acquire) ? 1 : 0);

	for (const FastDlTrustedKey_t& key : vecKeys)
	{
		Msg(eDLL_T::FS, "  trusted key: %s (%s...)\n",
			key.m_svKeyId.c_str(),
			FastDL_HexEncode(key.m_PubKey.data(), 8).c_str());
	}

	for (const FastDlReceipt_t& r : vecEnabled)
	{
		Msg(eDLL_T::FS, "  installed: %s v%s (%s, key=%s, sha256=%.16s...)\n",
			r.m_svAddonId.c_str(), r.m_svVersion.c_str(), r.m_svFormat.c_str(),
			r.m_svKeyId.c_str(), r.m_svSha256.c_str());
	}

	if (s_Job.m_bRunning.load(std::memory_order_acquire))
	{
		std::lock_guard<std::mutex> lock(s_Job.m_Mutex);
		Msg(eDLL_T::FS, "  in progress: %s stage=%s bytes=%llu/%llu\n",
			s_Job.m_Progress.m_svAddonId.c_str(),
			s_Job.m_Progress.m_svStage.c_str(),
			static_cast<unsigned long long>(s_Job.m_Progress.m_nBytesDownloaded),
			static_cast<unsigned long long>(s_Job.m_Progress.m_nTotalBytes));
	}
}

static void FastDL_Cancel_f(const CCommand& /*args*/)
{
	if (!s_Job.m_bRunning.load(std::memory_order_acquire))
	{
		Msg(eDLL_T::FS, "[FastDL] No download in progress.\n");
		return;
	}

	s_Job.m_bCancel.store(true, std::memory_order_release);
	Msg(eDLL_T::FS, "[FastDL] Cancelling active download...\n");
}

static void FastDL_Fetch_f(const CCommand& args)
{
	if (IsDedicated())
	{
		Msg(eDLL_T::FS, "[FastDL] delta_fastdl_fetch is a client command.\n");
		return;
	}

	if (args.ArgC() < 3)
	{
		Msg(eDLL_T::FS, "usage: delta_fastdl_fetch <base_url> <addon_id>\n");
		return;
	}

	const char* const pszBaseUrl = args.Arg(1);
	const char* const pszAddonId = args.Arg(2);
	const bool bAllowHttp = delta_fastdl_allow_http.GetInt() != 0;

	if (!FastDL_IsValidBaseUrl(pszBaseUrl, bAllowHttp))
	{
		Warning(eDLL_T::FS, "[FastDL] Invalid or disallowed base URL: %s\n", pszBaseUrl);
		return;
	}

	if (!FastDL_IsValidAddonId(pszAddonId))
	{
		Warning(eDLL_T::FS, "[FastDL] Invalid addon_id: %s\n", pszAddonId);
		return;
	}

	FastDL_StartDownloadJob(pszBaseUrl, { { pszAddonId, {} } }, false);
}

static ConCommand delta_fastdl_status("delta_fastdl_status", &FastDL_Status_f,
	"Show signed-addon FastDL status, trusted keys, installed addons, and active progress", FCVAR_NONE);
static ConCommand delta_fastdl_cancel("delta_fastdl_cancel", &FastDL_Cancel_f,
	"Cancel an in-progress signed-addon FastDL download", FCVAR_NONE);
static ConCommand delta_fastdl_fetch("delta_fastdl_fetch", &FastDL_Fetch_f,
	"Download, verify, and mount a signed addon from a FastDL base URL: delta_fastdl_fetch <base_url> <addon_id>", FCVAR_NONE);

ON_DLL_LOAD_CLIENT("engine.dll", VFastDLCallbacks, [](CModule&)
{
	Host_AddFrameCallback(&FastDL_OnHostFrame);
	Host_AddShutdownCallback(&FastDL_OnHostShutdown);
});

ON_DLL_UNLOAD_CLIENT("engine.dll", VFastDLCleanup, [](CModule&)
{
	// Explicit SDK shutdown can precede the native Host_Shutdown callback.
	FastDL_OnHostShutdown();
});
