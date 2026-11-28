//=============================================================================//
//
// Purpose: Client side of custom Titan insignias: the selection, the images
//          of r1/insignias, the userinfo marker and upload, the server's
//          commands and the UI script natives (see titan_insignia.h).
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/host.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "game/client/titan_insignia_render.h"
#include "game/shared/persistentdata.h"
#include "game/shared/persistentdata_client.h"
#include "game/shared/titan_insignia.h"
#include "game/shared/titan_insignia_image.h"
#include "game/shared/titan_insignia_wire.h"

#include <bcrypt.h>

#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <filesystem>
#include <fstream>
#include <map>
#include <string_view>
#include <unordered_map>

namespace Wire = TitanInsignia::Wire;

constexpr char TITAN_INSIGNIA_FOLDER_ROOT[] = "r1";
constexpr char TITAN_INSIGNIA_FOLDER_NAME[] = "insignias";
constexpr size_t TITAN_INSIGNIA_MAX_FILE_NAME_LENGTH = 128;
constexpr std::string_view TITAN_INSIGNIA_FORBIDDEN_NAME_CHARS = "/\\:*?\"<>|";
constexpr std::string_view TITAN_INSIGNIA_EXTENSIONS[] = { "png", "jpg", "jpeg", "tga", "bmp", "gif", "psd" };
// Partly received insignias a server can make a client hold at once.
constexpr size_t TITAN_INSIGNIA_MAX_INCOMING = 64;
constexpr int TITAN_INSIGNIA_WARNING_BUDGET = 32;

static ConVar delta_titan_insignia("delta_titan_insignia", "", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Image file in r1/insignias drawn on your Titans in place of the loadout's insignia (empty: none)");
static ConVar delta_titan_insignias_show("delta_titan_insignias_show", "1", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Draw other players' custom Titan insignias (0: only your own)");

namespace {

//-----------------------------------------------------------------------------
// Purpose: a warning with a budget, so a server cannot flood the log
//-----------------------------------------------------------------------------
void ReportWarning(int& nBudget, const char* const pszFormat, ...)
{
	if (nBudget <= 0)
		return;

	--nBudget;

	char szText[512];
	va_list args;
	va_start(args, pszFormat);
	_vsnprintf_s(szText, sizeof(szText), _TRUNCATE, pszFormat, args);
	va_end(args);

	Warning(eDLL_T::CLIENT, "%s", szText);
}

std::filesystem::path Folder()
{
	std::error_code error;
	return std::filesystem::current_path(error) / TITAN_INSIGNIA_FOLDER_ROOT / TITAN_INSIGNIA_FOLDER_NAME;
}

std::filesystem::path PathFromUtf8(const std::string_view svText)
{
	return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(svText.data()), svText.size()));
}

std::string Utf8FromPath(const std::filesystem::path& path)
{
	const std::u8string svText = path.u8string();
	return std::string(reinterpret_cast<const char*>(svText.data()), svText.size());
}

bool IsSupportedFileName(const std::string_view svName)
{
	if (svName.empty() || svName.size() > TITAN_INSIGNIA_MAX_FILE_NAME_LENGTH || svName.front() == '.'
		|| svName.find_first_of(TITAN_INSIGNIA_FORBIDDEN_NAME_CHARS) != std::string_view::npos)
	{
		return false;
	}

	const size_t nDot = svName.rfind('.');

	if (nDot == std::string_view::npos)
		return false;

	std::string svExtension(svName.substr(nDot + 1));
	std::transform(svExtension.begin(), svExtension.end(), svExtension.begin(),
		[](const unsigned char c) { return static_cast<char>(std::tolower(c)); });

	return std::find(std::begin(TITAN_INSIGNIA_EXTENSIONS), std::end(TITAN_INSIGNIA_EXTENSIONS), svExtension) != std::end(TITAN_INSIGNIA_EXTENSIONS);
}

struct EncodedFile_t
{
	uint64 m_nSize = 0;
	std::filesystem::file_time_type m_Modified{};
	TitanInsignia::TopMip m_Mip;
	std::string m_svId;
	std::string m_svError;
};

struct Incoming_t
{
	std::vector<std::string> m_Chunks;
	size_t m_nReceived = 0;
};

struct ClientState_t
{
	ConVar* m_pMarker = nullptr;
	uint64 m_nInstance = 0;

	bool m_bApplied = false;
	std::string m_svAppliedSelection;
	std::string m_svError;
	// The error last printed, so a broken selection warns once and not on every menu refresh.
	std::string m_svWarnedError;
	std::string m_svOwnId;
	std::string m_svOwnPacked;

	// Encoded images of the insignia folder by file name, reused while a file is unchanged.
	std::map<std::string, EncodedFile_t> m_Files;
	std::unordered_map<std::string, Incoming_t> m_Incoming;
};

ClientState_t s_Client;
int s_nClientWarnings = TITAN_INSIGNIA_WARNING_BUDGET;

uint64 DrawInstance()
{
	uint64 nValue = 0;

	if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&nValue), sizeof(nValue), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)
		nValue = (static_cast<uint64>(GetCurrentProcessId()) << 32) ^ GetTickCount64();

	return nValue;
}

