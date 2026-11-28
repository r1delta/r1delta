//=============================================================================//
//
// Purpose: MCP server protocol, transports, lifecycle and console commands.
//
// HTTP: 'POST /' carries one JSON-RPC 2.0 message per request and 'GET /health'
// answers without touching the server's lock. stdio: one JSON-RPC message per
// line on stdin, one response per line on stdout. Only one transport runs at
// a time.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier0/icommandline.h"
#include "tier0/crash_report_context.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "engine/host.h"
#include "mcp/capture.h"
#include "mcp/server.h"
#include "mcp/tools.h"
#include "mcp/vmtask.h"
#include <iostream>
#include <new>

#pragma warning(push, 0)
#include "thirdparty/httplib/httplib.h"
#pragma warning(pop)

namespace MCPServer
{
	// Name of the header the server's session id travels in.
	static const char* const MCP_SESSION_HEADER = "Mcp-Session-Id";
	static const char* const MCP_PROTOCOL_HEADER = "MCP-Protocol-Version";

	// Content type of every response body.
	static const char* const MCP_CONTENT_TYPE = "application/json";

	Server::Server()
		: m_bRunning(false), m_bInitialized(false), m_nPort(MCP_DEFAULT_PORT), m_bStdioThreadAlive(false), m_bStdioTransport(false)
	{
	}

	Server::~Server()
	{
		Stop();
	}

	//-----------------------------------------------------------------------------
	// Purpose: the one server instance; never destroyed, so that nothing joins
	//          a thread while the process unloads its modules
	//-----------------------------------------------------------------------------
	Server& Server::GetInstance()
	{
		static Server* const s_pServer = new Server();
		return *s_pServer;
	}

	bool Server::IsRunning() const
	{
		return m_bRunning;
	}

	string Server::GetSessionId()
	{
		std::lock_guard<std::mutex> lock(m_SessionMutex);
		return m_SessionId;
	}

	//#############################################################################
	// STDIO
	//#############################################################################

	//-----------------------------------------------------------------------------
	// Purpose: starts the stdio transport
	//-----------------------------------------------------------------------------
	void Server::StartStdio()
	{
		if (m_bRunning)
		{
			Warning(eDLL_T::COMMON, "MCP Server already running\n");
			return;
		}

		Msg(eDLL_T::COMMON, "Starting MCP Server on stdio transport...\n");

		m_bStdioTransport = true;
		m_bRunning = true;

		// A reader that a previous 'mcp_stop' left blocked on stdin serves the
		// transport again; it checks the running flag after each line.
		if (!m_bStdioThreadAlive.exchange(true))
		{
			std::thread([this]()
				{
					RegisterR1DeltaThread("McpStdioServer");
					StdioLoop();
					m_bStdioThreadAlive = false;
				}).detach();
		}

		Msg(eDLL_T::COMMON, "MCP Server started on stdio\n");
	}

	void Server::StdioLoop()
	{
		string svLine;

		while (m_bRunning)
		{
			if (!std::getline(std::cin, svLine))
				break;

			if (!m_bRunning)
				break;

			svLine.erase(svLine.find_last_not_of(" \t\n\r") + 1);
			svLine.erase(0, svLine.find_first_not_of(" \t\n\r"));

			if (svLine.empty())
				continue;

			try
			{
				const json message = json::parse(svLine);
				const json response = HandleMessage(message);

				if (!response.is_null() && !response.empty())
				{
					const string svResponse = response.dump();

					if (svResponse.find('\n') != string::npos)
					{
						Warning(eDLL_T::COMMON, "Response contains newline, skipping\n");
						continue;
					}

					std::cout << svResponse << std::endl;
				}
			}
			catch (const json::parse_error& e)
			{
				std::cout << CreateErrorResponse(MCP_ERROR_PARSE, "Parse error: " + string(e.what())).dump() << std::endl;
			}
			catch (const std::exception& e)
			{
				std::cout << CreateErrorResponse(MCP_ERROR_INTERNAL, "Internal error: " + string(e.what())).dump() << std::endl;
			}
		}
	}

