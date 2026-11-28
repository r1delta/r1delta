//=============================================================================//
//
// Purpose: DLC map ownership (docs/re/dlc.md; groups: dlc_ownership_logic.h).
//
// Each machine works out which groups it owns from the files on disk and
// publishes that in the userinfo convars dlc1_enabled..dlc5_enabled (never
// trusting a stale saved value: it is recomputed at startup and before every
// connect). A server enforces it twice: a joining client that lacks the group
// of the current map is refused, and a map change kicks everybody who lacks the
// new map's group. A client refuses to load a map whose group it does not own,
// instead of reading a missing pack. The server's rotation (serverDLCMapGroups,
// read by the lobby scripts through ServerHasDLCMapGroupEnabled) only contains
// a group when the host owns it and every connected player does, or the host
// set dlcN_override.
//
//=============================================================================//
#ifndef DLC_OWNERSHIP_H
#define DLC_OWNERSHIP_H

#include "tier0/platform.h"
#include <string>
#include "common/netmessages.h"

// Recomputes this machine's ownership from disk and writes dlc1..5_enabled.
// A few dozen file probes.
void Dlc_RefreshLocalPresence(const char* pszWhy);
uint32 Dlc_LocalMask();

// 0 for a map that needs no DLC, otherwise the group 1-5.
int Dlc_GroupForMap(const char* pszMap);

// This machine is about to load 'pszMap' (local game, or the map a server
// announced). False, with the text to show, when it does not own the map's
// group or lacks files of the map.
bool Dlc_LocalMayLoadMap(const char* pszMap, std::string& svReason);

// Host_NewGame: false (after logging and explaining) when this machine must not
// start the local game on 'pszMap'.
bool Dlc_CheckLocalMapLoad(const char* pszMap);

// The ownership mask in a connect packet's userinfo list.
uint32 Dlc_MaskFromConnectConVars(const CUtlVector<NET_SetConVar::cvar_t>* pConVars);

// Server: a connecting client with this ownership mask is refused (false, with
// the text written to 'pszReject') when it lacks the current map's group.
bool Dlc_CheckConnect(const uint32 nClientMask, char* pszReject, const int nRejectLength);

// Server: a map is about to start; kicks the connected clients that lack its
// group (only when this host can serve the map) and republishes the rotation.
void Dlc_OnServerMapStart(const char* pszMap);

// Server: the groups that may enter rotation right now; also written to
// serverDLCMapGroups.
uint32 Dlc_RotationMask();

// Once per host frame: republishes serverDLCMapGroups when a player joined or
// left or a dlcN_override changed since the last look (rate limited).
void Dlc_ServerFrame();

// Runs once after the engine's Host_Init: finds the stock convars and
// publishes this machine's ownership.
void Dlc_OnHostInit();

#endif // DLC_OWNERSHIP_H
