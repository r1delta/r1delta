//=============================================================================//
//
// Purpose: Client/server sound-script consistency checking.
//
// Sound events carry an alias index, so a client whose alias table differs
// from the server's plays the wrong sounds. The engine compares one CRC from
// svc_ServerInfo and can only say "do not match"; this check names the
// aliases that differ.
//
// 1. Client: at signon it sets the userinfo convar '_r1snd' to its table
//    fingerprint, and the NET_SetConVar writer appends its 256 name bucket
//    hashes as '_r1snd0'..'_r1snd7' to the message that carries it.
// 2. Server: the NET_SetConVar reader collects them; on a different index ->
//    name mapping the server sends the client its names of the differing
//    buckets and a verdict ('r1d_sndscript').
// 3. Client: diffs the buckets, prints both sides and, when the server
//    enforces it ('delta_soundtable_check 1'), disconnects with the names.
//
//=============================================================================//
#ifndef SOUND_SCRIPT_CHECK_H
#define SOUND_SCRIPT_CHECK_H
#include "tier0/platform.h"

constexpr char SOUNDSCRIPT_MARKER_CONVAR[] = "_r1snd";
constexpr char SOUNDSCRIPT_COMMAND[] = "r1d_sndscript";
constexpr int SOUNDSCRIPT_BUCKETS = 256;
constexpr int SOUNDSCRIPT_UPLOAD_CHUNKS = 8;

struct SoundScriptUploadChunk_t
{
	char name[16];
	char value[260];
};

//-----------------------------------------------------------------------------
// Client
//-----------------------------------------------------------------------------
// Creates the marker convar and the server-executable reply command.
void SoundScriptCheck_RegisterClient();
// Before the signon userinfo list is built: publish the fingerprint.
void SoundScriptCheck_ClientConnecting();
// NET_SetConVar writer: when the message carries the marker, returns the
// bucket chunks to append (0 otherwise) and starts awaiting the verdict.
int SoundScriptCheck_ClientUploadChunks(const bool bMessageCarriesMarker, SoundScriptUploadChunk_t (&out)[SOUNDSCRIPT_UPLOAD_CHUNKS]);

//-----------------------------------------------------------------------------
// Server
//-----------------------------------------------------------------------------
// One client's upload, collected while its NET_SetConVar is read.
struct SoundScriptUpload_t
{
	bool m_bPresent = false;
	char m_szFingerprint[64] = {};
	uint32 m_Buckets[SOUNDSCRIPT_BUCKETS] = {};
	uint32 m_nChunkMask = 0;

	// True when the convar belongs to the exchange; such convars are consumed
	// here and never applied as userinfo.
	bool Accept(const char* const pszName, const char* const pszValue);
	bool HasAllBuckets() const { return m_nChunkMask == (1u << SOUNDSCRIPT_UPLOAD_CHUNKS) - 1; }
};

// Compares a client's upload with the local table and, on a mismatch, sends
// that client the server's names of the differing buckets and the verdict.
void SoundScriptCheck_ServerCheck(const int nSlot, const SoundScriptUpload_t& upload);

// The native table's fingerprint "<count>:<engineCrc>:<mapping>:<set>".
// False before the sound scripts are loaded. Miles event hashes do not use
// the native alias-index protocol and are not part of this table.
bool SoundScriptCheck_FormatLocalFingerprint(char* pszOut, size_t nOutSize);

// Prints the local native alias count, CRC and parity fingerprint.
void SoundScriptCheck_PrintLocalFingerprint(const char* pszLabel);


#endif // SOUND_SCRIPT_CHECK_H
