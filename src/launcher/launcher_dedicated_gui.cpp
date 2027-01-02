//=============================================================================//
//
// Purpose: Dedicated server VGUI host (vgui2.dll + AdminServer.dll) and
//          pre-launch Start Dedicated Server dialog.
//
// Matches R1 dedicated.dll (StartVGUI / RunVGUIFrame / StopVGUI) and Valve's
// dedicated server VGUI lifecycle using TFO vgui2.dll's CWin32Surface (Win32
// GDI, no D3D11/vguimatsurface) and TFO AdminServer.dll.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "launcher/launcher.h"
#include "launcher/launcher_dedicated.h"
#include "launcher/launcher_dedicated_gui.h"
#include "engine_hlds_api.h"
#include "filesystem.h"
#include "localize/ilocalize.h"
#include "tier0/icommandline.h"
#include "vgui/IClientPanel.h"
#include "vgui/IPanel.h"
#include "vgui/IScheme.h"
#include "vgui/ISurface.h"
#include "vgui/ISystem.h"
#include "vgui/IVGui.h"
#include "vpc/interfaces.h"

#include <algorithm>
#include <atomic>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include <commctrl.h>

namespace
{

//-----------------------------------------------------------------------------
// AdminServer.dll interfaces verified against TFO AdminServer.dll vftables
// 0xF8D50 (VGuiModuleAdminServer001), 0xF8DB8 (AdminServer002), and
// 0xF9780 (IManageServer).
//-----------------------------------------------------------------------------
class IVGuiModule : public IBaseInterface
{
public:
	virtual bool Initialize(CreateInterfaceFn* allFactories, int factoryCount) = 0;
	virtual bool PostInitialize(CreateInterfaceFn* modules, int factoryCount) = 0;
	virtual bool IsValid() = 0;
	virtual bool Activate() = 0;
	virtual void Deactivate() = 0;
	virtual void Reactivate() = 0;
	virtual void Shutdown() = 0;
	virtual vgui::VPANEL GetPanel() = 0;
	virtual void SetParent(vgui::VPANEL parent) = 0;
};

class IManageServer : public IBaseInterface
{
public:
	virtual void ShowPage() = 0;
	virtual void SetAsRemoteServer(bool remote) = 0;
	virtual void AddToConsole(const char* msg) = 0;
};

// Distinct names for the two OpenManageServerDialog overloads preserve exact
// vtable slot order (+8 remote, +16 local) without MSVC overload reordering.
class IAdminServer : public IBaseInterface
{
public:
	virtual uint32 OpenManageRemoteServerDialog(unsigned int gameIP, unsigned short gamePort, const char* lpszUnk) = 0;
	virtual uint32 OpenManageLocalServerDialog(const char* gameName, const char* gameDir) = 0;
	virtual void AddServerInfo(unsigned int gameIP, unsigned short gamePort, const char* pszInfo) = 0;
	virtual IManageServer* GetManageServerInterface(uint32 handle) = 0;
};

constexpr const char* ADMINSERVER_INTERFACE_VERSION = "AdminServer002";
constexpr const char* ADMINSERVER_VGUIMODULE_VERSION = "VGuiModuleAdminServer001";

//-----------------------------------------------------------------------------
// Minimal embedded root IClientPanel (analogous to R1 dedicated.dll CMainPanel)
//-----------------------------------------------------------------------------
class CDedicatedRootClientPanel final : public vgui::IClientPanel
{
public:
	void SetVPanel(const vgui::VPANEL hPanel) { m_hPanel = hPanel; }
	void SetScheme(const vgui::HScheme hScheme) { m_hScheme = hScheme; }

