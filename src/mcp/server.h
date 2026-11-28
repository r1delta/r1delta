//=============================================================================//
//
// Purpose: MCP (Model Context Protocol) server: JSON-RPC 2.0 over HTTP on the
//          loopback interface, or over stdin and stdout. It lets a developer,
//          an agent or the end to end test harness run console commands and
//          script code and read the console. The wire protocol, tools and
//          addresses are documented in docs/re/mcp.md.
//
// The server exists only when the game is started with '-usemcp'; the
// transport is then started with the console command 'mcp_start_http [port]'.
//
//=============================================================================//
#ifndef MCP_SERVER_H
#define MCP_SERVER_H
#include "mcp/json.h"

namespace httplib
{
	class Server;
}

namespace MCPServer
{
	// Launch parameter that enables the server's console commands.
	static const char* const MCP_LAUNCH_PARM = "-usemcp";

	constexpr int MCP_DEFAULT_PORT = 8765;
	constexpr int MCP_MAX_PORT = 65535;

	static const char* const MCP_PROTOCOL_VERSION = "2025-06-18";
	static const char* const MCP_SERVER_NAME = "r1delta-mcp-server";
	static const char* const MCP_SERVER_VERSION = "1.0.0";

	// Interface the HTTP server listens on; never anything but loopback.
	static const char* const MCP_LISTEN_ADDRESS = "127.0.0.1";

	// JSON-RPC 2.0 error codes the server returns.
	constexpr int MCP_ERROR_PARSE = -32700;
	constexpr int MCP_ERROR_INVALID_REQUEST = -32600;
	constexpr int MCP_ERROR_METHOD_NOT_FOUND = -32601;
	constexpr int MCP_ERROR_INTERNAL = -32603;
	constexpr int MCP_ERROR_NOT_INITIALIZED = -32002;

	// A tool as 'tools/list' reports it.
	struct Tool_t
	{
		string m_Name;
		string m_Title;
		string m_Description;
		json m_InputSchema;
	};

	class Server
	{
	public:
		static Server& GetInstance();

		void StartStdio();
		void StartHTTP(const int nPort = MCP_DEFAULT_PORT);
		void Stop();
		bool IsRunning() const;

	private:
		Server();
		~Server();

		// JSON-RPC message handling.
		json HandleMessage(const json& message);
		json HandleRequest(const json& request);
		json HandleNotification(const json& notification);

		json HandleInitialize(const json& params);
		json HandleInitialized(const json& params);
		json HandleToolsList(const json& params);
		json HandleToolsCall(const json& params);

		vector<Tool_t> GetAvailableTools() const;
		json CreateErrorResponse(const int nCode, const string& svMessage, const json& id = nullptr);
		json CreateSuccessResponse(const json& result, const json& id);

		// Transports.
		void SetupHTTPRoutes(httplib::Server& httpServer);
		void StdioLoop();
		string GetSessionId();

		std::atomic<bool> m_bRunning;
		std::atomic<bool> m_bInitialized;
		int m_nPort;
		string m_SessionId;
		std::mutex m_SessionMutex;
		std::unique_ptr<httplib::Server> m_pHttpServer;
		std::unique_ptr<std::thread> m_pServerThread;
		std::atomic<bool> m_bStdioThreadAlive;
		bool m_bStdioTransport;

		// Serializes the handling of messages: one tool call at a time.
		std::mutex m_Mutex;
	};

	// Brings the server up when the process was started with MCP_LAUNCH_PARM:
	// the console commands, the console capture, the tools. Called once, when
	// the engine module is mapped.
	void Init();
}

#endif // MCP_SERVER_H
