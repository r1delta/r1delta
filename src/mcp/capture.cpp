//=============================================================================//
//
// Purpose: Console output capture of the MCP server.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/logger.h"
#include "tier0/crash_report_context.h"
#include "mcp/capture.h"
#include <random>

namespace MCPServer
{
	static const char* const MCP_MARKER_START = "START";
	static const char* const MCP_MARKER_END = "END";

	// Last line of a truncated capture.
	static const char* const MCP_TRUNCATED_LINE = "[TRUNCATED DUE TO LENGTH]\n";

	// The text of marker lines; history never contains them.
	static const char* const MCP_MARKER_PREFIX = "[MCP-";

	constexpr int MCP_GUID_HEX_DIGITS = 32;

	//-----------------------------------------------------------------------------
	// Purpose: builds the text of a marker line
	//-----------------------------------------------------------------------------
	string MakeMarker(const char* const pszKind, const string& svGuid)
	{
		return string("[MCP-") + pszKind + ":" + svGuid + "]";
	}

	string MakeEchoCommand(const string& svMarker)
	{
		return "echo " + svMarker + "\n";
	}

	string AppendNewlineIfNeeded(const string& svCommand)
	{
		if (!svCommand.empty() && svCommand.back() == '\n')
			return svCommand;

		return svCommand + "\n";
	}

	string GenerateGUID()
	{
		std::random_device rd;
		std::mt19937 gen(rd());
		std::uniform_int_distribution<> dis(0, 15);

		static const char* const pszHex = "0123456789abcdef";
		string svGuid;

		for (int i = 0; i < MCP_GUID_HEX_DIGITS; i++)
		{
			if (i == 8 || i == 12 || i == 16 || i == 20)
				svGuid.push_back('-');

			svGuid.push_back(pszHex[dis(gen)]);
		}

		return svGuid;
	}

	ConsoleOutputCapture::ConsoleOutputCapture()
		: m_bCapturing(false), m_bTruncated(false), m_State(CaptureState::Idle), m_bSyncSeen(false)
	{
	}

	//-----------------------------------------------------------------------------
	// Purpose: arms a capture; it opens when the start marker line arrives
	//-----------------------------------------------------------------------------
	void ConsoleOutputCapture::StartCapture(const string& svGuid)
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		m_Guid = svGuid;
		m_Lines.clear();
		m_bTruncated = false;
		m_bCapturing = false;
		m_State = CaptureState::WaitingForStart;
		m_Cv.notify_all();
	}

	void ConsoleOutputCapture::StopCapture()
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		m_bCapturing = false;
		m_Guid.clear();
		m_State = CaptureState::Idle;
		m_Cv.notify_all();
	}

	//-----------------------------------------------------------------------------
	// Purpose: records one line in the history and, while a capture is open,
	//          in the capture
	// Input  : *pszLine - verbatim, no line break normalization
	//-----------------------------------------------------------------------------
	void ConsoleOutputCapture::AddLine(const char* const pszLine)
	{
		const string svLine(pszLine);
		std::lock_guard<std::mutex> lock(m_Mutex);

		if (!m_SyncNeedle.empty() && svLine.find(m_SyncNeedle) != string::npos)
		{
			m_bSyncSeen = true;
			m_Cv.notify_all();
			return;
		}

		if (svLine.find(MCP_MARKER_PREFIX) == string::npos)
		{
			m_History.push_back(svLine);

			while (m_History.size() > MCP_HISTORY_LINE_LIMIT)
				m_History.pop_front();
		}

		if (m_Guid.empty())
			return;

		if (svLine.find(MakeMarker(MCP_MARKER_START, m_Guid)) != string::npos)
		{
			m_bCapturing = true;
			m_State = CaptureState::Capturing;
			m_Cv.notify_all();
			return;
		}

		// The line the 'echo' command prints holds the marker alone; a line
		// that also names the command (a command echo) is part of the output.
		const bool bEndMarker = svLine.find(MakeMarker(MCP_MARKER_END, m_Guid)) != string::npos;
		const bool bNamesEcho = svLine.find("echo") != string::npos;

		if (bEndMarker && !bNamesEcho)
		{
			m_bCapturing = false;
			m_State = CaptureState::Completed;
			m_Cv.notify_all();
			return;
		}

		if (!m_bCapturing)
			return;

		if (m_Lines.size() < MCP_CAPTURE_LINE_LIMIT)
			m_Lines.push_back(svLine);

		if (m_Lines.size() >= MCP_CAPTURE_LINE_LIMIT && !m_bTruncated)
		{
			m_bTruncated = true;
			m_bCapturing = false;
			m_State = CaptureState::Completed;
			m_Lines.push_back(MCP_TRUNCATED_LINE);
			m_Cv.notify_all();
		}
	}

	vector<string> ConsoleOutputCapture::GetAndClear()
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		vector<string> vecLines;
		vecLines.swap(m_Lines);
		m_bTruncated = false;
		return vecLines;
	}

	vector<string> ConsoleOutputCapture::GetLastLines(size_t nCount)
	{
		std::lock_guard<std::mutex> lock(m_Mutex);

		if (m_History.empty() || nCount == 0)
			return {};

		if (nCount > m_History.size())
			nCount = m_History.size();

		return vector<string>(m_History.end() - static_cast<ptrdiff_t>(nCount), m_History.end());
	}

	bool ConsoleOutputCapture::WaitForCaptureComplete(const string& svGuid, const std::chrono::milliseconds timeout)
	{
		std::unique_lock<std::mutex> lock(m_Mutex);

		const bool bDone = m_Cv.wait_for(lock, timeout, [this, &svGuid]()
			{
				return m_Guid != svGuid || m_State == CaptureState::Completed;
			});

		return bDone && m_Guid == svGuid && m_State == CaptureState::Completed;
	}

	void ConsoleOutputCapture::ArmSync(const string& svNeedle)
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		m_SyncNeedle = svNeedle;
		m_bSyncSeen = false;
	}

	bool ConsoleOutputCapture::WaitForSync(const std::chrono::milliseconds timeout)
	{
		std::unique_lock<std::mutex> lock(m_Mutex);
		const bool bSeen = m_Cv.wait_for(lock, timeout, [this]() { return m_bSyncSeen; });
		m_SyncNeedle.clear();
		m_bSyncSeen = false;
		return bSeen;
	}

	ConsoleOutputCapture& GetOutputCapture()
	{
		static ConsoleOutputCapture s_Capture;
		return s_Capture;
	}

	//-----------------------------------------------------------------------------
	// Purpose: the logger's line callback. A crash handler that reaches it
	//          allocates inside a dying process; capture stops the moment the
	//          handler starts.
	//-----------------------------------------------------------------------------
	static void Capture_OnLogLine(const char* const pszLine)
	{
		if (IsCrashHandlerActive())
			return;

		GetOutputCapture().AddLine(pszLine);
	}

	void Capture_Init()
	{
		// The capture object has to exist before the first line arrives.
		GetOutputCapture();
		Logger_AddLineCallback(&Capture_OnLogLine);
	}
}
