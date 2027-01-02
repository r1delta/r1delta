//=============================================================================//
//
// Purpose: Unit tests for CSoundStreamGate pause, drain, nesting, re-entrancy
//          rejection, and concurrent producer/teardown buffer lifetime safety.
//
//=============================================================================//
#include "core/stdafx.h"
#include "game_tests.h"
#include "codecs/sound_stream_gate.h"

#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

namespace
{
constexpr int STRESS_PRODUCER_THREADS = 4;
constexpr int STRESS_REBUILD_CYCLES = 200;
constexpr int STRESS_BUFFER_WORDS = 256;

void TestBasicDrainAndReentrantRejection()
{
	CSoundStreamGate gate;
	Check(!gate.IsPaused(), "gate starts open");
	Check(gate.ActiveJobs() == 0, "gate starts with zero active jobs");

	Check(gate.TryBeginJob(), "TryBeginJob succeeds while open");
	Check(gate.ActiveJobs() == 1, "active job count increments");

	std::atomic<bool> bDrainEntered{ false };
	std::atomic<bool> bDrainFinished{ false };

	std::thread drainer([&]
	{
		bDrainEntered.store(true, std::memory_order_release);
		CSoundStreamGate::CScopedPause pause(gate);
		bDrainFinished.store(true, std::memory_order_release);

		// Re-entrant submission on the pausing thread must be rejected.
		Check(gate.IsPaused(), "gate reports paused inside CScopedPause");
		Check(!gate.TryBeginJob(), "re-entrant TryBeginJob rejected while paused");
	});

	// Wait until the drainer has incremented pause depth and blocked on active job.
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
	while (!gate.IsPaused() && std::chrono::steady_clock::now() < deadline)
		std::this_thread::yield();

	Check(bDrainEntered.load(std::memory_order_acquire) && gate.IsPaused(),
		"drainer closed gate before waiting");
	Check(!bDrainFinished.load(std::memory_order_acquire),
		"drainer stays blocked while active job is running");
	Check(!gate.TryBeginJob(),
		"new job rejected while drainer waits on existing job");

	gate.EndJob();
	drainer.join();

	Check(bDrainFinished.load(std::memory_order_acquire),
		"drainer unblocked after active job ended");
	Check(!gate.IsPaused(), "gate reopens after CScopedPause exits");
	Check(gate.ActiveJobs() == 0, "active job count back to zero");

	Check(gate.TryBeginJob(), "TryBeginJob succeeds again after pause ends");
	gate.EndJob();
}

void TestNestedPauseKeepsGateClosed()
{
	CSoundStreamGate gate;

	{
		CSoundStreamGate::CScopedPause outer(gate);
		Check(gate.IsPaused(), "outer pause closes gate");

		{
			CSoundStreamGate::CScopedPause inner(gate);
			Check(gate.IsPaused(), "inner pause keeps gate closed");
			Check(!gate.TryBeginJob(), "TryBeginJob rejected under nested pause");
		}

		// Leaving S_DrainAndFree's inner pause must not reopen before S_LoadSoundCache.
		Check(gate.IsPaused(), "gate remains closed after inner pause exits");
		Check(!gate.TryBeginJob(), "TryBeginJob still rejected while outer pause active");
	}

	Check(!gate.IsPaused(), "gate reopens once outermost pause exits");
	Check(gate.TryBeginJob(), "TryBeginJob succeeds once all pauses exit");
	gate.EndJob();
}

void TestScopedJobReleaseAndDestruction()
{
	CSoundStreamGate gate;
	Check(gate.TryBeginJob(), "TryBeginJob succeeds for scoped guard test");

	{
		CSoundStreamGate::CScopedJob transferred(gate);
		transferred.Release();
	}
	Check(gate.ActiveJobs() == 1, "Released CScopedJob does not end job");

	{
		CSoundStreamGate::CScopedJob owned(gate);
	}
	Check(gate.ActiveJobs() == 0, "Owned CScopedJob ends job on destruction");
}

void TestConcurrentRebuildBufferLifetime()
{
	CSoundStreamGate gate;
	std::atomic<bool> bStop{ false };
	std::atomic<int> nCompletedJobs{ 0 };
	std::atomic<int> nRejectedJobs{ 0 };
	std::atomic<int> nUseAfterFreeWrites{ 0 };

	// Simulated 192 MiB stream buffer: freed/nulled during every rebuild pause.
	std::atomic<std::vector<int>*> pStreamBuffer{ new std::vector<int>(STRESS_BUFFER_WORDS, 0) };

	std::vector<std::thread> producers;
	producers.reserve(STRESS_PRODUCER_THREADS);
	for (int i = 0; i < STRESS_PRODUCER_THREADS; ++i)
	{
		producers.emplace_back([&, i]
		{
			while (!bStop.load(std::memory_order_acquire))
			{
				if (!gate.TryBeginJob())
				{
					nRejectedJobs.fetch_add(1, std::memory_order_relaxed);
					std::this_thread::yield();
					continue;
				}

				CSoundStreamGate::CScopedJob jobGuard(gate);
				std::vector<int>* const pBuf = pStreamBuffer.load(std::memory_order_acquire);
				if (!pBuf)
				{
					nUseAfterFreeWrites.fetch_add(1, std::memory_order_relaxed);
					continue;
				}

				// Write into the thread's slice of the stream buffer.
				const size_t nSlot = static_cast<size_t>(i);
				(*pBuf)[nSlot] = i + 1;
				nCompletedJobs.fetch_add(1, std::memory_order_relaxed);
			}
		});
	}

	for (int cycle = 0; cycle < STRESS_REBUILD_CYCLES; ++cycle)
	{
		std::this_thread::yield();

		CSoundStreamGate::CScopedPause rebuildPause(gate);
		// Every active worker must have exited before we free the buffer.
		std::vector<int>* const pOld = pStreamBuffer.exchange(nullptr, std::memory_order_acq_rel);
		delete pOld;

		// Simulate S_Init window where buffer is null and re-entrancy may fire.
		Check(!gate.TryBeginJob(), "re-entrant job rejected during null-buffer window");

		// Simulate S_LoadSoundCache reallocating the stream buffer.
		pStreamBuffer.store(new std::vector<int>(STRESS_BUFFER_WORDS, 0), std::memory_order_release);
	}

	bStop.store(true, std::memory_order_release);
	for (std::thread& t : producers)
		t.join();

	delete pStreamBuffer.exchange(nullptr, std::memory_order_acq_rel);

	Check(nUseAfterFreeWrites.load() == 0, "zero writes observed null/freed stream buffer across rebuilds");
	Check(nCompletedJobs.load() > 0, "producers completed stream jobs between rebuilds");
	Check(nRejectedJobs.load() > 0, "producers observed pause rejections during rebuilds");
	Check(gate.ActiveJobs() == 0 && !gate.IsPaused(), "gate clean after concurrent stress");
}
} // namespace

void SoundStreamGate_RunTests()
{
	TestBasicDrainAndReentrantRejection();
	TestNestedPauseKeepsGateClosed();
	TestScopedJobReleaseAndDestruction();
	TestConcurrentRebuildBufferLifetime();
}