//-----------------------------------------------------------------------------
// Purpose: the encoded image of one file of the insignia folder; the error is
//          set when it is not usable
//-----------------------------------------------------------------------------
const EncodedFile_t& EncodeFile(const std::string& svName)
{
	EncodedFile_t& entry = s_Client.m_Files[svName];
	const std::filesystem::path path = Folder() / PathFromUtf8(svName);
	std::error_code error;
	const uint64 nSize = std::filesystem::file_size(path, error);
	const std::filesystem::file_time_type modified = error ? std::filesystem::file_time_type{}
		: std::filesystem::last_write_time(path, error);

	if (error)
	{
		entry = {};
		entry.m_svError = "the file cannot be read";
		return entry;
	}

	if ((!entry.m_svId.empty() || !entry.m_svError.empty()) && entry.m_nSize == nSize && entry.m_Modified == modified)
		return entry;

	entry = {};
	entry.m_nSize = nSize;
	entry.m_Modified = modified;

	if (nSize > TitanInsignia::kMaxSourceFileBytes)
	{
		entry.m_svError = "the file is larger than 16 MB";
		return entry;
	}

	std::vector<uint8> bytes(static_cast<size_t>(nSize));
	std::ifstream stream(path, std::ios::binary);

	if (!stream || !stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
	{
		entry.m_svError = "the file cannot be read";
		return entry;
	}

	if (!TitanInsignia::EncodeImageFile(bytes, entry.m_Mip, entry.m_svError))
		return entry;

	entry.m_svId = TitanInsignia::ComputeId(entry.m_Mip);

	if (entry.m_svId.empty())
		entry.m_svError = "the image could not be hashed";

	return entry;
}

//-----------------------------------------------------------------------------
// Purpose: sets the marker convar. A userinfo change sends a NET_SetConVar,
//          and with it the insignia (TitanInsignia_ClientUploadChunks); while
//          the userinfo list of a connect is being built the list itself
//          carries it, so the engine's own send is swallowed.
//-----------------------------------------------------------------------------
void PublishMarker(const bool bSwallowSend)
{
	if (!s_Client.m_pMarker)
		return;

	Wire::Marker marker;
	marker.nInstance = s_Client.m_nInstance;
	marker.svId = s_Client.m_svOwnId;
	const std::string svValue = Wire::FormatMarker(marker);

	if (svValue == s_Client.m_pMarker->GetString())
		return;

	const bool bPreviousNoSend = PData_ClientSetNoSend(bSwallowSend);
	s_Client.m_pMarker->SetValue(svValue.c_str());
	PData_ClientSetNoSend(bPreviousNoSend);
}

void ApplySelection(const std::string& svName, const bool bSwallowSend)
{
	s_Client.m_bApplied = true;
	s_Client.m_svAppliedSelection = svName;
	s_Client.m_svError.clear();
	s_Client.m_svOwnId.clear();
	s_Client.m_svOwnPacked.clear();

	if (!svName.empty())
	{
		const EncodedFile_t* pEncoded = nullptr;

		if (!IsSupportedFileName(svName))
		{
			s_Client.m_svError = "not a supported image file name";
		}
		else
		{
			pEncoded = &EncodeFile(svName);
			s_Client.m_svError = pEncoded->m_svError;
		}

		std::string svPacked;

		if (s_Client.m_svError.empty() && !Wire::Pack(pEncoded->m_Mip, svPacked))
			s_Client.m_svError = "the image could not be packed";

		if (s_Client.m_svError.empty())
		{
			s_Client.m_svOwnId = pEncoded->m_svId;
			s_Client.m_svOwnPacked = std::move(svPacked);
			TitanInsigniaRender::Add(pEncoded->m_svId, pEncoded->m_Mip, true);
		}
	}

	if (!s_Client.m_svError.empty() && s_Client.m_svError != s_Client.m_svWarnedError)
		Warning(eDLL_T::CLIENT, "R1Delta: custom Titan insignia %s: %s\n", svName.c_str(), s_Client.m_svError.c_str());

	s_Client.m_svWarnedError = s_Client.m_svError;
	PublishMarker(bSwallowSend);
}

//-----------------------------------------------------------------------------
// Purpose: encodes the selected file again when the selection changed;
//          'bForce' also reads an unchanged selection again, for a file that
//          was added or edited since
//-----------------------------------------------------------------------------
void ApplyCurrentSelection(const bool bForce, const bool bSwallowSend = false)
{
	const char* const pszCurrent = delta_titan_insignia.GetString();

	if (bForce || !s_Client.m_bApplied || s_Client.m_svAppliedSelection != pszCurrent)
		ApplySelection(pszCurrent, bSwallowSend);
}

void ReceiveData(const CCommand& args)
{
	const std::string svId = args.Arg(2);
	const long nPart = strtol(args.Arg(3), nullptr, 10);
	const long nParts = strtol(args.Arg(4), nullptr, 10);
	const std::string_view svChunk = args.Arg(5);

	if (!TitanInsignia::IsValidId(svId) || nParts < 1 || static_cast<size_t>(nParts) > Wire::kMaxParts
		|| nPart < 0 || nPart >= nParts || svChunk.empty() || svChunk.size() > Wire::kCommandChunkChars)
	{
		ReportWarning(s_nClientWarnings, "R1Delta: the server sent a malformed custom Titan insignia part\n");
		return;
	}

	if (TitanInsigniaRender::Has(svId))
		return;

	if (!s_Client.m_Incoming.contains(svId) && s_Client.m_Incoming.size() >= TITAN_INSIGNIA_MAX_INCOMING)
		s_Client.m_Incoming.clear();

	Incoming_t& incoming = s_Client.m_Incoming[svId];

	if (incoming.m_Chunks.size() != static_cast<size_t>(nParts))
	{
		incoming.m_Chunks.assign(static_cast<size_t>(nParts), {});
		incoming.m_nReceived = 0;
	}

	std::string& svSlot = incoming.m_Chunks[static_cast<size_t>(nPart)];

	if (svSlot.empty())
		++incoming.m_nReceived;

	svSlot.assign(svChunk);

	if (incoming.m_nReceived != incoming.m_Chunks.size())
		return;

	std::string svPacked;

	for (const std::string& svPiece : incoming.m_Chunks)
		svPacked += svPiece;

	s_Client.m_Incoming.erase(svId);

	TitanInsignia::TopMip mip;

	if (!Wire::Unpack(svPacked, mip) || TitanInsignia::ComputeId(mip) != svId)
	{
		ReportWarning(s_nClientWarnings, "R1Delta: the server sent custom Titan insignia %s with data that does not match it\n", svId.c_str());
		return;
	}

	TitanInsigniaRender::Add(svId, mip, false);
}

void ReceiveAssignment(const CCommand& args)
{
	const long nIndex = strtol(args.Arg(2), nullptr, 10);
	const std::string svId = args.Arg(3);

	if (nIndex < 1 || nIndex > TitanInsigniaRender::kMaxPlayers
		|| (svId != Wire::kNoInsignia && !TitanInsignia::IsValidId(svId)))
	{
		ReportWarning(s_nClientWarnings, "R1Delta: the server sent a malformed custom Titan insignia assignment\n");
		return;
	}

	TitanInsigniaRender::Assign(static_cast<int>(nIndex), svId == Wire::kNoInsignia ? std::string() : svId);
}

//-----------------------------------------------------------------------------
// Purpose: 'r1d_insignia data <id> <part> <parts> <chunk>' and
//          'r1d_insignia set <entity index> <id or ->', sent by servers
//-----------------------------------------------------------------------------
void InsigniaCommand_f(const CCommand& args)
{
	if (args.ArgC() < 2)
		return;

	const char* const pszVerb = args.Arg(1);

	if (strcmp(pszVerb, "data") == 0 && args.ArgC() == 6)
		ReceiveData(args);
	else if (strcmp(pszVerb, "set") == 0 && args.ArgC() == 4)
		ReceiveAssignment(args);
	else
		ReportWarning(s_nClientWarnings, "R1Delta: the server sent an unknown custom Titan insignia command\n");
}

//-----------------------------------------------------------------------------
// Purpose: creates the marker convar and the server-executable command; runs
//          once the engine's cvar system is up (client mode only)
//-----------------------------------------------------------------------------
void OnHostInit()
{
	if (IsDedicated())
		return;

	s_Client.m_nInstance = DrawInstance();
	// FCVAR_PERSIST puts the marker into the signon NET_SetConVar (see SoundScriptCheck_RegisterClient).
	s_Client.m_pMarker = new ConVar(Wire::kMarkerConVar, "", FCVAR_USERINFO | FCVAR_PERSIST | FCVAR_DONTRECORD,
		"R1Delta custom Titan insignia marker sent to servers");
	new ConCommand(Wire::kCommand, InsigniaCommand_f,
		"Server message in the R1Delta custom Titan insignia exchange", FCVAR_SERVER_CAN_EXECUTE);
}

//-----------------------------------------------------------------------------
// Purpose: once per host frame, on the main thread, in both modes
//-----------------------------------------------------------------------------
void OnHostFrame(const double flRealTime)
{
	TitanInsignia_ServerFrame(flRealTime);

	if (IsDedicated() || !s_Client.m_pMarker)
		return;

	// client.dll's static initializers (which build its material proxy dictionary) have run by
	// the first host frame; its DLL load notification comes before them.
	static bool s_bInstallAttempted = false;

	if (!s_bInstallAttempted)
	{
		s_bInstallAttempted = true;
		TitanInsigniaRender::Install();
	}

	ApplyCurrentSelection(false);
	TitanInsigniaRender::Frame(delta_titan_insignias_show.GetBool());
}


}