	//#############################################################################
	// HTTP
	//#############################################################################

	// Largest request body the HTTP transport accepts.
	constexpr size_t MCP_MAX_REQUEST_BYTES = 1024 * 1024;

	//-----------------------------------------------------------------------------
	// Purpose: true when an Origin or Host header value names this machine:
	//          '[scheme://]host[:port]' with host localhost, 127.0.0.1 or [::1].
	//          The host is compared whole, so a name that merely contains
	//          'localhost' does not pass.
	//-----------------------------------------------------------------------------
	static bool IsLoopbackAuthority(const string& svValue)
	{
		size_t nHostStart = svValue.find("://");
		nHostStart = (nHostStart == string::npos) ? 0 : nHostStart + 3;

		// Path, query or user info have no place in either header.
		if (svValue.find_first_of("/?#@", nHostStart) != string::npos)
			return false;

		string svHost = svValue.substr(nHostStart);

		if (!svHost.empty() && svHost.front() == '[')
		{
			const size_t nBracketEnd = svHost.find(']');

			if (nBracketEnd == string::npos)
				return false;

			svHost.resize(nBracketEnd + 1);
		}
		else
		{
			svHost.resize(std::min(svHost.find(':'), svHost.size()));
		}

		return svHost == "localhost" || svHost == "127.0.0.1" || svHost == "[::1]";
	}

	//-----------------------------------------------------------------------------
	// Purpose: starts the HTTP transport on the loopback interface
	// Input  : nPort - 
	//-----------------------------------------------------------------------------
	void Server::StartHTTP(const int nPort)
	{
		if (m_bRunning)
		{
			Warning(eDLL_T::COMMON, "MCP Server already running\n");
			return;
		}

		// The listen thread of a server that stopped on its own.
		if (m_pServerThread && m_pServerThread->joinable())
			m_pServerThread->join();

		m_nPort = nPort;
		m_bStdioTransport = false;

		std::unique_ptr<httplib::Server> pHttpServer = std::make_unique<httplib::Server>();
		pHttpServer->set_payload_max_length(MCP_MAX_REQUEST_BYTES);
		SetupHTTPRoutes(*pHttpServer);

		Msg(eDLL_T::COMMON, "Starting MCP Server on port %d (Streamable HTTP)...\n", nPort);

		if (!pHttpServer->bind_to_port(MCP_LISTEN_ADDRESS, nPort))
		{
			Warning(eDLL_T::COMMON, "Failed to start MCP Server on port %d\n", nPort);
			return;
		}

		m_pHttpServer = std::move(pHttpServer);
		m_bRunning = true;

		m_pServerThread = std::make_unique<std::thread>([this]()
			{
				RegisterR1DeltaThread("McpHttpServer");
				m_pHttpServer->listen_after_bind();
				m_bRunning = false;
			});

		Msg(eDLL_T::COMMON, "MCP Server started successfully on http://%s:%d\n", MCP_LISTEN_ADDRESS, nPort);
	}

