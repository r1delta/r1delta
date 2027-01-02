//=============================================================================//
//
// Purpose: Thread-safe pause and drain gate for asynchronous sound stream
//          decode jobs so the engine's stream buffer cannot be freed while a
//          worker writes to it, and no worker can start while the buffer is
//          torn down or reinitializing.
//
//=============================================================================//
#ifndef SOUND_STREAM_GATE_H
#define SOUND_STREAM_GATE_H

#include <atomic>
#include <cassert>
#include <condition_variable>
#include <mutex>

class CSoundStreamGate
{
public:
	class CScopedPause
	{
	public:
		explicit CScopedPause(CSoundStreamGate& gate)
			: m_Gate(gate)
		{
			m_Gate.BeginPauseAndDrain();
		}

		~CScopedPause()
		{
			m_Gate.EndPause();
		}

		CScopedPause(const CScopedPause&) = delete;
		CScopedPause& operator=(const CScopedPause&) = delete;

	private:
		CSoundStreamGate& m_Gate;
	};

	class CScopedJob
	{
	public:
		explicit CScopedJob(CSoundStreamGate& gate, const bool bAdopt = true)
			: m_pGate(bAdopt ? &gate : nullptr)
		{
		}

		~CScopedJob()
		{
			if (m_pGate)
				m_pGate->EndJob();
		}

		void Release()
		{
			m_pGate = nullptr;
		}

		CScopedJob(const CScopedJob&) = delete;
		CScopedJob& operator=(const CScopedJob&) = delete;

	private:
		CSoundStreamGate* m_pGate;
	};

	// Enters an active stream decode job if the gate is open. Returns false
	// while a teardown or rebuild pause is active, including re-entrant calls
	// on the thread that holds the pause.
	bool TryBeginJob()
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		if (m_nPauseDepth > 0)
			return false;

		++m_nActiveJobs;
		return true;
	}

	// Marks one accepted stream decode job complete and wakes any waiting
	// teardown once the last job exits.
	void EndJob()
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		assert(m_nActiveJobs > 0);
		--m_nActiveJobs;
		if (m_nActiveJobs == 0)
			m_IdleCv.notify_all();
	}

	// Blocks new stream jobs and waits until every previously accepted job has
	// finished. Supports nested pauses; the gate stays closed until every
	// BeginPauseAndDrain call is matched by EndPause.
	void BeginPauseAndDrain()
	{
		std::unique_lock<std::mutex> lock(m_Mutex);
		++m_nPauseDepth;
		m_nPauseDepthAtomic.store(m_nPauseDepth, std::memory_order_release);
		m_IdleCv.wait(lock, [this] { return m_nActiveJobs == 0; });
	}

	void EndPause()
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		assert(m_nPauseDepth > 0);
		--m_nPauseDepth;
		m_nPauseDepthAtomic.store(m_nPauseDepth, std::memory_order_release);
	}

	bool IsPaused() const
	{
		return m_nPauseDepthAtomic.load(std::memory_order_acquire) > 0;
	}

	int ActiveJobs() const
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		return m_nActiveJobs;
	}

private:
	mutable std::mutex m_Mutex;
	std::condition_variable m_IdleCv;
	int m_nPauseDepth = 0;
	int m_nActiveJobs = 0;
	std::atomic<int> m_nPauseDepthAtomic{ 0 };
};

#endif // SOUND_STREAM_GATE_H
