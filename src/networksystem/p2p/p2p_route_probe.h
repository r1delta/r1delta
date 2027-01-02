// Measure delivery of pre-connect probe bursts and rank answered paths.
#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <utility>

namespace p2p
{
enum class RoutePriority { Forced, Healthy, Retrying, Lossy };
using RouteRank = std::pair<RoutePriority, double>;

struct RouteMeasurement
{
	int sent = 0;
	int answers = 0;
	int setup = 0;
	size_t receivedBytes = 0;
	double p50 = 0;
	double p90 = 0;

	double Loss() const { return sent ? static_cast<double>(sent - answers) / sent : 1.0; }

	bool Healthy(float maxLoss) const
	{
		constexpr int minAnswers = 5;
		constexpr int minLateAnswers = 3;
		return answers >= (sent + setup < minAnswers ? minLateAnswers : minAnswers) && Loss() <= maxLoss;
	}

	RouteRank Rank(float maxLoss, double transportCost, bool forced, bool retrying) const
	{
		constexpr double lossWeightMs = 800.0;
		RoutePriority priority = RoutePriority::Lossy;
		if (forced)
			priority = RoutePriority::Forced;
		else if (Healthy(maxLoss))
			priority = retrying ? RoutePriority::Retrying : RoutePriority::Healthy;
		return { priority, (p50 + p90) * 0.5 + Loss() * lossWeightMs + transportCost };
	}
};

class RouteProbe
{
public:
	static constexpr int kBurst = 2;
	static constexpr int kMaxSamples = 32 * kBurst;

	bool Full() const { return count == kMaxSamples; }

	// Each packet needs its own identifier even within a single clock tick.
	std::uint64_t RecordBurst(std::uint64_t nowUs)
	{
		if (count)
			nowUs = std::max(nowUs, samples[count - 1].stamp + 1);
		for (int i = 0; i < kBurst; ++i)
			samples[count++].stamp = nowUs + i;
		return nowUs;
	}

	bool Answer(std::uint64_t stamp, double rtt, size_t bytes)
	{
		for (int i = count - 1; i >= 0; --i)
		{
			auto& sample = samples[i];
			if (sample.stamp != stamp)
				continue;
			if (sample.bytes)
				return false;
			sample.bytes = bytes;
			sample.rtt = rtt;
			return true;
		}
		return false;
	}

	RouteMeasurement Measure(bool punch) const
	{
		RouteMeasurement result;
		double sorted[kMaxSamples];
		// Rendezvous and the first UDP probes race. Only forgive a short
		// unanswered prefix, never losses after the first delivered packet.
		constexpr auto setupUs = std::chrono::microseconds(std::chrono::milliseconds(250)).count();
		for (int i = 0; i < count; ++i)
		{
			const auto& sample = samples[i];
			if (sample.bytes)
			{
				result.receivedBytes += sample.bytes;
				sorted[result.answers++] = sample.rtt;
			}
			else if (punch && !result.answers && sample.stamp - samples[0].stamp < setupUs)
				++result.setup;
		}
		if (!result.answers)
			result.setup = 0;
		result.sent = count - result.setup;
		if (result.answers)
		{
			std::sort(sorted, sorted + result.answers);
			result.p50 = Percentile(sorted, result.answers, 0.50);
			result.p90 = Percentile(sorted, result.answers, 0.90);
		}
		return result;
	}

private:
	static double Percentile(const double* sorted, int n, double q)
	{
		const double pos = q * (n - 1);
		const int lo = static_cast<int>(pos);
		const int hi = std::min(lo + 1, n - 1);
		return sorted[lo] + (pos - lo) * (sorted[hi] - sorted[lo]);
	}

	struct Sample
	{
		std::uint64_t stamp = 0;
		double rtt = 0;
		size_t bytes = 0;
	};
	Sample samples[kMaxSamples];
	int count = 0;
};
} // namespace p2p
