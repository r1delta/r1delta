#pragma once

#include <algorithm>
#include <span>
#include <vector>

namespace model_sequence_order
{
// The wire carries sequence numbers, not names. An addon can extend a shared
// animation library with $includemodel, inserting groups in the middle of the
// depth-first traversal. Keep base sequences first, including when a label is
// shared by an addon and a later base group. Leave the actual groups in place:
// animation, bone and pose mappings still refer to their original group IDs.
template<class Sequence, class Group, class IsBaseGroup>
void OrderModelSequences(std::span<Sequence> sequences, std::span<Group> groups,
	std::span<unsigned short> autoplay, IsBaseGroup isBaseGroup)
{
	if (groups.size() < 3 || sequences.empty() || !isBaseGroup(groups.front()))
		return;

	const auto firstExtra = std::find_if_not(groups.begin() + 1, groups.end(), isBaseGroup);
	if (std::find_if(firstExtra, groups.end(), isBaseGroup) == groups.end())
		return; // No extension, or already appended after all base groups.

	// masterSeq is the native local-to-global mapping. Replaying it also
	// handles duplicate labels and replacements of STUDIO_OVERRIDE entries.
	std::vector<int> remap(sequences.size(), -1);
	int next = 0;
	for (const auto& group : groups)
	{
		if (!isBaseGroup(group))
			continue;
		for (const int index : group.masterSeq)
		{
			if (remap[index] == -1)
				remap[index] = next++;
		}
	}
	for (int& index : remap)
	{
		if (index == -1)
			index = next++;
	}

	for (auto& group : groups)
	{
		for (int& index : group.masterSeq)
			index = remap[index];
	}
	for (auto& index : autoplay)
		index = static_cast<unsigned short>(remap[index]);
	std::sort(autoplay.begin(), autoplay.end());

	// Apply the permutation in place; no second copy of the sequence table.
	for (int i = 0; i < next; ++i)
	{
		while (remap[i] != i)
		{
			const int dest = remap[i];
			std::swap(sequences[i], sequences[dest]);
			std::swap(remap[i], remap[dest]);
		}
	}
}
}
