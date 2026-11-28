//=============================================================================//
//
// Purpose: SDK persistent-data initialization and server-session identity.
//          Native message, signon and command hooks live in their actual
//          engine/common owners; this file owns no competing native ABI.
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/shared/persistentdata_netmsg.h"
#include "game/shared/persistentdata.h"
#include "game/shared/persistentdata_slots.h"
#include "engine/baseclient.h"
#include "engine/server/sv_client.h"
#include "engine/server/sv_server.h"

int PData_ServerMaxClients()
{
	const int nCount = SV_GetClientCount();
	if (nCount <= 0 || nCount > PersistentDataSlots::kMaximumSupportedClients)
		return 0;
	return nCount;
}

bool PData_ResolveServerSession(const int nSlot, PersistentDataState::SessionKey& session)
{
	session = {};
	if (nSlot < 0 || nSlot >= PData_ServerMaxClients())
		return false;

	IClient* const pClient = SV_GetClient(nSlot);
	CBaseClient* const pBaseClient = CBaseClient::FromIClient(pClient);
	session.netChannel = reinterpret_cast<uintp>(pBaseClient->GetNetChannel());
	if (!session.netChannel)
		return false;

	if (pClient->IsConnected())
		session.userId = pClient->GetUserID();
	return true;
}

ON_DLL_LOAD("engine.dll", VPersistentDataNetInit, [](CModule&)
{
	PData_Init();
});
