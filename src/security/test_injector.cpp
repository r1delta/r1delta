//=============================================================================//
//
// Purpose: Test-only net message injector (registered with '-sec_test').
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/icommandline.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "engine/host.h"
#include "engine/baseclient.h"
#include "engine/baseclientstate.h"
#include "engine/net_chan.h"
#include "engine/server/sv_server.h"
#include "engine/dt_recv_decoder.h"
#include "engine/networkstringtable.h"
#include "public/client_class.h"
#include "public/dt_recv.h"
#include "public/engine/maxplayers.h"
#include "tier1/bitbuf.h"

// Launch parameter that registers the injector commands.
constexpr const char* SEC_TEST_PARM = "-sec_test";

// Largest injected message (CNetChan::Setup sizes its largest stream 256 KB;
// SendData itself refuses what does not fit the stream's room).
constexpr int SEC_INJECT_MAX_BYTES = 0x40000;
constexpr int SEC_INJECT_MAX_BITS = SEC_INJECT_MAX_BYTES * 8;



// Command argument positions.
constexpr int INJECT_SERVER_ARGC = 4;
constexpr int INJECT_CLIENT_ARGC = 3;

constexpr int SECTEST_INFO_DEFAULT_CLASSES = 8;

//-----------------------------------------------------------------------------
// Purpose: hex digit value, -1 when not a hex digit
//-----------------------------------------------------------------------------
static int SecTest_HexValue(const char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

//-----------------------------------------------------------------------------
// Purpose: reads the payload argument: hex digits, or '@<path>' for a file
//          of hex digits (whitespace ignored)
// Output : false with a console message on malformed input
//-----------------------------------------------------------------------------
static bool SecTest_ReadPayload(const char* const pszArg, std::vector<uint8>& vecBytes)
{
	std::string svHex;

	if (pszArg[0] == '@')
	{
		FILE* pFile = nullptr;
		if (fopen_s(&pFile, pszArg + 1, "rb") != 0 || !pFile)
		{
			Warning(eDLL_T::ENGINE, "sec_test: cannot open '%s'\n", pszArg + 1);
			return false;
		}

		char szChunk[4096];
		size_t nRead;
		while ((nRead = fread(szChunk, 1, sizeof(szChunk), pFile)) > 0)
			svHex.append(szChunk, nRead);

		fclose(pFile);
	}
	else
	{
		svHex = pszArg;
	}

	int nHigh = -1;
	for (const char c : svHex)
	{
		if (isspace(static_cast<unsigned char>(c)))
			continue;

		const int nValue = SecTest_HexValue(c);
		if (nValue < 0)
		{
			Warning(eDLL_T::ENGINE, "sec_test: '%c' is not a hex digit\n", c);
			return false;
		}

		if (nHigh < 0)
		{
			nHigh = nValue;
			continue;
		}

		vecBytes.push_back(static_cast<uint8>((nHigh << 4) | nValue));
		nHigh = -1;
	}

	if (nHigh >= 0)
	{
		Warning(eDLL_T::ENGINE, "sec_test: odd number of hex digits\n");
		return false;
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: appends the payload bits to a channel's reliable stream
//-----------------------------------------------------------------------------
static void SecTest_Inject(CNetChan* const pNetChannel, const char* const pszBits, const char* const pszPayload, const char* const pszTarget)
{
	const int nBits = atoi(pszBits);
	if (nBits <= 0 || nBits > SEC_INJECT_MAX_BITS)
	{
		Warning(eDLL_T::ENGINE, "sec_test: bit count %s outside 1..%d\n", pszBits, SEC_INJECT_MAX_BITS);
		return;
	}

	std::vector<uint8> vecBytes;
	if (!SecTest_ReadPayload(pszPayload, vecBytes))
		return;

	const int nBytes = (nBits + 7) / 8;
	if (static_cast<int>(vecBytes.size()) < nBytes)
	{
		Warning(eDLL_T::ENGINE, "sec_test: %d bits need %d bytes, payload has %zu\n", nBits, nBytes, vecBytes.size());
		return;
	}

	// SendData reads the bits in dwords: copy into an aligned, padded buffer.
	std::vector<uint32> vecWords((nBytes + sizeof(uint32) - 1) / sizeof(uint32) + 1, 0);
	memcpy(vecWords.data(), vecBytes.data(), nBytes);

	bf_write buffer = {};
	buffer.m_pData = reinterpret_cast<unsigned char*>(vecWords.data());
	buffer.m_nDataBytes = static_cast<int>(vecWords.size() * sizeof(uint32));
	buffer.m_nDataBits = buffer.m_nDataBytes * 8;
	buffer.m_iCurBit = nBits;
	buffer.SetDebugName("sec_test_inject");

	// SendData raises a fatal error when reliable bits do not fit the stream.
	const int nFreeBits = pNetChannel->GetBuffer(CNetChan::BUF_RELIABLE).GetNumBitsLeft();
	if (nBits > nFreeBits)
	{
		Warning(eDLL_T::ENGINE, "sec_test: %d bits do not fit the reliable stream of %s (%d bits free)\n", nBits, pszTarget, nFreeBits);
		return;
	}

	const bool bSent = pNetChannel->SendData(buffer, true);
	Msg(eDLL_T::ENGINE, "sec_test: injected %d bits into the reliable stream of %s: %s\n", nBits, pszTarget, bSent ? "ok" : "failed");
}

//-----------------------------------------------------------------------------
// Purpose: sec_test_inject <client slot> <nbits> <hex | @file>
//-----------------------------------------------------------------------------
static void SecTest_Inject_f(const CCommand& args)
{
	if (args.ArgC() != INJECT_SERVER_ARGC)
	{
		Msg(eDLL_T::ENGINE, "Usage: sec_test_inject <client slot> <nbits> <hex | @file>\n");
		return;
	}

	const int nSlot = atoi(args.Arg(1));
	const int nClients = std::min(SV_GetClientCount(), MaxPlayers_GetServerSlotCount());

	if (nSlot < 0 || nSlot >= nClients)
	{
		Warning(eDLL_T::ENGINE, "sec_test: client slot %d outside 0..%d\n", nSlot, nClients - 1);
		return;
	}

	CNetChan* const pNetChannel = static_cast<CNetChan*>(CBaseClient::FromIClient(SV_GetClient(nSlot))->GetNetChannel());

	if (!pNetChannel)
	{
		Warning(eDLL_T::ENGINE, "sec_test: client slot %d has no net channel\n", nSlot);
		return;
	}

	char szTarget[32];
	snprintf(szTarget, sizeof(szTarget), "client slot %d", nSlot);
	SecTest_Inject(pNetChannel, args.Arg(2), args.Arg(3), szTarget);
}

//-----------------------------------------------------------------------------
// Purpose: sec_test_inject_server <nbits> <hex | @file>
//-----------------------------------------------------------------------------
static void SecTest_InjectServer_f(const CCommand& args)
{
	if (args.ArgC() != INJECT_CLIENT_ARGC)
	{
		Msg(eDLL_T::ENGINE, "Usage: sec_test_inject_server <nbits> <hex | @file>\n");
		return;
	}

	CNetChan* const pNetChannel = g_pClientState->GetNetChannel();
	if (!pNetChannel)
	{
		Warning(eDLL_T::ENGINE, "sec_test: not connected to a server\n");
		return;
	}

	SecTest_Inject(pNetChannel, args.Arg(1), args.Arg(2), "the server channel");
}

//-----------------------------------------------------------------------------
// Purpose: sec_test_info [class count]: what a test needs to build server
//          messages for this client: the server class count and the bits of
//          a class index, the first classes with their decoder prop counts,
//          and the string tables (id, name, maximum entries)
//-----------------------------------------------------------------------------
static void SecTest_Info_f(const CCommand& args)
{
	const int nClasses = g_pClientState->m_nServerClasses;
	Msg(eDLL_T::ENGINE, "sec_test_info classes %d classbits %d\n", nClasses, g_pClientState->m_nServerClassBits);

	const int nShow = std::min(args.ArgC() > 1 ? atoi(args.Arg(1)) : SECTEST_INFO_DEFAULT_CLASSES, nClasses);
	const C_ServerClassInfo* const pClasses = g_pClientState->m_pServerClasses;

	for (int i = 0; pClasses && i < nShow; i++)
	{
		const char* const pszName = pClasses[i].m_ClassName;
		const ClientClass* const pClientClass = pszName ? CBaseClientState::FindClientClass(pszName) : nullptr;
		const RecvTable* const pTable = pClientClass ? pClientClass->m_pRecvTable : nullptr;
		const CRecvDecoder* const pDecoder = pTable ? pTable->m_pDecoder : nullptr;
		const int nProps = pDecoder ? pDecoder->GetNumProps() : -1;

		Msg(eDLL_T::ENGINE, "sec_test_info class %d %s props %d\n", i + 1, pszName ? pszName : "?", nProps);
	}

	const CNetworkStringTableContainer* const pContainer = g_pClientState->GetStringTableContainer();
	if (!pContainer)
		return;

	const int nTables = pContainer->GetNumTables();
	CNetworkStringTable* const* const ppTables = pContainer->GetTables();

	for (int i = 0; ppTables && i < nTables; i++)
	{
		Msg(eDLL_T::ENGINE, "sec_test_info table %d %s max %d\n", i,
			pContainer->GetTable(i)->GetTableName(),
			pContainer->GetTable(i)->GetMaxEntries());
	}
}

//-----------------------------------------------------------------------------
// Purpose: registers the commands when '-sec_test' is on the command line
//-----------------------------------------------------------------------------
static void SecTest_OnHostInit(void)
{
	if (!CommandLine()->FindParm(SEC_TEST_PARM))
		return;

	Warning(eDLL_T::ENGINE, "sec: test message injector enabled (-sec_test)\n");
	new ConCommand("sec_test_inject", &SecTest_Inject_f,
		"Test only: append raw message bits to a server client's reliable stream: <client slot> <nbits> <hex | @file>.", FCVAR_NONE);
	new ConCommand("sec_test_inject_server", &SecTest_InjectServer_f,
		"Test only: append raw message bits to the reliable stream to the server: <nbits> <hex | @file>.", FCVAR_NONE);
	new ConCommand("sec_test_info", &SecTest_Info_f,
		"Test only: print the server class count, class index bits, the first classes and the string tables of the client: [classes].", FCVAR_NONE);
}


ON_DLL_LOAD("engine.dll", VSecTestInjectPatches, [](CModule&)
{
	Host_AddInitCallback(&SecTest_OnHostInit);
});