	virtual vgui::VPANEL GetVPanel() override { return m_hPanel; }
	virtual void PreThink() override {}
	virtual void Think() override {}
	virtual void PerformApplySchemeSettings() override {}
	virtual void PaintTraverse(bool /*forceRepaint*/, bool /*allowForce*/) override {}
	virtual void Repaint() override {}
	virtual vgui::VPANEL IsWithinTraverse(int /*x*/, int /*y*/, bool /*traversePopups*/) override { return 0; }
	virtual void GetInset(int& top, int& left, int& right, int& bottom) override { top = left = right = bottom = 0; }
	virtual void GetClipRect(int& x0, int& y0, int& x1, int& y1) override { x0 = y0 = x1 = y1 = 0; }
	virtual void OnChildAdded(vgui::VPANEL /*child*/) override {}
	virtual void OnSizeChanged(int /*newWide*/, int /*newTall*/) override {}
	virtual void OnEnabledChanged(bool /*state*/) override {}
	virtual void InternalFocusChanged(bool /*lost*/) override {}
	virtual bool RequestInfo(KeyValues* /*outputData*/) override { return false; }
	virtual void RequestFocus(int /*direction*/) override {}
	virtual bool RequestFocusPrev(vgui::VPANEL /*existingPanel*/) override { return false; }
	virtual bool RequestFocusNext(vgui::VPANEL /*existingPanel*/) override { return false; }
	virtual void OnMessage(const KeyValues* /*params*/, vgui::VPANEL /*ifromPanel*/) override {}
	virtual vgui::VPANEL GetCurrentKeyFocus() override { return 0; }
	virtual int GetTabPosition() override { return 0; }
	virtual bool IsClipEnabled() override { return false; }
	virtual const char* GetClientPanelName() override { return "CMainPanel"; }
	virtual const char* GetClassName() override { return "CMainPanel"; }
	virtual vgui::HScheme GetScheme() override { return m_hScheme; }
	virtual bool IsProportional() override { return false; }
	virtual bool IsAutoDeleteSet() override { return false; }
	virtual void DeletePanel() override {}
	virtual void* QueryInterface(vgui::EInterfaceID /*id*/) override { return nullptr; }
	virtual vgui::Panel* GetPanel() override { return nullptr; }
	virtual const char* GetModuleName() override { return "dedicated"; }
	virtual void OnTick() override {}

private:
	vgui::VPANEL m_hPanel = 0;
	vgui::HScheme m_hScheme = 0;
};

//-----------------------------------------------------------------------------
// Global GUI host state
//-----------------------------------------------------------------------------
CreateInterfaceFn s_pfnLauncherFactoryForGui = nullptr;
vgui::IVGui* s_pVGui = nullptr;
vgui::ISurface* s_pSurface = nullptr;
vgui::IPanel* s_pPanel = nullptr;
vgui::ISchemeManager* s_pScheme = nullptr;
vgui::ISystem* s_pSystem = nullptr;
ILocalize* s_pLocalize = nullptr;
IFileSystem* s_pFileSystem = nullptr;

HMODULE s_hAdminServerMod = nullptr;
IVGuiModule* s_pAdminVGuiModule = nullptr;
IAdminServer* s_pAdminServer = nullptr;
IManageServer* s_pManageServer = nullptr;
uint32 s_hManageServer = 0;

vgui::VPANEL s_hRootPanel = 0;
CDedicatedRootClientPanel s_RootClientPanel;
std::atomic<bool> s_bGuiActive{ false };
std::atomic<bool> s_bGuiStopping{ false };

std::mutex s_GuiConsoleMutex;
std::deque<std::string> s_GuiConsoleQueue;
constexpr size_t GUI_CONSOLE_MAX_QUEUED = 4096;

//-----------------------------------------------------------------------------
// String conversion helpers
//-----------------------------------------------------------------------------
std::string Gui_WideToAnsi(const std::wstring& svWide)
{
	if (svWide.empty())
		return {};

	const int nLen = WideCharToMultiByte(CP_ACP, 0, svWide.c_str(), static_cast<int>(svWide.size()), nullptr, 0, nullptr, nullptr);
	if (nLen <= 0)
		return {};

	std::string svOut(static_cast<size_t>(nLen), '\0');
	WideCharToMultiByte(CP_ACP, 0, svWide.c_str(), static_cast<int>(svWide.size()), svOut.data(), nLen, nullptr, nullptr);
	return svOut;
}

std::wstring Gui_Utf8ToWide(const std::string& svUtf8)
{
	if (svUtf8.empty())
		return {};

	const int nLen = MultiByteToWideChar(CP_UTF8, 0, svUtf8.c_str(), static_cast<int>(svUtf8.size()), nullptr, 0);
	if (nLen <= 0)
		return {};

	std::wstring svOut(static_cast<size_t>(nLen), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, svUtf8.c_str(), static_cast<int>(svUtf8.size()), svOut.data(), nLen);
	return svOut;
}

std::string Gui_WideToUtf8(const std::wstring& svWide)
{
	if (svWide.empty())
		return {};

	const int nLen = WideCharToMultiByte(CP_UTF8, 0, svWide.c_str(), static_cast<int>(svWide.size()), nullptr, 0, nullptr, nullptr);
	if (nLen <= 0)
		return {};

	std::string svOut(static_cast<size_t>(nLen), '\0');
	WideCharToMultiByte(CP_UTF8, 0, svWide.c_str(), static_cast<int>(svWide.size()), svOut.data(), nLen, nullptr, nullptr);
	return svOut;
}

//-----------------------------------------------------------------------------
// Composite factory exposing launcher, vgui2, engine, filesystem, localize,
// vstdlib, and materialsystem interfaces to AdminServer.dll
//-----------------------------------------------------------------------------
void* DedicatedGui_CompositeFactory(const char* const pszName, int* const pReturnCode)
{
	if (s_pfnLauncherFactoryForGui)
	{
		void* const pFound = s_pfnLauncherFactoryForGui(pszName, pReturnCode);
		if (pFound)
			return pFound;
	}

	CModule* const modules[] = {
		&g_VGuiDll,
		&g_EngineDll,
		&g_FileSystemDll,
		&g_LocalizeDll,
		&g_VstdlibDll,
		&g_MaterialSystemDll,
		&g_VPhysicsDll,
	};

	for (CModule* const pMod : modules)
	{
		if (!pMod->IsLoaded())
			continue;

		const CreateInterfaceFn pfnCreate = pMod->GetExportedSymbol("CreateInterface").RCast<CreateInterfaceFn>();
		if (!pfnCreate)
			continue;

		void* const pFound = pfnCreate(pszName, pReturnCode);
		if (pFound)
			return pFound;
	}

	if (pReturnCode)
		*pReturnCode = 1;

	return nullptr;
}

//-----------------------------------------------------------------------------
// Start Dedicated Server launch dialog (shown when neither +map nor
// +launchplaylist is supplied on the command line)
//-----------------------------------------------------------------------------
constexpr int DEDI_GUI_DEFAULT_PORT = 27015;
constexpr int DEDI_GUI_LEGACY_DEFAULT_PORT = 37015;

struct DedicatedStartConfig_t
{
	std::string m_svServerName = "R1Delta Dedicated Server";
	std::string m_svPlaylist = "tdm";
	std::string m_svMap = "(Playlist Default)";
	int m_nMaxPlayers = 16;
	int m_nPort = DEDI_GUI_DEFAULT_PORT;
	std::string m_svRconPassword;
	bool m_bHideServer = false;
	std::vector<std::string> m_vPlaylists;
	std::vector<std::string> m_vMaps;
	bool m_bAccepted = false;
};

constexpr const char* GUI_PLAYLIST_NONE = "(Custom Map Only)";
constexpr const char* GUI_MAP_PLAYLIST_DEFAULT = "(Playlist Default)";

enum DedicatedStartControlId : int
{
	IDC_DEDI_HOSTNAME = 1001,
	IDC_DEDI_PLAYLIST = 1002,
	IDC_DEDI_MAP = 1003,
	IDC_DEDI_MAXPLAYERS = 1004,
	IDC_DEDI_PORT = 1005,
	IDC_DEDI_RCON = 1006,
	IDC_DEDI_VISIBILITY = 1007,
	IDC_DEDI_START = IDOK,
	IDC_DEDI_CANCEL = IDCANCEL,
};

std::string Gui_GetIniPath()
{
	const std::filesystem::path dir = std::filesystem::path(Launcher_GetModDir()) / L"config";
	std::error_code ec;
	std::filesystem::create_directories(dir, ec);
	return Gui_WideToAnsi((dir / L"dedi_gui.ini").wstring());
}

void Gui_LoadStartConfig(DedicatedStartConfig_t& cfg)
{
	const std::string svIni = Gui_GetIniPath();
	char szBuf[256] = {};

	if (GetPrivateProfileStringA("Server", "ServerName", cfg.m_svServerName.c_str(), szBuf, sizeof(szBuf), svIni.c_str()) > 0)
		cfg.m_svServerName = szBuf;

	if (GetPrivateProfileStringA("Server", "Playlist", cfg.m_svPlaylist.c_str(), szBuf, sizeof(szBuf), svIni.c_str()) > 0)
		cfg.m_svPlaylist = szBuf;

	if (GetPrivateProfileStringA("Server", "Map", cfg.m_svMap.c_str(), szBuf, sizeof(szBuf), svIni.c_str()) > 0)
		cfg.m_svMap = szBuf;

	cfg.m_nMaxPlayers = std::clamp(
		static_cast<int>(GetPrivateProfileIntA("Server", "MaxPlayers", cfg.m_nMaxPlayers, svIni.c_str())),
		2, 64);

	const int nStoredPort = static_cast<int>(GetPrivateProfileIntA("Server", "Port", cfg.m_nPort, svIni.c_str()));
	cfg.m_nPort = std::clamp(
		nStoredPort == DEDI_GUI_LEGACY_DEFAULT_PORT ? DEDI_GUI_DEFAULT_PORT : nStoredPort,
		1, 65535);

	if (GetPrivateProfileStringA("Server", "RconPassword", "", szBuf, sizeof(szBuf), svIni.c_str()) >= 0)
		cfg.m_svRconPassword = szBuf;

	cfg.m_bHideServer = GetPrivateProfileIntA("Server", "HideServer", 0, svIni.c_str()) != 0;

	// Respect explicit command-line overrides if present.
	ICommandLine* const pCmd = CommandLine();
	if (const char* const pszPort = pCmd->ParmValue("-port", static_cast<const char*>(nullptr)))
	{
		const int nPort = atoi(pszPort);
		if (nPort >= 1 && nPort <= 65535)
			cfg.m_nPort = nPort;
	}
	if (const char* const pszHost = pCmd->ParmValue("+hostname", static_cast<const char*>(nullptr)))
	{
		if (*pszHost)
			cfg.m_svServerName = pszHost;
	}
	if (const char* const pszRcon = pCmd->ParmValue("+rcon_password", static_cast<const char*>(nullptr)))
	{
		cfg.m_svRconPassword = pszRcon;
	}
}

void Gui_SaveStartConfig(const DedicatedStartConfig_t& cfg)
{
	const std::string svIni = Gui_GetIniPath();
	WritePrivateProfileStringA("Server", "ServerName", cfg.m_svServerName.c_str(), svIni.c_str());
	WritePrivateProfileStringA("Server", "Playlist", cfg.m_svPlaylist.c_str(), svIni.c_str());
	WritePrivateProfileStringA("Server", "Map", cfg.m_svMap.c_str(), svIni.c_str());
	WritePrivateProfileStringA("Server", "MaxPlayers", std::to_string(cfg.m_nMaxPlayers).c_str(), svIni.c_str());
	WritePrivateProfileStringA("Server", "Port", std::to_string(cfg.m_nPort).c_str(), svIni.c_str());
	WritePrivateProfileStringA("Server", "RconPassword", cfg.m_svRconPassword.c_str(), svIni.c_str());
	WritePrivateProfileStringA("Server", "HideServer", cfg.m_bHideServer ? "1" : "0", svIni.c_str());
}

void Gui_ParsePlaylistsFile(const std::filesystem::path& filePath, std::vector<std::string>& vOut)
{
	std::ifstream in(filePath);
	if (!in.is_open())
		return;

	bool bInPlaylistsBlock = false;
	int nDepth = 0;
	std::string svLine;
	std::string svLastToken;

	while (std::getline(in, svLine))
	{
		const size_t nComment = svLine.find("//");
		if (nComment != std::string::npos)
			svLine.resize(nComment);

		size_t nPos = 0;
		while (nPos < svLine.size())
		{
			while (nPos < svLine.size() && (svLine[nPos] == ' ' || svLine[nPos] == '\t' || svLine[nPos] == '\r'))
				++nPos;
			if (nPos >= svLine.size())
				break;

			if (svLine[nPos] == '{')
			{
				if (nDepth == 1 && _stricmp(svLastToken.c_str(), "Playlists") == 0)
					bInPlaylistsBlock = true;
				else if (bInPlaylistsBlock && nDepth == 2 && !svLastToken.empty())
					vOut.push_back(svLastToken);

				++nDepth;
				svLastToken.clear();
				++nPos;
				continue;
			}
			if (svLine[nPos] == '}')
			{
				--nDepth;
				if (nDepth <= 1)
					bInPlaylistsBlock = false;
				svLastToken.clear();
				++nPos;
				continue;
			}

			std::string svTok;
			if (svLine[nPos] == '"')
			{
				++nPos;
				const size_t nStart = nPos;
				while (nPos < svLine.size() && svLine[nPos] != '"')
					++nPos;
				svTok = svLine.substr(nStart, nPos - nStart);
				if (nPos < svLine.size())
					++nPos;
			}
			else
			{
				const size_t nStart = nPos;
				while (nPos < svLine.size() && svLine[nPos] != ' ' && svLine[nPos] != '\t' &&
					svLine[nPos] != '{' && svLine[nPos] != '}' && svLine[nPos] != '\r')
				{
					++nPos;
				}
				svTok = svLine.substr(nStart, nPos - nStart);
			}

			svLastToken = std::move(svTok);
		}
	}
}

void Gui_CollectPlaylistsAndMaps(IDedicatedServerAPI* const pServerAPI, DedicatedStartConfig_t& cfg)
{
	std::set<std::string> playlists;
	if (pServerAPI)
	{
		pServerAPI->InitializePlaylists();
		int nCount = pServerAPI->GetPlaylistVersion();
		for (int nAttempt = 0; nCount <= 0 && nAttempt < 32; ++nAttempt)
		{
			pServerAPI->UpdatePlaylists();
			nCount = pServerAPI->GetPlaylistVersion();
		}

		if (nCount > 0 && nCount <= 512)
		{
			for (int i = 0; i < nCount; ++i)
			{
				const char* const pszName = pServerAPI->GetPlaylistByIndex(i);
				if (pszName && *pszName)
					playlists.insert(pszName);
			}
		}
	}

	if (playlists.empty())
	{
		const std::filesystem::path modDir(Launcher_GetModDir());
		const std::filesystem::path contentDir(Launcher_GetContentDir());
		const std::filesystem::path candidates[] = {
			modDir / L"playlists_r2.txt",
			modDir / L"playlists.txt",
			modDir / L"playlists_v2.txt",
			contentDir / L"r1" / L"playlists.txt",
		};

		std::vector<std::string> vParsed;
		for (const auto& candidate : candidates)
		{
			Gui_ParsePlaylistsFile(candidate, vParsed);
			if (!vParsed.empty())
				break;
		}
		for (const std::string& svPl : vParsed)
			playlists.insert(svPl);
	}

	if (playlists.empty())
	{
		for (const char* const pszDef : { "tdm", "at", "cp", "ctf", "lts", "ps", "mfd", "coop", "ttdm", "ffa" })
			playlists.insert(pszDef);
	}

	cfg.m_vPlaylists.clear();
	cfg.m_vPlaylists.push_back(GUI_PLAYLIST_NONE);
	for (const std::string& svPl : playlists)
		cfg.m_vPlaylists.push_back(svPl);

	std::set<std::string> maps;
	for (const char* const pszStock : {
		"mp_airbase", "mp_angel_city", "mp_backwater", "mp_boneyard", "mp_colony",
		"mp_corporate", "mp_demeter", "mp_digsite", "mp_export", "mp_fracture",
		"mp_haven", "mp_lagoon", "mp_lobby", "mp_nexus", "mp_outpost_207",
		"mp_overlook", "mp_relic", "mp_rise", "mp_runoff", "mp_sandtrap",
		"mp_smugglers_cove", "mp_swampland", "mp_training_ground", "mp_wargames", "mp_zone_18"
	})
	{
		maps.insert(pszStock);
	}

	const std::filesystem::path mapDirs[] = {
		std::filesystem::path(Launcher_GetModDir()) / L"maps",
		std::filesystem::path(Launcher_GetContentDir()) / L"r1" / L"maps",
	};

	for (const auto& dir : mapDirs)
	{
		std::error_code ec;
		if (!std::filesystem::is_directory(dir, ec))
			continue;

		for (const auto& entry : std::filesystem::directory_iterator(dir, ec))
		{
			if (!entry.is_regular_file(ec))
				continue;
			if (_wcsicmp(entry.path().extension().c_str(), L".bsp") != 0)
				continue;

			const std::string svStem = Gui_WideToUtf8(entry.path().stem().wstring());
			if (!svStem.empty())
				maps.insert(svStem);
		}
	}

	cfg.m_vMaps.clear();
	cfg.m_vMaps.push_back(GUI_MAP_PLAYLIST_DEFAULT);
	for (const std::string& svMap : maps)
		cfg.m_vMaps.push_back(svMap);
}

std::string Gui_GetDlgItemUtf8(const HWND hDlg, const int nId)
{
	const HWND hCtrl = GetDlgItem(hDlg, nId);
	if (!hCtrl)
		return {};

	const int nLen = GetWindowTextLengthW(hCtrl);
	if (nLen <= 0)
		return {};

	std::wstring svWide(static_cast<size_t>(nLen) + 1, L'\0');
	const int nCopied = GetWindowTextW(hCtrl, svWide.data(), nLen + 1);
	svWide.resize(nCopied > 0 ? static_cast<size_t>(nCopied) : 0);
	return Gui_WideToUtf8(svWide);
}

INT_PTR CALLBACK Gui_StartDialogProc(const HWND hDlg, const UINT uMsg, const WPARAM wParam, const LPARAM lParam)
{
	switch (uMsg)
	{
	case WM_INITDIALOG:
	{
		auto* const pCfg = reinterpret_cast<DedicatedStartConfig_t*>(lParam);
		SetWindowLongPtrW(hDlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(pCfg));

		SetWindowTextW(hDlg, L"Start Dedicated Server - R1Delta");

		const HFONT hFont = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
		const auto addLabel = [&](const wchar_t* pwszText, const int x, const int y, const int w, const int h)
		{
			const HWND hWnd = CreateWindowExW(0, L"STATIC", pwszText,
				WS_CHILD | WS_VISIBLE | SS_LEFT,
				x, y + 3, w, h, hDlg, nullptr, nullptr, nullptr);
			SendMessageW(hWnd, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), FALSE);
		};

		constexpr int kLabelX = 16;
		constexpr int kLabelW = 120;
		constexpr int kCtrlX = 142;
		constexpr int kCtrlW = 242;
		constexpr int kRowH = 22;
		constexpr int kRowStep = 30;
		int y = 16;

		// Server Name
		addLabel(L"Server Name:", kLabelX, y, kLabelW, kRowH);
		const HWND hName = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", Gui_Utf8ToWide(pCfg->m_svServerName).c_str(),
			WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
			kCtrlX, y, kCtrlW, kRowH, hDlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_DEDI_HOSTNAME)), nullptr, nullptr);
		SendMessageW(hName, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), FALSE);
		y += kRowStep;

		// Playlist
		addLabel(L"Playlist:", kLabelX, y, kLabelW, kRowH);
		const HWND hPlaylist = CreateWindowExW(0, L"COMBOBOX", L"",
			WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
			kCtrlX, y, kCtrlW, 240, hDlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_DEDI_PLAYLIST)), nullptr, nullptr);
		SendMessageW(hPlaylist, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), FALSE);
		int nSelPl = 0;
		for (size_t i = 0; i < pCfg->m_vPlaylists.size(); ++i)
		{
			const std::wstring svItem = Gui_Utf8ToWide(pCfg->m_vPlaylists[i]);
			SendMessageW(hPlaylist, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(svItem.c_str()));
			if (_stricmp(pCfg->m_vPlaylists[i].c_str(), pCfg->m_svPlaylist.c_str()) == 0)
				nSelPl = static_cast<int>(i);
		}
		SendMessageW(hPlaylist, CB_SETCURSEL, static_cast<WPARAM>(nSelPl), 0);
		y += kRowStep;

		// Map
		addLabel(L"Map:", kLabelX, y, kLabelW, kRowH);
		const HWND hMap = CreateWindowExW(0, L"COMBOBOX", L"",
			WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWN,
			kCtrlX, y, kCtrlW, 240, hDlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_DEDI_MAP)), nullptr, nullptr);
		SendMessageW(hMap, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), FALSE);
		int nSelMap = -1;
		for (size_t i = 0; i < pCfg->m_vMaps.size(); ++i)
		{
			const std::wstring svItem = Gui_Utf8ToWide(pCfg->m_vMaps[i]);
			SendMessageW(hMap, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(svItem.c_str()));
			if (_stricmp(pCfg->m_vMaps[i].c_str(), pCfg->m_svMap.c_str()) == 0)
				nSelMap = static_cast<int>(i);
		}
		if (nSelMap >= 0)
			SendMessageW(hMap, CB_SETCURSEL, static_cast<WPARAM>(nSelMap), 0);
		else
			SetWindowTextW(hMap, Gui_Utf8ToWide(pCfg->m_svMap).c_str());
		y += kRowStep;

		// Max Players
		addLabel(L"Max Players:", kLabelX, y, kLabelW, kRowH);
		const HWND hMaxPlayers = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT",
			std::to_wstring(pCfg->m_nMaxPlayers).c_str(),
			WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER,
			kCtrlX, y, 80, kRowH, hDlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_DEDI_MAXPLAYERS)), nullptr, nullptr);
		SendMessageW(hMaxPlayers, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), FALSE);
		y += kRowStep;

		// UDP Port
		addLabel(L"UDP Port:", kLabelX, y, kLabelW, kRowH);
		const HWND hPort = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT",
			std::to_wstring(pCfg->m_nPort).c_str(),
			WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER,
			kCtrlX, y, 80, kRowH, hDlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_DEDI_PORT)), nullptr, nullptr);
		SendMessageW(hPort, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), FALSE);
		y += kRowStep;

		// RCON Password
		addLabel(L"RCON Password:", kLabelX, y, kLabelW, kRowH);
		const HWND hRcon = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", Gui_Utf8ToWide(pCfg->m_svRconPassword).c_str(),
			WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_PASSWORD,
			kCtrlX, y, kCtrlW, kRowH, hDlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_DEDI_RCON)), nullptr, nullptr);
		SendMessageW(hRcon, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), FALSE);
		y += kRowStep;

		// Server Visibility
		addLabel(L"Server Visibility:", kLabelX, y, kLabelW, kRowH);
		const HWND hVis = CreateWindowExW(0, L"COMBOBOX", L"",
			WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
			kCtrlX, y, kCtrlW, 100, hDlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_DEDI_VISIBILITY)), nullptr, nullptr);
		SendMessageW(hVis, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), FALSE);
		SendMessageW(hVis, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Public (Listed on Master Server)"));
		SendMessageW(hVis, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Unlisted (hide_server 1)"));
		SendMessageW(hVis, CB_SETCURSEL, pCfg->m_bHideServer ? 1 : 0, 0);
		y += kRowStep + 10;

		// Buttons
		const HWND hStart = CreateWindowExW(0, L"BUTTON", L"Start Server",
			WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
			kCtrlX + kCtrlW - 196, y, 96, 26, hDlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_DEDI_START)), nullptr, nullptr);
		SendMessageW(hStart, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), FALSE);

		const HWND hCancel = CreateWindowExW(0, L"BUTTON", L"Cancel",
			WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
			kCtrlX + kCtrlW - 92, y, 92, 26, hDlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_DEDI_CANCEL)), nullptr, nullptr);
		SendMessageW(hCancel, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), FALSE);

		// Center dialog on screen
		RECT rcWork{};
		SystemParametersInfoW(SPI_GETWORKAREA, 0, &rcWork, 0);
		const int nClientW = 404;
		const int nClientH = y + 42;
		RECT rcWin{ 0, 0, nClientW, nClientH };
		AdjustWindowRectEx(&rcWin, static_cast<DWORD>(GetWindowLongPtrW(hDlg, GWL_STYLE)), FALSE,
			static_cast<DWORD>(GetWindowLongPtrW(hDlg, GWL_EXSTYLE)));
		const int nWinW = rcWin.right - rcWin.left;
		const int nWinH = rcWin.bottom - rcWin.top;
		const int nPosX = rcWork.left + ((rcWork.right - rcWork.left) - nWinW) / 2;
		const int nPosY = rcWork.top + ((rcWork.bottom - rcWork.top) - nWinH) / 2;
		SetWindowPos(hDlg, HWND_TOP, nPosX, nPosY, nWinW, nWinH, SWP_SHOWWINDOW);

		SetFocus(hStart);
		return FALSE;
	}

	case WM_COMMAND:
	{
		auto* const pCfg = reinterpret_cast<DedicatedStartConfig_t*>(GetWindowLongPtrW(hDlg, GWLP_USERDATA));
		const WORD wId = LOWORD(wParam);

		if (wId == IDC_DEDI_START && pCfg)
		{
			pCfg->m_svServerName = Gui_GetDlgItemUtf8(hDlg, IDC_DEDI_HOSTNAME);
			if (pCfg->m_svServerName.empty())
				pCfg->m_svServerName = "R1Delta Dedicated Server";

			const LRESULT nPlIdx = SendDlgItemMessageW(hDlg, IDC_DEDI_PLAYLIST, CB_GETCURSEL, 0, 0);
			if (nPlIdx >= 0 && static_cast<size_t>(nPlIdx) < pCfg->m_vPlaylists.size())
				pCfg->m_svPlaylist = pCfg->m_vPlaylists[static_cast<size_t>(nPlIdx)];

			pCfg->m_svMap = Gui_GetDlgItemUtf8(hDlg, IDC_DEDI_MAP);
			if (pCfg->m_svMap.empty())
				pCfg->m_svMap = GUI_MAP_PLAYLIST_DEFAULT;

			const int nMaxP = atoi(Gui_GetDlgItemUtf8(hDlg, IDC_DEDI_MAXPLAYERS).c_str());
			pCfg->m_nMaxPlayers = std::clamp(nMaxP > 0 ? nMaxP : 16, 2, 64);

			const int nPort = atoi(Gui_GetDlgItemUtf8(hDlg, IDC_DEDI_PORT).c_str());
			pCfg->m_nPort = std::clamp(nPort > 0 ? nPort : DEDI_GUI_DEFAULT_PORT, 1, 65535);

			pCfg->m_svRconPassword = Gui_GetDlgItemUtf8(hDlg, IDC_DEDI_RCON);

			const LRESULT nVisIdx = SendDlgItemMessageW(hDlg, IDC_DEDI_VISIBILITY, CB_GETCURSEL, 0, 0);
			pCfg->m_bHideServer = (nVisIdx == 1);

			if (pCfg->m_svPlaylist == GUI_PLAYLIST_NONE && pCfg->m_svMap == GUI_MAP_PLAYLIST_DEFAULT)
			{
				MessageBoxW(hDlg, L"Please select either a Playlist or a Map before starting the server.",
					L"R1Delta Dedicated Server", MB_ICONWARNING | MB_OK);
				return TRUE;
			}

			pCfg->m_bAccepted = true;
			EndDialog(hDlg, IDOK);
			return TRUE;
		}

		if (wId == IDC_DEDI_CANCEL)
		{
			EndDialog(hDlg, IDCANCEL);
			return TRUE;
		}
		break;
	}

	case WM_CLOSE:
		EndDialog(hDlg, IDCANCEL);
		return TRUE;
	}

	return FALSE;
}

