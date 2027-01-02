#include "rendering_tests.h"
#include "datacache/model_sequence_order.h"

#include <cstdio>
#include <numeric>

namespace
{
struct SequenceGroup_t
{
	bool base;
	std::vector<int> masterSeq;
};

void Order(std::vector<int>& sequences, std::vector<SequenceGroup_t>& groups, std::vector<unsigned short>& autoplay)
{
	model_sequence_order::OrderModelSequences(std::span(sequences), std::span(groups), autoplay,
		[](const SequenceGroup_t& group) { return group.base; });
}
}

int RunModelSequenceOrderTests()
{
	// Corporate's Spectre: an extended human pose library precedes the
	// skits, workspace and Spectre groups. One of 49 extra labels is shared.
	std::vector<int> sequences(1574 + 48);
	std::iota(sequences.begin(), sequences.end(), 0);
	std::vector<SequenceGroup_t> groups = {{true, {}}, {true, {}}, {false, {747}}, {true, {}}};
	for (int i : sequences)
		groups[i < 1244 ? 1 : i < 1292 ? 2 : 3].masterSeq.push_back(i);
	std::vector<unsigned short> autoplay{1244, 1597};
	Order(sequences, groups, autoplay);
	if (sequences[1549] != 1597 || sequences[1501] != 1549 || sequences[1574] != 1244 ||
		groups[3].masterSeq[1597 - 1292] != 1549 || groups[2].masterSeq[0] != 747 ||
		groups[2].masterSeq[1] != 1574 || autoplay != std::vector<unsigned short>{1549, 1574})
	{
		std::printf("FAILED: Corporate rack idle, addon aliases or autoplay mapped to wrong sequence\n");
		return 1;
	}

	// Two insertions, including a label also defined in a later stock group.
	sequences = {10, 20, 30, 40, 50, 60};
	groups = {{true, {0}}, {false, {1, 2}}, {true, {3, 2}}, {false, {4}}, {true, {5}}};
	autoplay.clear();
	Order(sequences, groups, autoplay);
	if (sequences != std::vector<int>{10, 40, 30, 60, 20, 50} ||
		groups[1].masterSeq != std::vector<int>{4, 2} || groups[2].masterSeq != std::vector<int>{1, 2})
	{
		std::printf("FAILED: interleaved sequence groups lost their order or shared label\n");
		return 1;
	}

	// A custom model owns its own ordering, including its stock dependencies.
	groups = {{false, {0}}, {false, {1, 2}}, {true, {3, 4, 5}}};
	Order(sequences, groups, autoplay);
	if (sequences[1] != 40 || groups[2].masterSeq.front() != 3)
	{
		std::printf("FAILED: custom model's authored sequence order changed\n");
		return 1;
	}
	std::printf("ok: stock and extended virtual model sequences\n");
	return 0;
}