	//-----------------------------------------------------------------------------
	// Purpose: registers the routes of the HTTP transport
	//-----------------------------------------------------------------------------
	void Server::SetupHTTPRoutes(httplib::Server& httpServer)
	{
		httpServer.Post("/", [this](const httplib::Request& req, httplib::Response& res)
			{
				// Only this machine may talk to the server. A browser page from
				// another site carries its own Origin, and a name that was
				// re-pointed at 127.0.0.1 shows in Host.
				const bool bForeignOrigin = req.has_header("Origin") && !IsLoopbackAuthority(req.get_header_value("Origin"));
				const bool bForeignHost = req.has_header("Host") && !IsLoopbackAuthority(req.get_header_value("Host"));

				if (bForeignOrigin || bForeignHost)
				{
					res.status = 403;
					res.set_content("{\"error\":\"Forbidden origin\"}", MCP_CONTENT_TYPE);
					return;
				}

				// A request without the header is accepted.
				if (req.has_header(MCP_PROTOCOL_HEADER) && req.get_header_value(MCP_PROTOCOL_HEADER) != MCP_PROTOCOL_VERSION)
				{
					res.status = 400;
					res.set_content("{\"error\":\"Unsupported protocol version\"}", MCP_CONTENT_TYPE);
					return;
				}

				try
				{
					const json message = json::parse(req.body);
					const bool bIsInitialize = message.contains("method") && message["method"] == "initialize";

					if (!bIsInitialize)
					{
						const string svSessionId = GetSessionId();

						if (!svSessionId.empty())
						{
							if (!req.has_header(MCP_SESSION_HEADER))
							{
								res.status = 400;
								res.set_content("{\"error\":\"Missing session ID\"}", MCP_CONTENT_TYPE);
								return;
							}

							if (req.get_header_value(MCP_SESSION_HEADER) != svSessionId)
							{
								res.status = 404;
								res.set_content("{\"error\":\"Session not found\"}", MCP_CONTENT_TYPE);
								return;
							}
						}
					}

					const json response = HandleMessage(message);
					const bool bNotificationOrResponse = !message.contains("id") || message.contains("result") || message.contains("error");

					if (bNotificationOrResponse && response.empty())
					{
						res.status = 202;
						return;
					}

					res.set_content(response.dump(), MCP_CONTENT_TYPE);

					if (bIsInitialize)
					{
						const string svSessionId = GetSessionId();

						if (!svSessionId.empty())
							res.set_header(MCP_SESSION_HEADER, svSessionId);
					}
				}
				catch (const json::parse_error&)
				{
					res.status = 400;
					res.set_content(CreateErrorResponse(MCP_ERROR_PARSE, "Parse error").dump(), MCP_CONTENT_TYPE);
				}
				catch (const std::exception&)
				{
					res.status = 500;
					res.set_content(CreateErrorResponse(MCP_ERROR_INTERNAL, "Internal error").dump(), MCP_CONTENT_TYPE);
				}
			});

		// Liveness probe; takes no lock.
		httpServer.Get("/health", [](const httplib::Request&, httplib::Response& res)
			{
				const json response = { { "status", "ok" }, { "service", "R1Delta MCP Server" } };
				res.set_content(response.dump(), MCP_CONTENT_TYPE);
			});
	}

	//-----------------------------------------------------------------------------
	// Purpose: stops the running transport
	//-----------------------------------------------------------------------------
	void Server::Stop()
	{
		if (!m_bRunning)
			return;

		Msg(eDLL_T::COMMON, "Stopping MCP Server...\n");

		m_bRunning = false;
		m_bInitialized = false;

		// A reader blocked on stdin cannot be woken; it exits at its next line.
		if (!m_bStdioTransport)
		{
			if (m_pHttpServer)
				m_pHttpServer->stop();

			if (m_pServerThread && m_pServerThread->joinable())
				m_pServerThread->join();

			m_pHttpServer.reset();
		}

		Msg(eDLL_T::COMMON, "MCP Server stopped.\n");
	}

	//#############################################################################
	// CONSOLE COMMANDS
	//#############################################################################

	static void MCP_StartStdio_f(const CCommand& /*args*/)
	{
		Server::GetInstance().StartStdio();
	}

	static void MCP_StartHTTP_f(const CCommand& args)
	{
		int nPort = MCP_DEFAULT_PORT;

		if (args.ArgC() > 1)
		{
			nPort = atoi(args.Arg(1));

			if (nPort <= 0 || nPort > MCP_MAX_PORT)
			{
				Warning(eDLL_T::COMMON, "Invalid port number. Using default port %d.\n", MCP_DEFAULT_PORT);
				nPort = MCP_DEFAULT_PORT;
			}
		}

		Server::GetInstance().StartHTTP(nPort);
	}

	static void MCP_Stop_f(const CCommand& /*args*/)
	{
		Server::GetInstance().Stop();
	}

	static void MCP_Status_f(const CCommand& /*args*/)
	{
		Msg(eDLL_T::COMMON, Server::GetInstance().IsRunning() ? "MCP Server is running\n" : "MCP Server is not running\n");
	}

