//=============================================================================//
//
// Purpose: engine independent half of the dynamic weapon registration: the
//          scripts/weapon_manifest.txt grammar, the class name rules and the
//          roster token (docs/re/dynamic_weapons.md). Kept apart from
//          dynamic_weapons.cpp so tests/game can run it without the game.
//
// Origin: R1Delta shared/dynamic_weapons_manifest.{h,cpp} (final state).
//
//=============================================================================//
#ifndef DYNAMIC_WEAPONS_MANIFEST_H
#define DYNAMIC_WEAPONS_MANIFEST_H

#include "tier0/platform.h"
#include <cctype>
#include <cstring>
#include <string>
#include <vector>

namespace DynamicWeaponsManifest {

// Longest weapon class name: the engine's class map keeps names in char[40].
constexpr size_t MaxClassNameLength = 39;

struct ParseResult
{
	bool ok = false;
	std::vector<std::string> names; // sorted, unique, lower case class names
	std::string error;              // set when !ok
};

// Normalizes one manifest entry to a weapon class name: a folder and an
// extension are dropped ("scripts/weapons/Mp_Weapon_X.txt" -> "mp_weapon_x"),
// the name is lower cased and may only contain [a-z0-9_].
bool NormalizeClassName(const std::string& entry, std::string& name, std::string& error);

// Grammar: `rootkey { "file" "<weapon>" ... }`, bare or quoted tokens, `//`
// line comments. Anything else is an error, so a typo in a mod never drops a
// weapon without a word. An empty weapon list is an error.
ParseResult Parse(const std::string& text);

// "<count>:<fnv1a64 hex>" of the sorted names: the same on every machine that
// mounts the same manifest. Clients send it to the server in the
// delta_weapon_roster userinfo.
std::string MakeRosterToken(const std::vector<std::string>& names);

// The classes of a roster that travel under a network weapon ID of their own:
// the sorted names without the ones every TFO module registers natively
// ('stockNames', which keep their native IDs 1..stockCount). The class at
// index i travels as ID stockCount + 1 + i.
// Every process that mounts the same manifest (equal roster tokens) derives
// the same order, whatever order its registry learnt the classes in; it is
// also the order R1Delta 5.0.8 registered a startup manifest in, so its
// registry indices are these IDs.
std::vector<std::string> NetworkOrder(const std::vector<std::string>& names, const char* const* stockNames, size_t stockCount);

// Parsed server and client roster tokens from a connect rejection reason.
struct RejectTokens
{
	std::string serverToken;
	std::string clientToken;
};

inline bool IsRejectTokenChar(const unsigned char c)
{
	return std::isalnum(c) != 0 || c == ':' || c == '_';
}

inline bool IsRejectTokenShape(const std::string& svToken)
{
	return svToken == "none" || svToken == "invalid" || svToken.find(':') != std::string::npos;
}

inline bool ReadRejectTokenAfter(const char* const pszText, const char* const pszKey, std::string& svToken, const char** ppszAfter = nullptr)
{
	if (!pszText || !pszKey)
		return false;

	const char* const pszFound = std::strstr(pszText, pszKey);
	if (!pszFound)
		return false;

	const char* const pszToken = pszFound + std::strlen(pszKey);
	const char* pszEnd = pszToken;
	while (*pszEnd && IsRejectTokenChar(static_cast<unsigned char>(*pszEnd)))
		++pszEnd;

	if (pszEnd == pszToken)
		return false;

	svToken.assign(pszToken, pszEnd);
	if (ppszAfter)
		*ppszAfter = pszEnd;
	return true;
}

// Parses both the current "Weapon roster mismatch: server=<tok> client=<tok>"
// and legacy v5.1.3 "Weapon manifest mismatch: ... (server <tok>, you <tok>)"
// rejection formats. Rejects an "invalid" server token.
inline bool ParseRejectReason(const char* const pszReason, RejectTokens& out)
{
	out = RejectTokens{};
	if (!pszReason)
		return false;

	if (!std::strstr(pszReason, "Weapon roster mismatch")
		&& !std::strstr(pszReason, "Weapon manifest mismatch"))
	{
		return false;
	}

	std::string svServer;
	std::string svClient;
	bool bParsed = ReadRejectTokenAfter(pszReason, "server=", svServer)
		&& ReadRejectTokenAfter(pszReason, "client=", svClient);

	if (!bParsed)
	{
		const char* pszAfterServer = nullptr;
		if (ReadRejectTokenAfter(pszReason, "(server ", svServer, &pszAfterServer)
			&& ReadRejectTokenAfter(pszAfterServer, ", you ", svClient))
		{
			bParsed = true;
		}
	}

	if (!bParsed)
	{
		for (const char* p = pszReason; (p = std::strstr(p, "server ")) != nullptr; p += 7)
		{
			const char* pszAfterServer = nullptr;
			std::string svCandidateServer;
			if (!ReadRejectTokenAfter(p, "server ", svCandidateServer, &pszAfterServer)
				|| !IsRejectTokenShape(svCandidateServer))
			{
				continue;
			}

			std::string svCandidateClient;
			if (ReadRejectTokenAfter(pszAfterServer, ", you ", svCandidateClient)
				|| ReadRejectTokenAfter(pszAfterServer, " you ", svCandidateClient))
			{
				svServer = std::move(svCandidateServer);
				svClient = std::move(svCandidateClient);
				bParsed = true;
				break;
			}
		}
	}

	if (!bParsed || svServer.empty() || svClient.empty() || svServer == "invalid")
		return false;

	out.serverToken = std::move(svServer);
	out.clientToken = std::move(svClient);
	return true;
}

// Computes the shortest prefix [0..nDisableCount) of enabled manifest-bearing
// addons (in priority order) whose removal exposes 'serverToken' (falling back
// to 'baseToken' when all manifest-bearing addons are disabled).
inline bool PlanMinimalDisableCount(const std::vector<std::string>& candidateTokens,
	const std::string& baseToken, const std::string& serverToken, size_t& nDisableCount)
{
	nDisableCount = 0;
	if (candidateTokens.empty() || serverToken.empty() || serverToken == "invalid")
		return false;

	for (size_t k = 1; k <= candidateTokens.size(); ++k)
	{
		const std::string& svEffective = (k < candidateTokens.size())
			? candidateTokens[k]
			: baseToken;

		if (svEffective == serverToken)
		{
			nDisableCount = k;
			return true;
		}
	}

	return false;
}

}

#endif // DYNAMIC_WEAPONS_MANIFEST_H
