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

class INetChannel;

// Server-side connect gate called from CBaseClient::Connect before map signon.
// Returns false with 'pszRejectReason' written when required signed addons are missing.
bool FastDL_ServerCheckConnect(INetChannel* pNetChannel, const CUtlVector<NET_SetConVar::cvar_t>* pConVars,
	char* pszRejectReason, int nRejectReasonLength);

// Client-side hook called from CL_Connect_f right before connecting.
// Refreshes 'delta_installed_addons' userinfo and resets loop guards for user connects.
void FastDL_ClientPrepareConnect(void);

// Client-side hook called from COM_ExplainDisconnection when S2C_CONNREJECT arrives.
// Returns true if the reject carried a FastDL directive and a download job was started.
bool FastDL_ClientOnConnReject(const char* pszRejectReason);

#endif // ENGINE_FASTDL_H
