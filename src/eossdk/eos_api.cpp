//=============================================================================//
//
// Purpose: Runtime binding of the EOS SDK DLL.
//
//=============================================================================//
#include "core/stdafx.h"
#include "eossdk/eos_api.h"
#include "networksystem/p2p/p2p_plugin.h"

namespace eos
{
namespace
{

template <typename T>
bool Resolve(const HMODULE hModule, const char* const pszName, T& pfnOut)
{
	pfnOut = reinterpret_cast<T>(GetProcAddress(hModule, pszName));
	return pfnOut != nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: loads the DLL from the r1delta.dll directory (where the original
//          shipped it, bin_delta) and resolves the exports
//-----------------------------------------------------------------------------
const EosApi_t* LoadApi(void)
{
	static EosApi_t api;

	const std::wstring svPath = p2p::ModuleDirectory() + EOS_RUNTIME_DLL_NAME;
	const HMODULE hModule = LoadLibraryExW(svPath.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);

	if (!hModule)
	{
		Msg(eDLL_T::ENGINE, "EOS: %ls not found next to r1delta.dll (error %lu); EOS routes disabled\n",
			EOS_RUNTIME_DLL_NAME, GetLastError());
		return nullptr;
	}

	const bool bResolved =
		Resolve(hModule, "EOS_Initialize", api.Initialize) &&
		Resolve(hModule, "EOS_Shutdown", api.Shutdown) &&
		Resolve(hModule, "EOS_Platform_Create", api.Platform_Create) &&
		Resolve(hModule, "EOS_Platform_Release", api.Platform_Release) &&
		Resolve(hModule, "EOS_Platform_Tick", api.Platform_Tick) &&
		Resolve(hModule, "EOS_Platform_GetConnectInterface", api.Platform_GetConnectInterface) &&
		Resolve(hModule, "EOS_Platform_GetP2PInterface", api.Platform_GetP2PInterface) &&
		Resolve(hModule, "EOS_Logging_SetCallback", api.Logging_SetCallback) &&
		Resolve(hModule, "EOS_Logging_SetLogLevel", api.Logging_SetLogLevel) &&
		Resolve(hModule, "EOS_Connect_CreateDeviceId", api.Connect_CreateDeviceId) &&
		Resolve(hModule, "EOS_Connect_Login", api.Connect_Login) &&
		Resolve(hModule, "EOS_ProductUserId_ToString", api.ProductUserId_ToString) &&
		Resolve(hModule, "EOS_ProductUserId_FromString", api.ProductUserId_FromString) &&
		Resolve(hModule, "EOS_P2P_SendPacket", api.P2P_SendPacket) &&
		Resolve(hModule, "EOS_P2P_GetNextReceivedPacketSize", api.P2P_GetNextReceivedPacketSize) &&
		Resolve(hModule, "EOS_P2P_ReceivePacket", api.P2P_ReceivePacket) &&
		Resolve(hModule, "EOS_P2P_AddNotifyPeerConnectionRequest", api.P2P_AddNotifyPeerConnectionRequest) &&
		Resolve(hModule, "EOS_P2P_RemoveNotifyPeerConnectionRequest", api.P2P_RemoveNotifyPeerConnectionRequest) &&
		Resolve(hModule, "EOS_P2P_AddNotifyPeerConnectionEstablished", api.P2P_AddNotifyPeerConnectionEstablished) &&
		Resolve(hModule, "EOS_P2P_RemoveNotifyPeerConnectionEstablished", api.P2P_RemoveNotifyPeerConnectionEstablished) &&
		Resolve(hModule, "EOS_P2P_AcceptConnection", api.P2P_AcceptConnection) &&
		Resolve(hModule, "EOS_P2P_SetRelayControl", api.P2P_SetRelayControl) &&
		Resolve(hModule, "EOS_EResult_IsOperationComplete", api.EResult_IsOperationComplete);

	if (!bResolved)
	{
		Msg(eDLL_T::ENGINE, "EOS: %ls lacks required exports; EOS routes disabled\n", EOS_RUNTIME_DLL_NAME);
		return nullptr;
	}

	return &api;
}

} // namespace

const EosApi_t* Api(void)
{
	static const EosApi_t* const s_pApi = LoadApi();
	return s_pApi;
}

} // namespace eos