void TitanInsignia_ClientConnecting()
{
	// The userinfo list being built carries the marker, so no extra send.
	ApplyCurrentSelection(true, true);
	TitanInsigniaRender::ClearAssignments();
}

void TitanInsignia_ClientUploadChunks(const char* const pszMarkerValue, const bool bSignon, std::vector<std::string>& chunks)
{
	// The server names every insignia again after a signon. Parts already received stay: the server
	// may have finished sending that insignia before the signon.
	if (bSignon)
		TitanInsigniaRender::ClearAssignments();

	Wire::Marker marker;

	if (!pszMarkerValue || !Wire::ParseMarker(pszMarkerValue, marker) || marker.svId.empty())
		return;

	// A marker for an insignia that is no longer selected; the current one follows in its own message.
	if (marker.svId != s_Client.m_svOwnId)
		return;

	for (size_t nOffset = 0; nOffset < s_Client.m_svOwnPacked.size(); nOffset += Wire::kUploadChunkChars)
		chunks.push_back(s_Client.m_svOwnPacked.substr(nOffset, Wire::kUploadChunkChars));
}

std::vector<TitanInsigniaFile_t> TitanInsignia_GetFiles()
{
	std::vector<std::string> names;
	std::error_code error;

	// Folder reads fail quietly: a file that cannot be listed or named in UTF-8 is not offered.
	std::filesystem::directory_iterator item(Folder(), error);

	for (; !error && item != std::filesystem::directory_iterator(); item.increment(error))
	{
		std::error_code entryError;

		if (!item->is_regular_file(entryError))
			continue;

		std::string svName;

		try
		{
			svName = Utf8FromPath(item->path().filename());
		}
		catch (const std::exception&)
		{
			continue;
		}

		if (IsSupportedFileName(svName))
			names.push_back(std::move(svName));
	}

	std::sort(names.begin(), names.end());
	std::vector<TitanInsigniaFile_t> files;

	for (const std::string& svName : names)
	{
		const EncodedFile_t& encoded = EncodeFile(svName);
		std::string svImage;

		if (encoded.m_svError.empty())
		{
			TitanInsigniaRender::Add(encoded.m_svId, encoded.m_Mip, true);
			svImage = TitanInsigniaRender::MenuImage(encoded.m_svId);
		}

		files.push_back({ svName, std::move(svImage), encoded.m_svError });
	}

	return files;
}