	//-----------------------------------------------------------------------------
	// Purpose: 'echo': prints its arguments. The game's own 'echo' prints
	//          nothing, and the console capture markers depend on it.
	//-----------------------------------------------------------------------------
	static void Echo_f(const CCommand& args)
	{
		if (args.ArgC() > 1)
			Msg(eDLL_T::COMMON, "%s\n", args.ArgS());
	}

	static ConCommand echo("echo", Echo_f, "Echo text to console", FCVAR_CLIENTDLL | FCVAR_SERVER_CAN_EXECUTE);

	// The commands that exist only with MCP_LAUNCH_PARM, constructed in place
	// once the launch parameter is known; the cvar system keeps pointers to
	// them for the life of the process.
	struct Commands_t
	{
		ConCommand m_StartStdio;
		ConCommand m_StartHTTP;
		ConCommand m_Stop;
		ConCommand m_Status;
		ConCommand m_FrameTasks;

		Commands_t()
			: m_StartStdio("mcp_start_stdio", MCP_StartStdio_f, "Start MCP server on stdio transport", FCVAR_NONE)
			, m_StartHTTP("mcp_start_http", MCP_StartHTTP_f, "Start MCP server on HTTP transport (optional: port number)", FCVAR_NONE)
			, m_Stop("mcp_stop", MCP_Stop_f, "Stop MCP server", FCVAR_NONE)
			, m_Status("mcp_status", MCP_Status_f, "Check MCP server status", FCVAR_NONE)
			, m_FrameTasks(MCP_FRAME_TASKS_COMMAND, MCPResolveSQVMFrameTasksCommand, "Run queued MCP SQVM tasks on the engine thread", FCVAR_HIDDEN)
		{
		}
	};

	alignas(Commands_t) static unsigned char s_CommandsStorage[sizeof(Commands_t)];

	//-----------------------------------------------------------------------------
	// Purpose: announces the server once the engine finished its initialization
	//-----------------------------------------------------------------------------
	static void Server_OnHostInit()
	{
		Msg(eDLL_T::COMMON, "Initializing MCP Server...\n");
		Msg(eDLL_T::COMMON, "MCP Server initialized. Use 'mcp_start_stdio' or 'mcp_start_http [port]' to start.\n");
	}

	//-----------------------------------------------------------------------------
	// Purpose: stops the transport before the engine tears down
	//-----------------------------------------------------------------------------
	static void Server_OnHostShutdown()
	{
		Server::GetInstance().Stop();
	}

	void Init()
	{
		if (!CommandLine_HasRawParm(GetCommandLineA(), MCP_LAUNCH_PARM))
			return;

		Capture_Init();
		Tools_Init();
		new (s_CommandsStorage) Commands_t();

		Host_AddInitCallback(&Server_OnHostInit);
		Host_AddShutdownCallback(&Server_OnHostShutdown);
	}

	//-----------------------------------------------------------------------------
	// Purpose: builds a JSON-RPC error response
	// Input  : nCode - 
	//          &svMessage - 
	//          &id - request id; left out when null
	//-----------------------------------------------------------------------------
	json Server::CreateErrorResponse(const int nCode, const string& svMessage, const json& id)
	{
		json response =
		{
			{ "jsonrpc", "2.0" },
			{ "error", { { "code", nCode }, { "message", svMessage } } }
		};

		if (!id.is_null())
			response["id"] = id;

		return response;
	}

	json Server::CreateSuccessResponse(const json& result, const json& id)
	{
		return { { "jsonrpc", "2.0" }, { "id", id }, { "result", result } };
	}

	//-----------------------------------------------------------------------------
	// Purpose: handles one JSON-RPC message; all messages are serialized
	// Output : the response; null for a notification
	//-----------------------------------------------------------------------------
	json Server::HandleMessage(const json& message)
	{
		std::lock_guard<std::mutex> lock(m_Mutex);

		if (!message.is_object() || !message.contains("jsonrpc") || message["jsonrpc"] != "2.0")
			return CreateErrorResponse(MCP_ERROR_INVALID_REQUEST, "Invalid Request: missing or invalid jsonrpc field");

		if (!message.contains("method"))
		{
			if (message.contains("id"))
				return CreateErrorResponse(MCP_ERROR_INVALID_REQUEST, "Invalid Request: server does not accept responses");

			return json();
		}

		if (message.contains("id"))
			return HandleRequest(message);

		return HandleNotification(message);
	}

