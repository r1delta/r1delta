//=============================================================================//
//
// Purpose: Runs MCP work on the engine's main thread.
//
// The HTTP threads never call into the engine. Work that has to run on the
// main thread is queued here, and the hidden console command
// 'mcp_resolve_sqvm_frame_tasks' (queued in the command buffer behind the
// capture markers, so output order is kept) runs it.
//
//=============================================================================//
#ifndef MCP_VMTASK_H
#define MCP_VMTASK_H
#include <chrono>
#include "mcp/json.h"

class CCommand;

namespace MCPServer
{
	// How long a caller waits for the main thread to run its task.
	constexpr std::chrono::milliseconds MCP_VM_TASK_TIMEOUT(2000);

	// Name of the hidden command that runs the queued tasks.
	static const char* const MCP_FRAME_TASKS_COMMAND = "mcp_resolve_sqvm_frame_tasks";

	// Runs the queued tasks; the callback of MCP_FRAME_TASKS_COMMAND, on the
	// thread that executes the command buffer.
	void MCPResolveSQVMFrameTasksCommand(const CCommand& args);

	// Runs 'fn' on the main thread and returns its result; any exception it
	// throws is rethrown here. Called on the main thread it runs 'fn' at
	// once. Throws std::runtime_error("Timed out waiting for VM task") when
	// the main thread did not run the task in time; the task stays queued
	// and runs later with nobody reading its result.
	json RunOnVMThreadAndWait(std::function<json()> fn, const std::chrono::milliseconds timeout = MCP_VM_TASK_TIMEOUT);
}

#endif // MCP_VMTASK_H
