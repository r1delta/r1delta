//=============================================================================//
//
// Purpose: Console output capture of the MCP server.
//
// Every log line the SDK writes (engine console output, script prints, SDK
// log lines; fed through Logger_AddLineCallback) is recorded in a history
// ring that 'get_console_log' reads. A tool call that wants the output of
// its work brackets the work with two 'echo' commands carrying a GUID; the
// lines between the markers are what the call returns. Documented in
// docs/re/mcp.md.
//
//=============================================================================//
#ifndef MCP_CAPTURE_H
#define MCP_CAPTURE_H

#include "tier0/platform.h"
#include <chrono>
#include <condition_variable>
#include <deque>

namespace MCPServer
{
	// Captured lines of one call; one more is appended on overflow.
	constexpr size_t MCP_CAPTURE_LINE_LIMIT = 500;

	// How long a call waits for its end marker.
	constexpr std::chrono::milliseconds MCP_CAPTURE_WAIT_TIMEOUT(10000);

	// Lines kept for 'get_console_log', and how many it returns.
	constexpr size_t MCP_HISTORY_LINE_LIMIT = 2000;
	constexpr size_t MCP_CONSOLE_LOG_DEFAULT_LINES = 50;

	// Text a start or end marker line contains: "[MCP-START:<guid>]".
	string MakeMarker(const char* const pszKind, const string& svGuid);

	// "echo <marker>\n"
	string MakeEchoCommand(const string& svMarker);

	// The command with a line break appended unless it ends in one.
	string AppendNewlineIfNeeded(const string& svCommand);

	// 8-4-4-4-12 lowercase hex digits from a random device.
	string GenerateGUID();

	class ConsoleOutputCapture
	{
	public:
		enum class CaptureState
		{
			Idle,
			WaitingForStart,
			Capturing,
			Completed
		};

		ConsoleOutputCapture();

		void StartCapture(const string& svGuid);
		void StopCapture();

		// One log line (or piece of one). Thread safe; never logs.
		void AddLine(const char* const pszLine);

		// Lines captured since StartCapture; clears them.
		vector<string> GetAndClear();

		// The newest 'nCount' lines of the history, oldest first.
		vector<string> GetLastLines(size_t nCount);

		// True when the end marker of the capture arrived.
		bool WaitForCaptureComplete(const string& svGuid, const std::chrono::milliseconds timeout);

		// Waits for a line that contains 'svNeedle' (a marker a script printed
		// to prove it ran). The line is kept out of the capture and the
		// history. Arm before the line can be printed.
		void ArmSync(const string& svNeedle);
		bool WaitForSync(const std::chrono::milliseconds timeout);

	private:
		string m_Guid;
		vector<string> m_Lines;
		std::deque<string> m_History;
		std::mutex m_Mutex;
		std::condition_variable m_Cv;
		bool m_bCapturing;
		bool m_bTruncated;
		CaptureState m_State;
		string m_SyncNeedle;
		bool m_bSyncSeen;
	};

	ConsoleOutputCapture& GetOutputCapture();

	// Starts the capture of the process's log lines: registers with the
	// logger. Call once.
	void Capture_Init();
}

#endif // MCP_CAPTURE_H