	json Server::HandleRequest(const json& request)
	{
		const string svMethod = request["method"];
		const json params = request.value("params", json::object());
		const json id = request["id"];

		if (id.is_null())
			return CreateErrorResponse(MCP_ERROR_INVALID_REQUEST, "Invalid Request: id must not be null");

		try
		{
			if (svMethod == "initialize")
				return CreateSuccessResponse(HandleInitialize(params), id);

			if (svMethod == "tools/list")
			{
				if (!m_bInitialized)
					return CreateErrorResponse(MCP_ERROR_NOT_INITIALIZED, "Server not initialized", id);

				return CreateSuccessResponse(HandleToolsList(params), id);
			}

			if (svMethod == "tools/call")
			{
				if (!m_bInitialized)
					return CreateErrorResponse(MCP_ERROR_NOT_INITIALIZED, "Server not initialized", id);

				return CreateSuccessResponse(HandleToolsCall(params), id);
			}

			return CreateErrorResponse(MCP_ERROR_METHOD_NOT_FOUND, "Method not found: " + svMethod, id);
		}
		catch (const std::exception& e)
		{
			return CreateErrorResponse(MCP_ERROR_INTERNAL, string("Internal error: ") + e.what(), id);
		}
	}

	json Server::HandleNotification(const json& notification)
	{
		const string svMethod = notification["method"];
		const json params = notification.value("params", json::object());

		try
		{
			// The MCP specification names this notification
			// 'notifications/initialized'; the server accepts the short name
			// only, and the initialize request already completes the handshake.
			if (svMethod == "initialized")
				HandleInitialized(params);

			// 'notifications/cancelled' is accepted and ignored.
			return json();
		}
		catch (const std::exception& e)
		{
			Warning(eDLL_T::COMMON, "Error handling notification %s: %s\n", svMethod.c_str(), e.what());
			return json();
		}
	}

	//-----------------------------------------------------------------------------
	// Purpose: 'initialize': starts a new session, replacing the previous one
	//-----------------------------------------------------------------------------
	json Server::HandleInitialize(const json& /*params*/)
	{
		m_bInitialized = false;

		{
			const string svSessionId = GenerateGUID();
			std::lock_guard<std::mutex> lock(m_SessionMutex);
			m_SessionId = svSessionId;
			Msg(eDLL_T::COMMON, "MCP: New session created: %s\n", svSessionId.c_str());
		}

		const json result =
		{
			{ "protocolVersion", MCP_PROTOCOL_VERSION },
			{ "capabilities", { { "tools", { { "listChanged", false } } } } },
			{ "serverInfo", { { "name", MCP_SERVER_NAME }, { "version", MCP_SERVER_VERSION } } }
		};

		HandleInitialized(json::object());
		return result;
	}

	json Server::HandleInitialized(const json& /*params*/)
	{
		m_bInitialized = true;
		Msg(eDLL_T::COMMON, "MCP client initialized\n");
		return json();
	}

