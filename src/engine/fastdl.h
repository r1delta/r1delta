//=============================================================================//
//
// Purpose: Engine integration for signed-addon FastDL:
//          - Server connect gate (CBaseClient::Connect): checks required
//            signed addons against client's 'delta_installed_addons' userinfo
//            and emits a structured S2C_CONNREJECT directive if missing.
//          - Client connect prep: publishes enabled signed addons in userinfo.
//          - Client reject handler: downloads, verifies ECDSA P-256 signature
//            and SHA-256, safely extracts, mounts, and retries connect.
//
//=============================================================================//
#ifndef ENGINE_FASTDL_H
#define ENGINE_FASTDL_H

#include "common/netmessages.h"
#include "tier1/utlvector.h"

#include <string>
#include <vector>

class INetChannel;

// Server-side connect gate called from CBaseClient::Connect before map signon.
// Returns false with 'pszRejectReason' written when required signed addons are missing.
bool FastDL_ServerCheckConnect(INetChannel* pNetChannel, const CUtlVector<NET_SetConVar::cvar_t>* pConVars,
	char* pszRejectReason, int nRejectReasonLength);

// Client-side hook called from CL_Connect_f right before connecting.
// Refreshes 'delta_installed_addons' userinfo and resets loop guards for user connects.
void FastDL_ClientPrepareConnect(void);

// Client-side hook called from COM_ExplainDisconnection when S2C_CONNREJECT arrives.
// Returns true when the reason is the server's report of missing signed addons.
// Then either a download started for the connect ('bDownloading'; the download
// dialog takes the place of the disconnect message) or 'svExplanation' tells
// the player in words which mods the server requires and why they are not
// downloaded.
bool FastDL_ClientOnConnReject(const char* pszRejectReason, bool& bDownloading, std::string& svExplanation);

// The download a connect reject started, as its dialog shows it. Main thread.
enum class FastDlClientPhase_t
{
	IDLE,        // nothing to show
	DOWNLOADING, // download, verification or installation in progress
	FAILED,      // stopped with an error the player has not acknowledged
};

struct FastDlClientAddonStatus_t
{
	std::string m_svAddonId;
	std::string m_svStage; // "" (waiting), "manifest", "downloading", "verifying", "extracting", "done"
	uint64 m_nBytesDone = 0;
	uint64 m_nTotalBytes = 0; // 0 until the addon's manifest is read
	std::string m_svTitle; // the manifest's display title once read; may stay empty
};

struct FastDlClientStatus_t
{
	FastDlClientPhase_t m_Phase = FastDlClientPhase_t::IDLE;
	std::vector<FastDlClientAddonStatus_t> m_vecAddons;
	std::string m_svFailedAddonId;
	std::string m_svError;
};

FastDlClientStatus_t FastDL_GetClientStatus();

// The player cancelled the download (what delta_fastdl_cancel does) or
// acknowledged its failure; the dialog's state returns to IDLE.
void FastDL_ClientCloseDialog();

#endif // ENGINE_FASTDL_H