TitanInsigniaFile_t TitanInsignia_GetSelection()
{
	ApplyCurrentSelection(true);
	const std::string svImage = s_Client.m_svOwnId.empty() ? std::string() : TitanInsigniaRender::MenuImage(s_Client.m_svOwnId);

	return { s_Client.m_svAppliedSelection, svImage, s_Client.m_svError };
}

bool TitanInsignia_SetSelection(const char* pszName, std::string& error)
{
	if (!pszName || (*pszName && !IsSupportedFileName(pszName)))
		return false;

	delta_titan_insignia.SetValue(pszName);
	ApplyCurrentSelection(true);

	error = s_Client.m_svError;
	return true;
}

bool TitanInsignia_OpenFolder()
{
	const std::filesystem::path folder = Folder();
	std::error_code error;
	std::filesystem::create_directories(folder, error);

	if (error)
		return false;

	wchar_t wszCommandLine[MAX_PATH + 32];
	swprintf_s(wszCommandLine, L"explorer.exe \"%s\"", folder.c_str());

	STARTUPINFOW startupInfo = {};
	startupInfo.cb = sizeof(startupInfo);
	PROCESS_INFORMATION processInfo = {};

	if (CreateProcessW(nullptr, wszCommandLine, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startupInfo, &processInfo))
	{
		CloseHandle(processInfo.hProcess);
		CloseHandle(processInfo.hThread);
	}
	else
	{
		Warning(eDLL_T::UI, "Failed to open '%s' in Explorer (error %lu).\n", folder.string().c_str(), GetLastError());
	}

	return true;
}

ON_DLL_LOAD("engine.dll", TitanInsigniaHostCallbacks, [](CModule&)
{
	Host_AddInitCallback(&OnHostInit);
	Host_AddFrameCallback(&OnHostFrame);
});
