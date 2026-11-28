//=============================================================================//
//
// Purpose: Node graph console commands for map authors: 'updatescriptdata',
//          'verifyain' and 'updateain' (registered in ai_networkmanager.cpp).
//
//=============================================================================//
#include "core/stdafx.h"
#include <fstream>
#include "engine/cmd.h"
#include "engine/server/vengineserver_impl.h"
#include "game/server/ai/ai_ainfile.h"
#include "game/server/ai/ai_networkbuilder.h"
#include "game/server/ai_networkmanager.h"

//-----------------------------------------------------------------------------
// Purpose: writes the script data of every node into the map's .ain file,
//          then reloads the map
//-----------------------------------------------------------------------------
void AIN_UpdateScriptData_f(const CCommand& /*args*/)
{
	if (!g_ServerGlobalVariables)
	{
		Warning(eDLL_T::SERVER, "Error: Global variables not initialized.\n");
		return;
	}

	const CAI_Network* const pNetwork = AI_GetBigNet();

	if (!pNetwork)
	{
		Warning(eDLL_T::SERVER, "Error: AI Network not initialized.\n");
		return;
	}

	if (!pNetwork->m_pAInode)
	{
		Warning(eDLL_T::SERVER, "Error: AI Nodes not initialized.\n");
		return;
	}

	std::filesystem::path ainPath;

	if (!AIN_BuildPathForCurrentMap(".ain", ainPath))
	{
		Warning(eDLL_T::SERVER, "Error: Map name is null.\n");
		return;
	}

	std::fstream stream(ainPath, std::ios::in | std::ios::out | std::ios::binary);

	if (!stream.is_open())
	{
		Warning(eDLL_T::SERVER, "Error: Failed to open AIN file at %s\n", ainPath.string().c_str());
		return;
	}

	int nFileNodes = 0;
	stream.seekg(AIN_NODECOUNT_OFFSET);

	if (!stream.read(reinterpret_cast<char*>(&nFileNodes), sizeof(nFileNodes)))
	{
		Warning(eDLL_T::SERVER, "Error: Failed to read node count from AIN file.\n");
		return;
	}

	if (nFileNodes != pNetwork->m_iNumNodes)
	{
		Warning(eDLL_T::SERVER, "Warning: Node count in file (%d) does not match in-memory node count (%d). Operation cancelled.\n",
			nFileNodes, pNetwork->m_iNumNodes);
		return;
	}

	for (int i = 0; i < pNetwork->m_iNumNodes; ++i)
	{
		const CAI_Node* const pNode = pNetwork->m_pAInode[i];

		if (!pNode)
		{
			Warning(eDLL_T::SERVER, "Warning: Node at index %d is null. Skipping.\n", i);
			continue;
		}

		stream.seekp(AIN_GetScriptDataOffset(i));

		if (!stream.write(pNode->m_ScriptData, sizeof(pNode->m_ScriptData)))
			Warning(eDLL_T::SERVER, "Error: Failed to write scriptdata for node %d.\n", i);
	}

	stream.close();

	Msg(eDLL_T::SERVER, "Successfully updated scriptdata for all AI nodes in %s, reloading map\n", ainPath.string().c_str());
	Cbuf_AddText(ECommandTarget_t::CBUF_SERVER, "reload\n");
}

//-----------------------------------------------------------------------------
// Purpose: compares the map's .ain file with the loaded graph
//-----------------------------------------------------------------------------
void AIN_Verify_f(const CCommand& /*args*/)
{
	if (!AI_GetNetworkManager())
	{
		Warning(eDLL_T::SERVER, "verifyain: Failed to get AI Network Manager.\n");
		return;
	}

	const CAI_Network* const pNetwork = AI_GetBigNet();

	if (!pNetwork || !pNetwork->m_pAInode)
	{
		Warning(eDLL_T::SERVER, "verifyain: No valid CAI_Network.\n");
		return;
	}

	std::filesystem::path ainPath;

	if (!AIN_BuildPathForCurrentMap(".ain", ainPath))
	{
		Warning(eDLL_T::SERVER, "verifyain: No current map name.\n");
		return;
	}

	AIN_VerifyFile(pNetwork, ainPath);
}

//-----------------------------------------------------------------------------
// Purpose: runs the full build and writes the graph to <map>.dump.ain, or to
//          the path given as the first argument; 'updateain legacy' writes
//          the server's partial rebuild over the map's .ain file
//-----------------------------------------------------------------------------
void AIN_Update_f(const CCommand& args)
{
	CAI_NetworkManager* const pManager = AI_GetNetworkManager();

	if (!pManager)
	{
		Warning(eDLL_T::SERVER, "updateain: Failed to get AI Network Manager.\n");
		return;
	}

	CAI_Network* const pNetwork = AI_GetBigNet();

	if (!pNetwork || !pNetwork->m_pAInode)
	{
		Warning(eDLL_T::SERVER, "updateain: No valid AI network/nodes present.\n");
		return;
	}

	std::filesystem::path ainPath;
	std::filesystem::path outputPath;

	if (!AIN_BuildPathForCurrentMap(".ain", ainPath) || !AIN_BuildPathForCurrentMap(".dump.ain", outputPath))
	{
		Warning(eDLL_T::SERVER, "updateain: Current map name is invalid.\n");
		return;
	}

	if (args.ArgC() >= 2 && !strcmp(args.Arg(1), "legacy"))
	{
		AIN_UpdateFileInPlace(pManager, pNetwork, ainPath);
		return;
	}

	if (!AIN_RunFullBuild(pNetwork, true))
		return;

	if (args.ArgC() >= 2)
		outputPath = args.Arg(1);

	if (!AIN_WriteFile(pNetwork, outputPath, ainPath, true))
		return;

	Msg(eDLL_T::SERVER, "updateain: dumped full-built in-memory graph to '%s'. Original '%s' was left untouched.\n",
		outputPath.string().c_str(), ainPath.string().c_str());
}
