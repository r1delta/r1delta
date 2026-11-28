//=============================================================================//
//
// Purpose: JSON library include for the MCP server. The vendored header is
//          third party code: its warnings are not ours to fix.
//
//=============================================================================//
#ifndef MCP_JSON_H
#define MCP_JSON_H

#pragma warning(push, 0)
#include "thirdparty/nlohmann/json.hpp"
#pragma warning(pop)

namespace MCPServer
{
	using json = nlohmann::json;
}

#endif // MCP_JSON_H
