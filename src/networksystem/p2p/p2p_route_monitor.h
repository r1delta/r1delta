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
	enum class Phase { Idle, Lobby, Gameplay };
	enum class Action { Wait, Probe, Silence, Loss };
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
		float configuredLoss, Time allowFailoverAfter)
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
			lastProgress = lastPong = now;
			highLossSince.reset();
			head = count = 0;
		}
		if (incomingSequence != sequence)
		{
			sequence = incomingSequence;
			lastProgress = now;
		}
		const bool gameLossSevere = gameLoss >= 0.25f;
		if (!gameLossSevere)
			highLossSince.reset();
		if (count && now - lastProbe < kInterval)
			return Action::Wait;

		// R1NX replies can be rate-limited independently of real game packets.
		// Never interrupt a flowing, playable netchannel for keepalives or RTT.
		const bool gameplay = phase == Phase::Gameplay;
		const auto silence = std::chrono::seconds(gameplay ? 8 : 3);
		const auto sustained = std::chrono::seconds(gameplay ? 8 : 4);
		const bool silent = now - lastPong >= silence && now - lastProgress >= silence;
		const Window window = (silent || gameLossSevere) && now >= allowFailoverAfter ? Measure(now) : Window{};
		const bool enough = window.total >= kMinSamples;
		if (enough && silent)
			return Action::Silence;

		// Archived low thresholds must not turn a single missed PONG into a
		// gameplay reconnect. Require severe loss on both independent streams.
		if (enough && gameLossSevere && window.loss > configuredLoss && (!gameplay || window.loss >= 0.5))
		{
			if (!highLossSince)
				highLossSince = now;
			if (now - *highLossSince >= sustained)
				return Action::Loss;
		}
		else
			highLossSince.reset();

		lastProbe = now;
		probes[head] = { now, static_cast<std::uint64_t>(
			std::chrono::duration_cast<std::chrono::microseconds>(now.time_since_epoch()).count()), -1.0 };
		head = (head + 1) % kCapacity;
		if (count < kCapacity)
			++count;
		return Action::Probe;
	}

private:
	Phase phase = Phase::Idle;
	int level = 0;
	int sequence = 0;
	Time lastProgress{}, lastPong{}, lastProbe{};
	std::optional<Time> highLossSince;
	Ping probes[kCapacity];
	int head = 0;
	int count = 0;
};

} // namespace p2p

#endif // NETWORKSYSTEM_P2P_P2P_ROUTE_MONITOR_H
