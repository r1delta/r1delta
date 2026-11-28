//=============================================================================//
//
// Purpose: The execute_squirrel, execute_console_command, get_game_state and
//          get_console_log tools of the MCP server.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/cmd.h"
#include "tier1/convar.h"
#include "tier1/cvar.h"
#include "engine/host.h"
#include "mcp/capture.h"
#include "engine/baseclientstate.h"
#include "engine/server/sv_server.h"
#include "mcp/tools.h"
#include "mcp/vmtask.h"
#include "mcp/server.h"
#include <algorithm>

namespace MCPServer
{
	// The convar the engine sets to the name of the level it loads, with the
	// extension ("mp_box.bsp").
	static const char* const MCP_HOST_MAP_CONVAR = "host_map";

	// Largest map name the engine stores.
	constexpr size_t MCP_MAP_NAME_SIZE = 260;

	// How long a caller waits for the VM thread to run queued script code.
	constexpr std::chrono::milliseconds MCP_SCRIPT_SYNC_TIMEOUT(5000);

	static const char* const s_SignonStateNames[] =
	{
		"SIGNONSTATE_NONE",
		"SIGNONSTATE_CHALLENGE",
		"SIGNONSTATE_CONNECTED",
		"SIGNONSTATE_NEW",
		"SIGNONSTATE_PRESPAWN",
		"SIGNONSTATE_GETTINGDATA",
		"SIGNONSTATE_SPAWN",
		"SIGNONSTATE_FIRSTSNAP",
		"SIGNONSTATE_FULL",
		"SIGNONSTATE_CHANGELEVEL"
	};

	static const char* const s_ServerStateNames[] =
	{
		"dead",
		"loading",
		"active",
		"paused"
	};

	// The map name as the main thread last saw it, for the HTTP threads.
	static std::mutex s_MapNameMutex;
	static char s_szMapName[MCP_MAP_NAME_SIZE];

	// The newest script error reported on this thread since it was cleared;
	// written by the script error callback, which runs on the VM thread.
	static thread_local bool t_bScriptErrorSeen = false;
	static thread_local ScriptErrorType_t t_ScriptErrorType = ScriptErrorType_t::RUNTIME;

	json MakeTextResult(const string& svText, const bool bIsError)
	{
		json content = json::array();
		content.push_back({ { "type", "text" }, { "text", svText } });

		return { { "content", content }, { "isError", bIsError } };
	}

	bool ParseScriptContext(const string& svContext, SQCONTEXT& context)
	{
		if (svContext == "server")
			context = SQCONTEXT::SERVER;
		else if (svContext == "client")
			context = SQCONTEXT::CLIENT;
		else if (svContext == "ui")
			context = SQCONTEXT::UI;
		else
			return false;

		return true;
	}

	//-----------------------------------------------------------------------------
	// Purpose: remembers what kind of error the VM just reported
	//-----------------------------------------------------------------------------
	static void Tools_OnScriptError(const ScriptErrorInfo_t& info)
	{
		t_bScriptErrorSeen = true;
		t_ScriptErrorType = info.m_Type;
	}

	//-----------------------------------------------------------------------------
	// Purpose: keeps a copy of the map name the engine's 'host_map' holds. The
	//          engine rewrites the convar's string on the main thread, so the
	//          HTTP threads read this copy instead.
	// Input  : flRealTime - 
	//-----------------------------------------------------------------------------
	static void GameState_OnFrame(double /*flRealTime*/)
	{
		if (!Server::GetInstance().IsRunning() || !g_pCVar)
			return;

		static const ConVar* s_pHostMap = nullptr;

		if (!s_pHostMap)
		{
			s_pHostMap = g_pCVar->FindVar(MCP_HOST_MAP_CONVAR);

			if (!s_pHostMap)
				return;
		}

		const char* const pszMap = s_pHostMap->GetString();

		if (!pszMap)
			return;

		std::lock_guard<std::mutex> lock(s_MapNameMutex);

		if (strncmp(s_szMapName, pszMap, sizeof(s_szMapName)) != 0)
			snprintf(s_szMapName, sizeof(s_szMapName), "%s", pszMap);
	}

	void Tools_Init()
	{
		SQVM_AddErrorCallback(&Tools_OnScriptError);
		Host_AddFrameCallback(&GameState_OnFrame);
	}

