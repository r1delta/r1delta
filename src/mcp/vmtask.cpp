//=============================================================================//
//
// Purpose: Runs MCP work on the engine's main thread.
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/cmd.h"
#include "mcp/vmtask.h"
#include <deque>
#include <future>

namespace MCPServer
{
	// Work to run on the main thread.
	struct VMTask_t
	{
		std::function<json()> m_Fn;
		std::promise<json> m_Promise;
	};

	static std::mutex s_VMTaskMutex;
	static std::deque<std::shared_ptr<VMTask_t>> s_VMTasks;

	// The thread that executed the command buffer last; the main thread.
	static std::atomic<DWORD> s_nEngineThreadId{ 0 };

	//-----------------------------------------------------------------------------
	// Purpose: runs every queued task, in order, on the calling (main) thread
	//-----------------------------------------------------------------------------
	void MCPResolveSQVMFrameTasksCommand(const CCommand& /*args*/)
	{
		s_nEngineThreadId.store(GetCurrentThreadId(), std::memory_order_release);

		std::deque<std::shared_ptr<VMTask_t>> tasks;
		{
			std::lock_guard<std::mutex> lock(s_VMTaskMutex);
			tasks.swap(s_VMTasks);
		}

		for (const std::shared_ptr<VMTask_t>& pTask : tasks)
		{
			try
			{
				pTask->m_Promise.set_value(pTask->m_Fn());
			}
			catch (...)
			{
				try
				{
					pTask->m_Promise.set_exception(std::current_exception());
				}
				catch (...)
				{
				}
			}
		}
	}

	//-----------------------------------------------------------------------------
	// Purpose: runs a function on the main thread and waits for its result
	// Input  : fn - 
	//          timeout - 
	// Output : the function's result
	//-----------------------------------------------------------------------------
	json RunOnVMThreadAndWait(std::function<json()> fn, const std::chrono::milliseconds timeout)
	{
		const DWORD nEngineThreadId = s_nEngineThreadId.load(std::memory_order_acquire);

		if (nEngineThreadId != 0 && nEngineThreadId == GetCurrentThreadId())
			return fn();

		const std::shared_ptr<VMTask_t> pTask = std::make_shared<VMTask_t>();
		pTask->m_Fn = std::move(fn);
		std::future<json> future = pTask->m_Promise.get_future();

		{
			std::lock_guard<std::mutex> lock(s_VMTaskMutex);
			s_VMTasks.push_back(pTask);
		}

		const string svCommand = string(MCP_FRAME_TASKS_COMMAND) + "\n";
		Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, svCommand.c_str());

		if (future.wait_for(timeout) != std::future_status::ready)
			throw std::runtime_error("Timed out waiting for VM task");

		return future.get();
	}
}
