//=============================================================================//
//
// Purpose: The tools of the MCP server. Each takes the 'arguments' object of
//          a 'tools/call' request and returns the tool result object
//          ({content:[{type:"text",text}], isError, structuredContent?}), or
//          throws; a throw becomes JSON-RPC error -32603. Documented in
//          docs/re/mcp.md.
//
//=============================================================================//
#ifndef MCP_TOOLS_H
#define MCP_TOOLS_H
#include "mcp/json.h"
#include "vscript/vscript.h"

namespace MCPServer
{
	// Fixed time a captured console command is given to produce its output
	// before the end marker is queued.
	constexpr std::chrono::milliseconds MCP_CONSOLE_SETTLE_TIME(6000);

	// Text of the error results of 'execute_squirrel'.
	static const char* const MCP_SCRIPT_COMPILE_FAILED = "Script compilation failed";
	static const char* const MCP_SCRIPT_EXECUTION_FAILED = "Script execution failed";
	static const char* const MCP_SCRIPT_DEDICATED_CONTEXT = "Dedi server. Invalid VM context.";

	json Tool_ExecuteSquirrel(const json& args);
	json Tool_ExecuteConsoleCommand(const json& args);
	json Tool_GetGameState(const json& args);
	json Tool_GetConsoleLog(const json& args);
	json Tool_SearchScriptFunctions(const json& args);

	// A tool result with one text part.
	json MakeTextResult(const string& svText, const bool bIsError);

	// Maps "server", "client" and "ui" to a context; false for anything else.
	bool ParseScriptContext(const string& svContext, SQCONTEXT& context);

	// Starts what the tools need on the main thread (the map name snapshot
	// of 'get_game_state', the script error listener). Call once.
	void Tools_Init();
}

#endif // MCP_TOOLS_H