	//-----------------------------------------------------------------------------
	// Purpose: runs script code in the VM of a context; on the main thread
	// Output : {success, errorMessage?, queued?}. 'queued' is set when the VM
	//          runs on another thread: the code was handed to that VM's frame
	//          and its outcome is not known.
	//-----------------------------------------------------------------------------
	static json RunScriptOnMainThread(const SQCONTEXT context, const string& svScript)
	{
		CSquirrelVM* const pVM = Script_GetScriptHandle(context);

		if (!pVM)
			throw std::runtime_error(string("VM not available for context: ") + SQVM_GetContextName(context));

		if (!Script_IsOnVMThread(context))
		{
			Script_Execute(svScript.c_str(), context);
			return { { "success", true }, { "queued", true } };
		}

		t_bScriptErrorSeen = false;
		bool bSuccess;
		{
			// Script errors are reported but never stop the level.
			CScriptNonFatalErrorScope nonFatal;
			bSuccess = pVM->Run(svScript.c_str(), "mcp");
		}

		json result = { { "success", bSuccess } };

		if (!bSuccess)
		{
			const bool bCompile = t_bScriptErrorSeen && t_ScriptErrorType == ScriptErrorType_t::COMPILE;
			result["errorMessage"] = bCompile ? MCP_SCRIPT_COMPILE_FAILED : MCP_SCRIPT_EXECUTION_FAILED;
		}

		return result;
	}

	//-----------------------------------------------------------------------------
	// Purpose: waits for the end marker of a capture and returns the lines
	//          between the markers
	//-----------------------------------------------------------------------------
	static string FinishCapture(const string& svGuid)
	{
		ConsoleOutputCapture& capture = GetOutputCapture();

		Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, MakeEchoCommand(MakeMarker("END", svGuid)).c_str());

		const bool bFinished = capture.WaitForCaptureComplete(svGuid, MCP_CAPTURE_WAIT_TIMEOUT);
		const vector<string> vecOutput = capture.GetAndClear();
		capture.StopCapture();

		string svText;

		for (const string& svLine : vecOutput)
			svText += svLine;

		if (!bFinished)
		{
			if (!svText.empty() && svText.back() != '\n')
				svText.push_back('\n');

			svText += "[MCP] Output capture timed out before completion.\n";
		}

