//=============================================================================//
//
// Purpose: Custom Titan insignias: a player picks an image from
//          <game>/r1/insignias, and every R1Delta client in the match draws it
//          on that player's Titans in place of the stock insignia the loadout
//          names. game/shared/titan_insignia_wire.h describes the exchange;
//          game/client/titan_insignia_render.h draws. Addresses and the
//          design are recorded in docs/re/titan_insignias.md.
//
//=============================================================================//
#ifndef TITAN_INSIGNIA_H
#define TITAN_INSIGNIA_H

#include <string>
#include <vector>

//-----------------------------------------------------------------------------
// Client (titan_insignia.cpp)
//-----------------------------------------------------------------------------
// Before a userinfo list for the connect packet or the signon message is
// built: encodes the selected image again and publishes the userinfo marker.
void TitanInsignia_ClientConnecting();

// NET_SetConVar writer: appends to 'chunks' the packed insignia when the
// outgoing message carries the marker. 'pszMarkerValue' is the value of the
// message's marker entry, null when it has none; 'bSignon' is true for the
// client's signon message, which restarts the server's assignments.
void TitanInsignia_ClientUploadChunks(const char* pszMarkerValue, const bool bSignon, std::vector<std::string>& chunks);

//-----------------------------------------------------------------------------
// Server (titan_insignia_server.cpp)
//-----------------------------------------------------------------------------
// One client's insignia upload, collected while reading its NET_SetConVar.
struct TitanInsigniaUpload_t
{
	bool m_bMarkerPresent = false;
	std::string m_svMarker;
	std::string m_svPacked;
	bool m_bOversized = false;

	// True when the convar belongs to the insignia exchange; such convars are
	// consumed here and never applied as userinfo.
	bool Accept(const char* pszName, const char* pszValue);
};

// The NET_SetConVar reader received 'upload' from 'nSlot'; 'bSignon' marks
// the client's signon message.
void TitanInsignia_ServerReceive(const int nSlot, const TitanInsigniaUpload_t& upload, const bool bSignon);

// Host frame callback; about four times a second: forgets players who left,
// applies waiting changes and sends queued commands.
void TitanInsignia_ServerFrame(double flRealTime);

// UI-independent selection service; the VM marshaling lives in the UI owner.
struct TitanInsigniaFile_t
{
	std::string file;
	std::string image;
	std::string error;
};

std::vector<TitanInsigniaFile_t> TitanInsignia_GetFiles();
TitanInsigniaFile_t TitanInsignia_GetSelection();
bool TitanInsignia_SetSelection(const char* pszName, std::string& error);
bool TitanInsignia_OpenFolder();

#endif // TITAN_INSIGNIA_H
