#include "r2_overview_convert.h"

#include <algorithm>
#include <cctype>
#include <vector>

namespace r2overview
{
namespace
{
constexpr char R2OVERVIEW_DEFAULT_DISPLAY_DIST[] = "2048";
static bool R2Overview_KeyEquals(std::string_view value, std::string_view key)
{
    // Preserve the original C-string comparison, including an embedded terminator.
    value = value.substr(0, value.find('\0'));
    key = key.substr(0, key.find('\0'));
    return value.size() == key.size() && std::equal(value.begin(), value.end(), key.begin(),
        [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); });
}

// KeyValues tokens: quoted strings, braces, bare words; '//' comments.
static std::vector<std::string> R2Overview_Tokenize(const std::string_view svText)
{
	std::vector<std::string> vecTokens;
	size_t i = 0;
	while (i < svText.size())
	{
		const char c = svText[i];
		if (isspace(static_cast<unsigned char>(c)))
		{
			++i;
		}
		else if (c == '/' && i + 1 < svText.size() && svText[i + 1] == '/')
		{
			while (i < svText.size() && svText[i] != '\n')
				++i;
		}
		else if (c == '{' || c == '}')
		{
			vecTokens.emplace_back(1, c);
			++i;
		}
		else if (c == '"')
		{
			const size_t nEnd = svText.find('"', i + 1);
			const size_t nStop = nEnd == std::string_view::npos ? svText.size() : nEnd;
			vecTokens.emplace_back(svText.substr(i + 1, nStop - i - 1));
			i = nStop + 1;
		}
		else
		{
			size_t nEnd = i;
			while (nEnd < svText.size() && !isspace(static_cast<unsigned char>(svText[nEnd])) && svText[nEnd] != '{' && svText[nEnd] != '}' && svText[nEnd] != '"')
				++nEnd;
			vecTokens.emplace_back(svText.substr(i, nEnd - i));
			i = nEnd;
		}
	}
	return vecTokens;
}

// The value after 'svKey' anywhere in the file (case-insensitive), if it is
// a number.
static std::string R2Overview_FindNumber(const std::vector<std::string>& vecTokens, const char* pszKey)
{
	for (size_t i = 0; i + 1 < vecTokens.size(); ++i)
	{
		if (!R2Overview_KeyEquals(vecTokens[i], pszKey))
			continue;

		const std::string& svValue = vecTokens[i + 1];
		const bool bNumber = !svValue.empty() && std::all_of(svValue.begin(), svValue.end(),
			[](const char c) { return isdigit(static_cast<unsigned char>(c)) || c == '-' || c == '+' || c == '.'; });
		return bNumber ? svValue : std::string();
	}
	return {};
}

static std::string R2Overview_MinimapVmt(const char* pszMask, const std::string& svMap)
{
	return std::string("\"UnlitTwoTexture\"\r\n{\r\n\t\"$basetexture\" \"") + pszMask + "\"\r\n"
		"\t\"$Texture2\" \"overviews/" + svMap + "\"\r\n\r\n"
		"\t\"$translucent\" \"1\"\r\n\t\"$vertexcolor\" \"1\"\r\n\t\"$vertexalpha\" \"1\"\r\n\t\"$ignorez\"     \"1\"\r\n\r\n"
		"\t\"Proxies\"\r\n\t{\r\n\t\t\"MiniMap\"\r\n\t\t{\r\n\t\t\t\"resultVar\" \"$texture2transform\"\r\n\t\t}\r\n\t}\r\n}\r\n";
}

} // namespace

bool ConvertText(std::string_view svSource, const std::string& svMap, std::string& svOutput)
{
		const std::vector<std::string> vecTokens = R2Overview_Tokenize(svSource);
		const std::string svPosX = R2Overview_FindNumber(vecTokens, "pos_x");
		const std::string svPosY = R2Overview_FindNumber(vecTokens, "pos_y");
		const std::string svScale = R2Overview_FindNumber(vecTokens, "scale");
		std::string svDisplayDist = R2Overview_FindNumber(vecTokens, "displayDist");
		if (svPosX.empty() || svPosY.empty() || svScale.empty())
		{
			return false;
		}
		if (svDisplayDist.empty())
			svDisplayDist = R2OVERVIEW_DEFAULT_DISPLAY_DIST;

		svOutput = "\"" + svMap + "\"\r\n{\r\n"
			"\tmaterial\t\tvgui/minimaps/" + svMap + "\r\n"
			"\tmaterial_alt\tvgui/minimaps/fullscreen/" + svMap + "\r\n"
			"\tpos_x\t\t" + svPosX + "\r\n"
			"\tpos_y\t\t" + svPosY + "\r\n"
			"\tscale\t\t" + svScale + "\r\n"
			"\tdisplayDist\t" + svDisplayDist + "\r\n}\r\n";

		return true;
}

std::string HudMaterial(const std::string& map)
{
    return R2Overview_MinimapVmt("vgui\\hud\\threathud_minimap_alpha", map);
}

std::string FullscreenMaterial(const std::string& map)
{
    return R2Overview_MinimapVmt("ui\\menu\\spectator\\spectatorHUDAssets\\spectator_map_mask", map);
}

std::string LoadscreenMaterial(const std::string& svMap)
{
	return "\"Basic\"\r\n{\r\n\t\"$basetexture\" \"loadscreens/" + svMap + "_widescreen\"\r\n"
					"\t\"$vertexcolor\" 1\r\n\t\"$vertexalpha\" 1\r\n\t\"$ignorez\" 1\r\n\t\"$no_fullbright\" \"1\"\r\n"
					"\t\"$nolod\" \"1\"\r\n\t\"$SHADERSRGBREAD360\" 1\r\n}\r\n";
}
} // namespace r2overview