		return svText;
	}

	//-----------------------------------------------------------------------------
	// Purpose: tool 'execute_squirrel'
	//-----------------------------------------------------------------------------
	json Tool_ExecuteSquirrel(const json& args)
	{
		if (!args.contains("script"))
			throw std::runtime_error("Missing required argument: script");

		const string svScript = args["script"];
		const string svContext = args.value("context", "server");
		const bool bCapture = args.value("capture_output", true);

		if (svContext != "server" && IsDedicated())
			return MakeTextResult(MCP_SCRIPT_DEDICATED_CONTEXT, true);

		SQCONTEXT context;

		if (!ParseScriptContext(svContext, context))
			throw std::runtime_error("Invalid context. Must be 'server', 'client', or 'ui'");

		if (!Script_GetScriptHandle(context))
			throw std::runtime_error("VM not available for context: " + svContext);

		ConsoleOutputCapture& capture = GetOutputCapture();
		const string svGuid = bCapture ? GenerateGUID() : string();

		if (bCapture)
		{
			capture.StartCapture(svGuid);
			Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, MakeEchoCommand(MakeMarker("START", svGuid)).c_str());
		}

		json executionResult;

		try
		{
			executionResult = RunOnVMThreadAndWait([context, svScript]() -> json
				{
					return RunScriptOnMainThread(context, svScript);
				});
		}
		catch (...)
		{
			// The armed capture would otherwise wait for markers that no call
			// is going to collect.
			if (bCapture)
				capture.StopCapture();

			throw;
		}

		const bool bSuccess = executionResult.value("success", false);
		const string svErrorMessage = executionResult.value("errorMessage", string(bSuccess ? "" : MCP_SCRIPT_EXECUTION_FAILED));

		if (!bCapture)
			return MakeTextResult(bSuccess ? "Script executed successfully" : svErrorMessage, !bSuccess);

		if (executionResult.value("queued", false))
		{
			// The VM runs on another thread and has not run the code yet. A
			// marker printed from the same VM after it tells us when it has.
			const string svSyncMarker = MakeMarker("SYNC", svGuid);
			capture.ArmSync(svSyncMarker);
			Script_Execute(("printt(\"" + svSyncMarker + "\")").c_str(), context);
			capture.WaitForSync(MCP_SCRIPT_SYNC_TIMEOUT);
		}

		return MakeTextResult(FinishCapture(svGuid), !bSuccess);
	}

	//-----------------------------------------------------------------------------
	// Purpose: tool 'execute_console_command'
	//-----------------------------------------------------------------------------
	json Tool_ExecuteConsoleCommand(const json& args)
	{
		if (!args.contains("command"))
			throw std::runtime_error("Missing required argument: command");

		const string svCommand = args["command"];
		const bool bCapture = args.value("capture_output", true);

		if (!bCapture)
		{
			// Queued as given; no line break is added.
			Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, svCommand.c_str());
			return MakeTextResult("Command executed", false);
		}

		const string svGuid = GenerateGUID();

		GetOutputCapture().StartCapture(svGuid);
		Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, MakeEchoCommand(MakeMarker("START", svGuid)).c_str());
		Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, AppendNewlineIfNeeded(svCommand).c_str());

		std::this_thread::sleep_for(MCP_CONSOLE_SETTLE_TIME);

		return MakeTextResult(FinishCapture(svGuid), false);
	}

	//-----------------------------------------------------------------------------
	// Purpose: tool 'get_game_state'. Reads the engine's state words and the
	//          map name copy; it never waits for the main thread, so it
	//          answers while a level loads.
	//-----------------------------------------------------------------------------
	json Tool_GetGameState(const json& /*args*/)
	{
		const bool bDedicated = IsDedicated();
		const int nServerState = static_cast<int>(g_pServer->GetState());
		const bool bServerActive = nServerState >= ss_active;

		// A client is in the game once its signon completed. A dedicated
		// server has no client: it is in the game while its level runs, and
		// reports the signon state its level corresponds to.
		const int nSignonState = bDedicated
			? static_cast<int>(bServerActive ? SIGNONSTATE::SIGNONSTATE_FULL : SIGNONSTATE::SIGNONSTATE_NONE)
			: static_cast<int>(g_pClientState->GetSignonState());
		const bool bInGame = nSignonState == static_cast<int>(SIGNONSTATE::SIGNONSTATE_FULL);

		string svMap;
		{
			std::lock_guard<std::mutex> lock(s_MapNameMutex);
			svMap = s_szMapName;
		}

		const char* const pszSignonName = (nSignonState >= 0 && nSignonState <= static_cast<int>(SIGNONSTATE::SIGNONSTATE_CHANGELEVEL))
			? s_SignonStateNames[nSignonState] : "unknown";
		const char* const pszServerName = (nServerState >= ss_dead && nServerState <= ss_paused)
			? s_ServerStateNames[nServerState] : "unknown";

		const json stateData =
		{
			{ "in_game", bInGame },
			{ "is_dedicated", bDedicated },
			{ "current_map", svMap },
			{ "signon_state", nSignonState },
			{ "signon_state_name", pszSignonName },
			{ "server_state", nServerState },
			{ "server_state_name", pszServerName }
		};

		string svText = "Game State:\n";
		svText += string("  In Game: ") + (bInGame ? "Yes" : "No") + "\n";
		svText += string("  Dedicated Server: ") + (bDedicated ? "Yes" : "No") + "\n";

		if (bInGame)
			svText += "  Current Map: " + svMap + "\n";

		svText += "  Signon State: " + std::to_string(nSignonState) + " (" + pszSignonName + ")\n";
		svText += "  Server State: " + string(pszServerName) + "\n";

		json content = json::array();
		content.push_back({ { "type", "text" }, { "text", svText } });

		return { { "content", content }, { "structuredContent", stateData }, { "isError", false } };
	}

	//-----------------------------------------------------------------------------
	// Purpose: tool 'get_console_log'
	//-----------------------------------------------------------------------------
	json Tool_GetConsoleLog(const json& args)
	{
		size_t nRequested = MCP_CONSOLE_LOG_DEFAULT_LINES;

		if (args.contains("lines") && args["lines"].is_number_integer())
		{
			const int64 nLines = args["lines"].get<int64>();
			nRequested = static_cast<size_t>(std::clamp<int64>(nLines, 1, static_cast<int64>(MCP_HISTORY_LINE_LIMIT)));
		}

		const vector<string> vecLines = GetOutputCapture().GetLastLines(nRequested);

		const json structured =
		{
			{ "requested_line_count", nRequested },
			{ "returned_line_count", vecLines.size() },
			{ "lines", vecLines }
		};

		string svText;

		if (vecLines.empty())
		{
			svText = "Console log is empty.";
		}
		else
		{
			svText = "Console log (latest " + std::to_string(vecLines.size()) + " lines):\n";

			for (const string& svLine : vecLines)
			{
				svText += svLine;

				if (!svLine.empty() && svLine.back() != '\n')
					svText.push_back('\n');
			}
		}

		json content = json::array();
		content.push_back({ { "type", "text" }, { "text", svText } });

		return { { "content", content }, { "structuredContent", structured }, { "isError", false } };
	}
}
