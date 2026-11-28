//===========================================================================//
//
// Purpose: Lighting inputs of the bspdown conversion that only the entity
//          text of a Titanfall 2 map holds.
//
// Default light environment (bspdown Options::lightEnvironment, rule 20a):
// Titanfall 2 compiles one sky ambient (type 5) and one sun (type 3) world
// light per light_environment entity, in "lightEnvironmentIndex" "*<n>"
// order. A light_environment_volume names the environment used inside its
// brush; the environment no volume names lights the rest of the map. TFO has
// exactly one ambient/sun pair, so the converter keeps that default one.
//   mp_glitch:   volume -> *0 (skybox room dummy), default *1
//   sp_training: volumes -> *1 (pod room), *2 (garden copy), default *0
// The light records alone cannot tell *0 of sp_training from a dummy
// (docs/R2_LIGHTING.md).
//
//===========================================================================//
#include "rtech/bsp/bsp_entity_lighting.h"

#include <cctype>
#include <cstdio>
#include <set>
#include <utility>

namespace rtech::bsp {

//-----------------------------------------------------------------------------
// Purpose: the next quoted token or brace of an entity text; false at the end
//-----------------------------------------------------------------------------
static bool R2Lighting_NextToken(const std::string_view svText, size_t& nPos, std::string_view& svToken)
{
	while (nPos < svText.size() && (isspace(static_cast<unsigned char>(svText[nPos])) != 0))
		++nPos;
	if (nPos >= svText.size())
		return false;

	const char c = svText[nPos];
	if (c == '{' || c == '}')
	{
		svToken = svText.substr(nPos++, 1);
		return true;
	}
	if (c == '"')
	{
		const size_t nEnd = svText.find('"', nPos + 1);
		if (nEnd == std::string_view::npos)
			return false;
		svToken = svText.substr(nPos + 1, nEnd - nPos - 1);
		nPos = nEnd + 1;
		return true;
	}

	// Bare word (the "ENTITIES01" header).
	const size_t nStart = nPos;
	while (nPos < svText.size() && isspace(static_cast<unsigned char>(svText[nPos])) == 0)
		++nPos;
	svToken = svText.substr(nStart, nPos - nStart);
	return true;
}

// "*<n>" -> n, -1 when malformed.
static int R2Lighting_ParseIndex(const std::string_view svValue)
{
	if (svValue.size() < 2 || svValue[0] != '*')
		return -1;
	int nIndex = 0;
	for (size_t i = 1; i < svValue.size(); ++i)
	{
		if (svValue[i] < '0' || svValue[i] > '9' || nIndex > 1000)
			return -1;
		nIndex = nIndex * 10 + (svValue[i] - '0');
	}
	return nIndex;
}

EntityLightEnvironment ParseLightEnvironment(const std::string_view svText)
{
	std::set<int> environments, volumes;
	size_t nPos = 0;
	std::string_view svToken;
	while (R2Lighting_NextToken(svText, nPos, svToken))
	{
		if (svToken != "{")
			continue;

		std::string_view svClass;
		int nIndex = -1;
		std::string_view svKey;
		while (R2Lighting_NextToken(svText, nPos, svKey) && svKey != "}")
		{
			std::string_view svValue;
			if (!R2Lighting_NextToken(svText, nPos, svValue))
				break;
			if (svKey == "classname")
				svClass = svValue;
			else if (svKey == "lightEnvironmentIndex")
				nIndex = R2Lighting_ParseIndex(svValue);
		}
		if (nIndex < 0)
			continue;
		if (svClass == "light_environment")
			environments.insert(nIndex);
		else if (svClass == "light_environment_volume")
			volumes.insert(nIndex);
	}

	std::string svVolumes;
	for (const int nVolume : volumes)
		svVolumes += (svVolumes.empty() ? "*" : ",*") + std::to_string(nVolume);

	std::vector<int> defaults;
	for (const int nEnvironment : environments)
		if (!volumes.count(nEnvironment))
			defaults.push_back(nEnvironment);

	EntityLightEnvironment result;
	result.environmentCount = environments.size();
	result.defaultCount = defaults.size();
	result.volumeNames = std::move(svVolumes);
	if (defaults.size() == 1)
		result.defaultEnvironment = defaults[0];
	return result;
}

std::vector<float> ParseDynamicShadowCasters(const std::string_view svText)
{
	std::vector<float> casters;
	size_t nPos = 0;
	std::string_view svToken;
	while (R2Lighting_NextToken(svText, nPos, svToken))
	{
		if (svToken != "{")
			continue;

		std::string_view svClass, svOrigin;
		std::string_view svKey;
		while (R2Lighting_NextToken(svText, nPos, svKey) && svKey != "}")
		{
			std::string_view svValue;
			if (!R2Lighting_NextToken(svText, nPos, svValue))
				break;
			if (svKey == "classname")
				svClass = svValue;
			else if (svKey == "origin")
				svOrigin = svValue;
		}
		if (svClass != "prop_dynamic" && svClass != "prop_dynamic_override" && svClass != "prop_physics")
			continue;

		float flOrigin[3];
		const std::string svCopy(svOrigin);
		if (sscanf_s(svCopy.c_str(), "%f %f %f", &flOrigin[0], &flOrigin[1], &flOrigin[2]) == 3)
			casters.insert(casters.end(), flOrigin, flOrigin + 3);
	}
	return casters;
}

} // namespace rtech::bsp