bool Gui_ShowStartDedicatedDialog(IDedicatedServerAPI* const pServerAPI)
{
	ICommandLine* const pCmd = CommandLine();
	if (pCmd->CheckParm("+map") || pCmd->CheckParm("+launchplaylist") || pCmd->CheckParm("-matchmaking"))
		return true;

	DedicatedStartConfig_t cfg;
	Gui_CollectPlaylistsAndMaps(pServerAPI, cfg);
	Gui_LoadStartConfig(cfg);

	// Minimal aligned in-memory DLGTEMPLATE (no controls in template; controls
	// are created in WM_INITDIALOG with explicit pixel metrics).
	struct alignas(4) EmptyDlgTemplate_t
	{
		DLGTEMPLATE m_hdr;
		WORD m_wMenu;
		WORD m_wClass;
		WORD m_wTitle;
	};

	EmptyDlgTemplate_t tmpl{};
	tmpl.m_hdr.style = DS_MODALFRAME | WS_POPUP | WS_CAPTION | WS_SYSMENU;
	tmpl.m_hdr.dwExtendedStyle = 0;
	tmpl.m_hdr.cdit = 0;
	tmpl.m_hdr.x = 0;
	tmpl.m_hdr.y = 0;
	tmpl.m_hdr.cx = 200;
	tmpl.m_hdr.cy = 150;

	DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &tmpl.m_hdr, nullptr, &Gui_StartDialogProc,
		reinterpret_cast<LPARAM>(&cfg));

	if (!cfg.m_bAccepted)
		return false;

	Gui_SaveStartConfig(cfg);

	const auto setParm = [pCmd](const char* const pszName, const char* const pszVal)
	{
		pCmd->RemoveParm(pszName);
		pCmd->AppendParm(pszName, pszVal);
	};

	const std::string svMaxPlayers = std::to_string(cfg.m_nMaxPlayers);
	const std::string svPort = std::to_string(cfg.m_nPort);
	setParm("-maxplayers", svMaxPlayers.c_str());
	setParm("-port", svPort.c_str());
	setParm("+hostname", cfg.m_svServerName.c_str());

	if (!cfg.m_svRconPassword.empty())
		setParm("+rcon_password", cfg.m_svRconPassword.c_str());

	setParm("+hide_server", cfg.m_bHideServer ? "1" : "0");

	const bool bHasPlaylist = !cfg.m_svPlaylist.empty() && cfg.m_svPlaylist != GUI_PLAYLIST_NONE;
	const bool bHasExplicitMap = !cfg.m_svMap.empty() && cfg.m_svMap != GUI_MAP_PLAYLIST_DEFAULT;

	if (bHasPlaylist)
		setParm("+launchplaylist", cfg.m_svPlaylist.c_str());

	if (bHasExplicitMap)
		setParm("+map", cfg.m_svMap.c_str());

	return true;
}

} // namespace

