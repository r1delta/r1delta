//=============================================================================//
//
// Purpose: Script sync parity between a client and the server it joins.
//
// Remote functions, server vars, entity vars and registered strings travel as
// registration indices, so a client whose registrations differ calls the
// wrong remote functions and writes the wrong variables. client.dll only
// compares one remote function checksum and answers a mismatch with 'retry',
// which loops forever; that 'retry' is redirected to 'r1drm'.
//
// 1. Both script VMs publish their four ordered name lists
//    (ScriptSyncPublish, called by scripts/vscripts/_r1d_script_sync.nut).
// 2. Server: when an R1Delta client's signon upload arrives (the sound script
//    marker), the server sends it its lists ('r1d_scriptsync begin|names|end').
// 3. Client: once both sides are known it compares them, names what differs
//    and, when the server enforces it ('delta_scriptsync_check 1'),
//    disconnects with the names in the reason. When the client VM's lists
//    complete the pair, this waits for the next host frame, outside the VM.
//
//=============================================================================//
#ifndef SCRIPT_SYNC_PARITY_H
#define SCRIPT_SYNC_PARITY_H

enum ScriptSyncCategory_e
{
	SCRIPTSYNC_REMOTE_FUNCTIONS,
	SCRIPTSYNC_SERVER_VARS,
	SCRIPTSYNC_ENTITY_VARS,
	SCRIPTSYNC_STRINGS,

	SCRIPTSYNC_CATEGORY_COUNT
};

using ScriptSyncText_t = std::array<const char*, SCRIPTSYNC_CATEGORY_COUNT>;

constexpr char SCRIPTSYNC_COMMAND[] = "r1d_scriptsync";
constexpr char SCRIPTSYNC_RETAIL_MISMATCH_COMMAND[] = "r1drm";

// Client: registers r1d_scriptsync, r1drm and the verdict's frame callback.
void ScriptSyncParity_RegisterClient();
// Client: a new signon started (its NET_SetConVar is being written).
void ScriptSyncParity_ClientSignon();
// Server: an R1Delta client's signon upload arrived; send it the lists.
void ScriptSyncParity_ServerPush(const int nSlot);

// Consume the four newline-separated ordered lists from a game VM.
void ScriptSyncParity_PublishServer(const ScriptSyncText_t& text);
void ScriptSyncParity_PublishClient(const ScriptSyncText_t& text);

/* ==== CLIENT REMOTE FUNCTIONS ========================================================================================================================================= */
// The "retry" literal client.dll sends as a client command when the server's
// RemoteFunctionCallsChecksum differs from its own. Its only two references
// are 'lea rdx' instructions in the two checksum readers.
inline CMemory g_pRemoteChecksumRetryCommand;


#endif // SCRIPT_SYNC_PARITY_H