	vector<Tool_t> Server::GetAvailableTools() const
	{
		vector<Tool_t> tools;

		tools.push_back({
			"execute_squirrel",
			"Execute Squirrel Script",
			"Execute Squirrel code in the specified VM context (server, client, or ui)",
			{
				{ "type", "object" },
				{ "properties", {
					{ "script", { { "type", "string" }, { "description", "The Squirrel code to execute" } } },
					{ "context", { { "type", "string" }, { "enum", json::array({ "server", "client", "ui" }) }, { "description", "The VM context to execute in" }, { "default", "server" } } },
					{ "capture_output", { { "type", "boolean" }, { "description", "Whether to capture console output" }, { "default", true } } }
				} },
				{ "required", json::array({ "script" }) }
			} });

		tools.push_back({
			"execute_console_command",
			"Execute Console Command",
			"Execute a console command in the game engine. Note that a lot of ConCommands do not return output in Titanfall.",
			{
				{ "type", "object" },
				{ "properties", {
					{ "command", { { "type", "string" }, { "description", "The console command to execute" } } },
					{ "capture_output", { { "type", "boolean" }, { "description", "Whether to capture console output" }, { "default", true } } }
				} },
				{ "required", json::array({ "command" }) }
			} });

		tools.push_back({
			"get_game_state",
			"Get Game State",
			"Query the current game state including map, server type, and connection status",
			{ { "type", "object" }, { "properties", json::object() } } });

		tools.push_back({
			"search_script_functions",
			"Search Script Functions",
			"Search for native and non-native script functions by name and docstring in a specific context, optionally including raw source matches.",
			{
				{ "type", "object" },
				{ "properties", {
					{ "query", { { "type", "string" }, { "description", "The case-insensitive search query to match against function names and descriptions." } } },
					{ "context", { { "type", "string" }, { "enum", json::array({ "server", "client", "ui" }) }, { "description", "The script VM context to search in." }, { "default", "server" } } },
					{ "limit", { { "type", "integer" }, { "minimum", 1 }, { "maximum", 500 }, { "default", 50 }, { "description", "Max results per page" } } },
					{ "offset", { { "type", "integer" }, { "minimum", 0 }, { "default", 0 }, { "description", "Start index (ignored if cursor is provided)" } } },
					{ "cursor", { { "type", "string" }, { "description", "Opaque cursor (use nextCursor from previous response)" } } },
					{ "include_source_matches", { { "type", "boolean" }, { "description", "When true, also scan script source files for substring matches. SLOW." }, { "default", false } } },
					{ "source_match_limit", { { "type", "integer" }, { "minimum", 1 }, { "maximum", 200 }, { "default", 25 }, { "description", "Maximum number of source code matches to return when include_source_matches is true." } } },
					{ "source_case_sensitive", { { "type", "boolean" }, { "description", "Perform source substring search using case-sensitive matching." }, { "default", false } } }
				} },
				{ "required", json::array({ "query" }) }
			} });

		tools.push_back({
			"get_console_log",
			"Get Console Log",
			"Return the latest lines of the game console output (the server keeps the last 2000).",
			{
				{ "type", "object" },
				{ "properties", {
					{ "lines", { { "type", "integer" }, { "minimum", 1 }, { "maximum", static_cast<int>(MCP_HISTORY_LINE_LIMIT) }, { "default", static_cast<int>(MCP_CONSOLE_LOG_DEFAULT_LINES) }, { "description", "How many of the most recent lines to return" } } }
				} }
			} });

		return tools;
	}

	json Server::HandleToolsList(const json& /*params*/)
	{
		json toolsArray = json::array();

		for (const Tool_t& tool : GetAvailableTools())
		{
			toolsArray.push_back({
				{ "name", tool.m_Name },
				{ "title", tool.m_Title },
				{ "description", tool.m_Description },
				{ "inputSchema", tool.m_InputSchema } });
		}

		return { { "tools", toolsArray } };
	}

	json Server::HandleToolsCall(const json& params)
	{
		if (!params.contains("name"))
			throw std::runtime_error("Missing required parameter: name");

		const string svToolName = params["name"];
		const json arguments = params.value("arguments", json::object());

		if (svToolName == "execute_squirrel")
			return Tool_ExecuteSquirrel(arguments);

		if (svToolName == "execute_console_command")
			return Tool_ExecuteConsoleCommand(arguments);

		if (svToolName == "get_game_state")
			return Tool_GetGameState(arguments);

		if (svToolName == "get_console_log")
			return Tool_GetConsoleLog(arguments);

		if (svToolName == "search_script_functions")
			return Tool_SearchScriptFunctions(arguments);

		throw std::runtime_error("Unknown tool: " + svToolName);
	}
}
