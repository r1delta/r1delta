// Lighting inputs present in Titanfall 2 entity partitions, not BSP lumps.
#pragma once

#include "tier0/platform.h"
#include <string>
#include <string_view>
#include <vector>

namespace rtech::bsp {

struct EntityLightEnvironment
{
	int defaultEnvironment = -1; // Guess unless exactly one environment has no volume.
	size_t environmentCount = 0;
	size_t defaultCount = 0;
	std::string volumeNames; // Sorted '*n,*n' list; empty when no volume names an index.
};

// Tolerant entity tokenization; malformed indices do not name environments.
// Missing source partitions are distinguished by the caller, not this parser.
EntityLightEnvironment ParseLightEnvironment(std::string_view text);

// Flat xyz triples, in source entity order, for prop_dynamic,
// prop_dynamic_override and prop_physics origins understood by sscanf.
std::vector<float> ParseDynamicShadowCasters(std::string_view text);

} // namespace rtech::bsp