bool DedicatedGui_Start(const CreateInterfaceFn pfnLauncherFactory, IDedicatedServerAPI* const pServerAPI)
{
	s_pfnLauncherFactoryForGui = pfnLauncherFactory;
	s_bGuiStopping.store(false, std::memory_order_release);

	s_pFileSystem = static_cast<IFileSystem*>(DedicatedGui_CompositeFactory(FILESYSTEM_INTERFACE_VERSION, nullptr));
	s_pLocalize = static_cast<ILocalize*>(DedicatedGui_CompositeFactory(LOCALIZE_INTERFACE_VERSION, nullptr));
	s_pVGui = static_cast<vgui::IVGui*>(DedicatedGui_CompositeFactory(VGUI_IVGUI_INTERFACE_VERSION, nullptr));
	s_pSurface = static_cast<vgui::ISurface*>(DedicatedGui_CompositeFactory(VGUI_SURFACE_INTERFACE_VERSION, nullptr));
	s_pPanel = static_cast<vgui::IPanel*>(DedicatedGui_CompositeFactory(VGUI_PANEL_INTERFACE_VERSION, nullptr));
	s_pScheme = static_cast<vgui::ISchemeManager*>(DedicatedGui_CompositeFactory(VGUI_SCHEME_INTERFACE_VERSION, nullptr));
	s_pSystem = static_cast<vgui::ISystem*>(DedicatedGui_CompositeFactory(VGUI_SYSTEM_INTERFACE_VERSION, nullptr));

	if (!s_pFileSystem || !s_pLocalize || !s_pVGui || !s_pSurface || !s_pPanel || !s_pScheme || !s_pSystem)
	{
		Warning(eDLL_T::ENGINE, "DedicatedGui: required VGUI2/filesystem interfaces missing; falling back to headless run\n");
		return true;
	}

	const std::string svModDirA = Gui_WideToAnsi(Launcher_GetModDir());
	const std::string svConfigDirA = svModDirA + "\\config";
	CreateDirectoryA(svConfigDirA.c_str(), nullptr);

	s_pFileSystem->AddSearchPath(".", "MAIN", PATH_ADD_TO_TAIL);
	s_pFileSystem->AddSearchPath(svModDirA.c_str(), "PLATFORM", PATH_ADD_TO_HEAD);
	s_pFileSystem->AddSearchPath("platform", "PLATFORM", PATH_ADD_TO_TAIL);
	s_pFileSystem->AddSearchPath(svConfigDirA.c_str(), "CONFIG", PATH_ADD_TO_HEAD);

	s_pSystem->SetUserConfigFile("DedicatedServerDialogConfig.vdf", "CONFIG");

	if (!Gui_ShowStartDedicatedDialog(pServerAPI))
		return false;

	s_pVGui->SetSleep(false);

	s_hRootPanel = s_pVGui->AllocPanel();
	s_RootClientPanel.SetVPanel(s_hRootPanel);
	s_pPanel->Init(s_hRootPanel, &s_RootClientPanel);
	s_pPanel->SetVisible(s_hRootPanel, true);
	s_pSurface->SetEmbeddedPanel(s_hRootPanel);

	vgui::HScheme hScheme = s_pScheme->LoadSchemeFromFile("Resource/RespawnScheme.res", "RespawnScheme");
	if (!hScheme)
		hScheme = s_pScheme->LoadSchemeFromFile("Resource/SourceScheme.res", "SourceScheme");
	s_RootClientPanel.SetScheme(hScheme);

	s_pLocalize->AddFile("Resource/platform_%language%.txt", nullptr, false);
	s_pLocalize->AddFile("Resource/vgui_%language%.txt", nullptr, false);
	s_pLocalize->AddFile("Admin/server_%language%.txt", nullptr, false);
	s_pLocalize->AddFile("Admin/admin_%language%.txt", nullptr, false);

	s_pVGui->Start();

	const std::wstring svAdminPath = Launcher_GetGameBinDir() + L"\\AdminServer.dll";
	s_hAdminServerMod = LoadLibraryExW(svAdminPath.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
	if (!s_hAdminServerMod)
	{
		Warning(eDLL_T::ENGINE, "DedicatedGui: failed to load \"%ls\" (error %lu)\n",
			svAdminPath.c_str(), GetLastError());
		return true;
	}

	const auto pfnAdminFactory = reinterpret_cast<CreateInterfaceFn>(GetProcAddress(s_hAdminServerMod, "CreateInterface"));
	if (!pfnAdminFactory)
	{
		Warning(eDLL_T::ENGINE, "DedicatedGui: AdminServer.dll does not export CreateInterface\n");
		return true;
	}

	s_pAdminServer = static_cast<IAdminServer*>(pfnAdminFactory(ADMINSERVER_INTERFACE_VERSION, nullptr));
	s_pAdminVGuiModule = static_cast<IVGuiModule*>(pfnAdminFactory(ADMINSERVER_VGUIMODULE_VERSION, nullptr));
	if (!s_pAdminServer || !s_pAdminVGuiModule)
	{
		Warning(eDLL_T::ENGINE, "DedicatedGui: AdminServer.dll missing %s or %s\n",
			ADMINSERVER_INTERFACE_VERSION, ADMINSERVER_VGUIMODULE_VERSION);
		return true;
	}

	CreateInterfaceFn pfnAppFactory = &DedicatedGui_CompositeFactory;
	CreateInterfaceFn pfnModuleFactory = pfnAdminFactory;
	if (!s_pAdminVGuiModule->Initialize(&pfnAppFactory, 1))
	{
		Warning(eDLL_T::ENGINE, "DedicatedGui: AdminServer Initialize() returned false\n");
		return true;
	}

	s_pAdminVGuiModule->PostInitialize(&pfnModuleFactory, 1);
	s_pAdminVGuiModule->SetParent(s_hRootPanel);

	const char* const pszHostname = CommandLine()->ParmValue("+hostname", "R1Delta Dedicated Server");
	s_hManageServer = s_pAdminServer->OpenManageLocalServerDialog(
		(pszHostname && *pszHostname) ? pszHostname : "R1Delta Dedicated Server", "r1delta");
	s_pManageServer = s_pAdminServer->GetManageServerInterface(s_hManageServer);

	if (s_pManageServer)
		s_pManageServer->ShowPage();

	s_bGuiActive.store(true, std::memory_order_release);
	s_pVGui->RunFrame();
	return true;
}

void DedicatedGui_AddConsoleText(const char* const pszText)
{
	if (!pszText || !*pszText)
		return;

	std::lock_guard<std::mutex> lock(s_GuiConsoleMutex);
	if (s_GuiConsoleQueue.size() >= GUI_CONSOLE_MAX_QUEUED)
		s_GuiConsoleQueue.pop_front();

	s_GuiConsoleQueue.emplace_back(pszText);
}

void DedicatedGui_RunFrame()
{
	if (!s_bGuiActive.load(std::memory_order_acquire) || !s_pVGui)
		return;

	IManageServer* pManage = nullptr;
	if (s_pAdminServer && s_hManageServer != 0)
		pManage = s_pAdminServer->GetManageServerInterface(s_hManageServer);

	s_pManageServer = pManage;

	if (pManage)
	{
		std::deque<std::string> qLocal;
		{
			std::lock_guard<std::mutex> lock(s_GuiConsoleMutex);
			qLocal.swap(s_GuiConsoleQueue);
		}

		for (const std::string& svLine : qLocal)
			pManage->AddToConsole(svLine.c_str());
	}
	else if (s_pAdminServer && s_hManageServer != 0)
	{
		// User closed the Manage Server dialog; signal graceful engine quit.
		s_bGuiStopping.store(true, std::memory_order_release);
	}

	s_pVGui->RunFrame();

	if (!s_pVGui->IsRunning())
		s_bGuiStopping.store(true, std::memory_order_release);
}

bool DedicatedGui_IsStopping()
{
	return s_bGuiStopping.load(std::memory_order_acquire);
}

void DedicatedGui_Stop()
{
	s_bGuiActive.store(false, std::memory_order_release);
	s_bGuiStopping.store(true, std::memory_order_release);

	{
		std::lock_guard<std::mutex> lock(s_GuiConsoleMutex);
		s_GuiConsoleQueue.clear();
	}

	s_pManageServer = nullptr;
	s_hManageServer = 0;

	if (s_pAdminVGuiModule)
	{
		s_pAdminVGuiModule->Shutdown();
		s_pAdminVGuiModule = nullptr;
	}
	s_pAdminServer = nullptr;

	if (s_pVGui)
	{
		s_pVGui->Stop();
		if (s_hRootPanel)
		{
			s_pVGui->FreePanel(s_hRootPanel);
			s_hRootPanel = 0;
			s_RootClientPanel.SetVPanel(0);
		}
	}

	if (s_hAdminServerMod)
	{
		FreeLibrary(s_hAdminServerMod);
		s_hAdminServerMod = nullptr;
	}
}
