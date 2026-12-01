//=============================================================================//
//
// Purpose: scripts/weapon_manifest.txt grammar, class names, roster token
//          (see dynamic_weapons_manifest.h)
//
//=============================================================================//
#include "game/shared/dynamic_weapons_manifest.h"

#include <algorithm>
#include "tier0/platform.h"
#include <cstdio>
#include <cstring>
#include <utility>

namespace DynamicWeaponsManifest {
namespace {

constexpr uint64 FNV_OFFSET_BASIS = 0xcbf29ce484222325ULL;
constexpr uint64 FNV_PRIME = 0x100000001b3ULL;
constexpr unsigned char ROSTER_NAME_SEPARATOR = 0xff;

struct Tokenizer
{
	const std::string& text;
	size_t pos = 0;
	std::string error;

	static bool IsSpace(const char c)
	{
		return c == ' ' || c == '\t' || c == '\r' || c == '\n';
	}

	void SkipSpace()
	{
		for (;;)
		{
			while (pos < text.size() && IsSpace(text[pos]))
				++pos;

			if (pos + 1 < text.size() && text[pos] == '/' && text[pos + 1] == '/')
			{
				while (pos < text.size() && text[pos] != '\n')
					++pos;

				continue;
			}

			break;
		}
	}

	// Returns false at the end of the input or on a malformed string (error
	// set). A brace is a token of its own.
	bool Next(std::string& token, bool& quoted)
	{
		SkipSpace();
		token.clear();
		quoted = false;

		if (pos >= text.size())
			return false;

		const char c = text[pos];

		if (c == '"')
		{
			quoted = true;
			++pos;

			while (pos < text.size() && text[pos] != '"')
			{
				if (text[pos] == '\n')
				{
					error = "unterminated string";
					return false;
				}

				token.push_back(text[pos++]);
			}

			if (pos >= text.size())
			{
				error = "unterminated string";
				return false;
			}

			++pos;
			return true;
		}

		if (c == '{' || c == '}')
		{
			token.push_back(c);
			++pos;
			return true;
		}

		while (pos < text.size())
		{
			const char d = text[pos];

			if (IsSpace(d) || d == '"' || d == '{' || d == '}')
				break;

			if (d == '/' && pos + 1 < text.size() && text[pos + 1] == '/')
				break;

			token.push_back(d);
			++pos;
		}

		return true;
	}
};

ParseResult Failure(std::string message)
{
	ParseResult result;
	result.error = std::move(message);
	return result;
}

}

bool NormalizeClassName(const std::string& entry, std::string& name, std::string& error)
{
	if (entry.empty())
	{
		error = "empty weapon manifest entry";
		return false;
	}

	name = entry;

	const size_t nSlash = name.find_last_of("/\\");

	if (nSlash != std::string::npos)
		name.erase(0, nSlash + 1);

	const size_t nDot = name.find_last_of('.');

	if (nDot != std::string::npos)
		name.resize(nDot);

	if (name.empty() || name.size() > MaxClassNameLength)
	{
		error = "weapon class name is empty or longer than the engine's 39 characters: " + entry;
		return false;
	}

	for (char& c : name)
	{
		if (c >= 'A' && c <= 'Z')
			c = static_cast<char>(c + ('a' - 'A'));

		if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'))
		{
			error = "unsupported weapon manifest class name: " + entry;
			return false;
		}
	}

	return true;
}

ParseResult Parse(const std::string& text)
{
	Tokenizer in{ text };
	std::string token;
	bool quoted = false;

	if (!in.Next(token, quoted))
		return Failure(in.error.empty() ? "weapon_manifest.txt has no root key" : in.error);

	if (token == "{" || token == "}")
		return Failure("weapon_manifest.txt has no root key");

	if (!in.Next(token, quoted) || quoted || token != "{")
		return Failure(in.error.empty() ? "weapon_manifest.txt: expected '{' after the root key" : in.error);

	std::vector<std::string> names;

	for (;;)
	{
		if (!in.Next(token, quoted))
			return Failure(in.error.empty() ? "weapon_manifest.txt: missing closing '}'" : in.error);

		if (!quoted && token == "}")
			break;

		if (!quoted && (token == "{" || token[0] == '#' || token[0] == '['))
			return Failure("weapon_manifest.txt: unsupported token: " + token);

		if (_stricmp(token.c_str(), "file") != 0)
			return Failure("weapon_manifest.txt expects 'file', got: " + token);

		std::string value;

		if (!in.Next(value, quoted) || (!quoted && (value == "{" || value == "}")))
			return Failure(in.error.empty() ? "weapon_manifest.txt: 'file' without a value" : in.error);

		std::string name;
		std::string error;

		if (!NormalizeClassName(value, name, error))
			return Failure(error);

		names.push_back(std::move(name));
	}

	if (in.Next(token, quoted))
		return Failure("weapon_manifest.txt: content after the closing '}': " + token);

	if (!in.error.empty())
		return Failure(in.error);

	if (names.empty())
		return Failure("weapon_manifest.txt declares no weapons");

	std::sort(names.begin(), names.end());
	names.erase(std::unique(names.begin(), names.end()), names.end());

	ParseResult result;
	result.ok = true;
	result.names = std::move(names);
	return result;
}

std::string MakeRosterToken(const std::vector<std::string>& names)
{
	uint64 nHash = FNV_OFFSET_BASIS;

	for (const std::string& name : names)
	{
		for (const unsigned char c : name)
		{
			nHash ^= c;
			nHash *= FNV_PRIME;
		}

		nHash ^= ROSTER_NAME_SEPARATOR;
		nHash *= FNV_PRIME;
	}

	char szToken[48];
	snprintf(szToken, sizeof(szToken), "%zu:%016llx", names.size(), static_cast<unsigned long long>(nHash));
	return szToken;
}

std::vector<std::string> NetworkOrder(const std::vector<std::string>& names, const char* const* stockNames, const size_t stockCount)
{
	std::vector<std::string> order;
	order.reserve(names.size());

	for (const std::string& name : names)
	{
		// Roster names are lower case like the stock names, so the comparison is exact.
		const char* const* const stockEnd = stockNames + stockCount;
		const bool stock = std::find_if(stockNames, stockEnd, [&name](const char* stockName) { return name == stockName; }) != stockEnd;

		if (!stock)
			order.push_back(name);
	}

	std::sort(order.begin(), order.end());
	return order;
}

}
