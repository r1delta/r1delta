//=============================================================================//
//
// Purpose: Health of the selected route, independent of connection-time scoring.
//
//=============================================================================//
#ifndef NETWORKSYSTEM_P2P_P2P_ROUTE_MONITOR_H
#define NETWORKSYSTEM_P2P_P2P_ROUTE_MONITOR_H

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>

namespace p2p
{

class RouteMonitor
{
	using Clock = std::chrono::steady_clock;
	using Time = Clock::time_point;
	static constexpr auto kInterval = std::chrono::milliseconds(500);
	static constexpr auto kGrace = std::chrono::seconds(1);
	static constexpr auto kWindow = std::chrono::seconds(6);
	static constexpr int kCapacity = 12; // six seconds at 2 Hz
	static constexpr int kMinSamples = 6;

	struct Ping
	{
		Time sent{};
		std::uint64_t stamp = 0;
		double rttMs = -1.0;
	};

public:
	enum class Phase { Idle, Lobby, Gameplay, Signon };
	enum class Action { Wait, Probe, Silence, Loss, Stall };
	static constexpr auto kCooldown = std::chrono::seconds(60);

	struct Window
	{
		int total = 0;
		int answered = 0;
		double loss = 0.0;
		double medianMs = -1.0;
	};

	bool Active() const { return phase != Phase::Idle; }
	std::uint64_t ProbeStamp() const { return probes[(head + kCapacity - 1) % kCapacity].stamp; }

	void OnPong(std::uint64_t stamp, Time now)
	{
		for (int i = 0; i < count; ++i)
		{
			auto& ping = probes[i];
			if (ping.stamp == stamp && ping.rttMs < 0.0)
			{
				ping.rttMs = std::chrono::duration<double, std::milli>(now - ping.sent).count();
				lastPong = now;
				return;
			}
		}
	}

	Window Measure(Time now) const
	{
		Window window;
		double rtts[kCapacity];
		for (int i = 0; i < count; ++i)
		{
			const auto age = now - probes[i].sent;
			if (age < kGrace || age > kWindow)
				continue;
			++window.total;
			if (probes[i].rttMs >= 0.0)
				rtts[window.answered++] = probes[i].rttMs;
		}
		if (window.total)
			window.loss = static_cast<double>(window.total - window.answered) / window.total;
		if (window.answered)
		{
			std::sort(rtts, rtts + window.answered);
			window.medianMs = (rtts[(window.answered - 1) / 2] + rtts[window.answered / 2]) * 0.5;
		}
		return window;
	}

	Action Update(Time now, Phase current, int serverCount, int incomingSequence, float gameLoss,
		float configuredLoss, Time allowFailoverAfter, int signonState = 0)
	{
		// Level loads, paused frames and a suspended client are not packet loss.
		if (current == Phase::Idle)
		{
			phase = current;
			count = 0;
			return Action::Wait;
		}
		if (current != phase || serverCount != level || now - lastProbe > 3 * kInterval)
		{
			phase = current;
			level = serverCount;
			stage = signonState;
			lastProgress = lastPong = now;
			jointLossSince.reset();
			gameLossSince.reset();
			head = count = 0;
		}
		if (phase == Phase::Signon && signonState > stage)
		{
			stage = signonState;
			lastProgress = now;
		}
		if (incomingSequence != sequence)
		{
			sequence = incomingSequence;
			lastProgress = now;
		}
		const bool gameplay = phase == Phase::Gameplay;
		const bool severe = gameLoss >= 0.25f;
		const bool unplayable = gameplay && gameLoss >= 0.5f && gameLoss > configuredLoss;
		if (count && now - lastProbe < kInterval)
		{
			// Recovery between probes still breaks the corresponding streak.
			if (!severe)
				jointLossSince.reset();
			if (!unplayable)
				gameLossSince.reset();
			return Action::Wait;
		}

		if (phase == Phase::Signon)
		{
			// Control replies do not mean the netchannel is advancing signon.
			if (now >= allowFailoverAfter && now - lastProgress >= std::chrono::seconds(12))
				return Action::Stall;
		}
		else
		{
			// R1NX replies can be rate-limited independently of real game packets.
			// Never interrupt a flowing, playable netchannel for keepalives or RTT.
			const auto silence = std::chrono::seconds(gameplay ? 8 : 3);
			const auto sustained = std::chrono::seconds(gameplay ? 8 : 4);
			const bool silent = now - lastPong >= silence && now - lastProgress >= silence;
			const Window window = (silent || severe) && now >= allowFailoverAfter ? Measure(now) : Window{};
			const bool enough = window.total >= kMinSamples;
			if (enough && silent)
				return Action::Silence;

			// Moderate game loss needs corroboration. Count the independent
			// game-only streak separately so it cannot inherit earlier probe loss.
			const bool badProbes = window.loss > configuredLoss && (!gameplay || window.loss >= 0.5);
			if (Sustained(jointLossSince, enough && severe && badProbes, now, sustained))
				return Action::Loss;
			if (Sustained(gameLossSince, enough && unplayable, now, sustained))
				return Action::Loss;
		}

		lastProbe = now;
		probes[head] = { now, static_cast<std::uint64_t>(
			std::chrono::duration_cast<std::chrono::microseconds>(now.time_since_epoch()).count()), -1.0 };
		head = (head + 1) % kCapacity;
		if (count < kCapacity)
			++count;
		return Action::Probe;
	}

private:
	static bool Sustained(std::optional<Time>& since, bool losing, Time now, Clock::duration minimum)
	{
		if (!losing)
		{
			since.reset();
			return false;
		}
		if (!since)
			since = now;
		return now - *since >= minimum;
	}

	Phase phase = Phase::Idle;
	int level = 0;
	int stage = 0;
	int sequence = 0;
	Time lastProgress{}, lastPong{}, lastProbe{};
	std::optional<Time> jointLossSince, gameLossSince;
	Ping probes[kCapacity];
	int head = 0;
	int count = 0;
};

} // namespace p2p

#endif // NETWORKSYSTEM_P2P_P2P_ROUTE_MONITOR_H
