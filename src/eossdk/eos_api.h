//=============================================================================//
//
// Purpose: The part of the Epic Online Services C ABI the EOS transport uses,
//          resolved at runtime from EOSSDK-Win64-Shipping.dll.
//
// The EOS SDK headers carry no redistribution license, so they are not part
// of this tree. These are our own declarations of the binary interface the
// game talks to: structure layouts (8-byte packing), API version numbers
// and enum values of SDK 1.17.0, which the original R1Delta was built
// against. Every structure starts with the API version the DLL uses to read
// it, so a newer runtime DLL accepts them unchanged.
//
// The DLL is optional: without it the EOS route is unavailable and every
// other transport keeps working.
//
//=============================================================================//
#ifndef EOSSDK_EOS_API_H
#define EOSSDK_EOS_API_H

#include "tier0/platform.h"

namespace eos
{

//-----------------------------------------------------------------------------
// Handles and scalar types
//-----------------------------------------------------------------------------
typedef int32 EOS_Bool;
constexpr EOS_Bool EOS_TRUE = 1;

typedef struct EOS_ProductUserIdDetails* EOS_ProductUserId;
typedef struct EOS_ContinuanceTokenDetails* EOS_ContinuanceToken;
typedef struct EOS_PlatformHandle* EOS_HPlatform;
typedef struct EOS_ConnectHandle* EOS_HConnect;
typedef struct EOS_P2PHandle* EOS_HP2P;
typedef uint64 EOS_NotificationId;

constexpr EOS_NotificationId EOS_INVALID_NOTIFICATIONID = 0;
constexpr int EOS_PRODUCTUSERID_MAX_LENGTH = 32;
constexpr int EOS_P2P_SOCKETID_SOCKETNAME_SIZE = 33;
constexpr int EOS_CONNECT_USERLOGININFO_DISPLAYNAME_MAX_LENGTH = 32;
constexpr uint64 EOS_PF_DISABLE_OVERLAY = 0x00002;

//-----------------------------------------------------------------------------
// API versions (SDK 1.17.0)
//-----------------------------------------------------------------------------
constexpr int32 EOS_INITIALIZE_API_LATEST = 4;
constexpr int32 EOS_PLATFORM_OPTIONS_API_LATEST = 14;
constexpr int32 EOS_CONNECT_CREATEDEVICEID_API_LATEST = 1;
constexpr int32 EOS_CONNECT_CREDENTIALS_API_LATEST = 1;
constexpr int32 EOS_CONNECT_USERLOGININFO_API_LATEST = 2;
constexpr int32 EOS_CONNECT_LOGIN_API_LATEST = 2;
constexpr int32 EOS_P2P_SOCKETID_API_LATEST = 1;
constexpr int32 EOS_P2P_SENDPACKET_API_LATEST = 3;
constexpr int32 EOS_P2P_GETNEXTRECEIVEDPACKETSIZE_API_LATEST = 2;
constexpr int32 EOS_P2P_RECEIVEPACKET_API_LATEST = 2;
constexpr int32 EOS_P2P_ADDNOTIFYPEERCONNECTIONREQUEST_API_LATEST = 1;
constexpr int32 EOS_P2P_ADDNOTIFYPEERCONNECTIONESTABLISHED_API_LATEST = 1;
constexpr int32 EOS_P2P_ACCEPTCONNECTION_API_LATEST = 1;
constexpr int32 EOS_P2P_SETRELAYCONTROL_API_LATEST = 1;

//-----------------------------------------------------------------------------
// Enumerations (only the values used)
//-----------------------------------------------------------------------------
enum class EOS_EResult : int32
{
	EOS_Success = 0,
	EOS_InvalidUser = 3,
	EOS_InvalidAuth = 4,
	EOS_AlreadyConfigured = 15,
	EOS_DuplicateNotAllowed = 24,
	EOS_UnexpectedError = 0x7FFFFFFF
};

enum class EOS_EExternalCredentialType : int32
{
	EOS_ECT_DEVICEID_ACCESS_TOKEN = 10
};

enum class EOS_EPacketReliability : int32
{
	EOS_PR_UnreliableUnordered = 0
};

enum class EOS_ERelayControl : int32
{
	EOS_RC_NoRelays = 0
};

enum class EOS_EConnectionEstablishedType : int32
{
	EOS_CET_NewConnection = 0,
	EOS_CET_Reconnection = 1
};

enum class EOS_ENetworkConnectionType : int32
{
	EOS_NCT_NoConnection = 0
};

enum class EOS_ELogLevel : int32
{
	EOS_LOG_Off = 0,
	EOS_LOG_Fatal = 100,
	EOS_LOG_Error = 200,
	EOS_LOG_Warning = 300,
	EOS_LOG_Info = 400,
	EOS_LOG_Verbose = 500,
	EOS_LOG_VeryVerbose = 600
};

enum class EOS_ELogCategory : int32
{
	EOS_LC_ALL_CATEGORIES = 0x7FFFFFFF
};

//-----------------------------------------------------------------------------
// Structures
//-----------------------------------------------------------------------------
#pragma pack(push, 8)

struct EOS_InitializeOptions
{
	int32 ApiVersion;
	void* AllocateMemoryFunction;
	void* ReallocateMemoryFunction;
	void* ReleaseMemoryFunction;
	const char* ProductName;
	const char* ProductVersion;
	void* Reserved;
	void* SystemInitializeOptions;
	void* OverrideThreadAffinity;
};

struct EOS_Platform_ClientCredentials
{
	const char* ClientId;
	const char* ClientSecret;
};

struct EOS_Platform_Options
{
	int32 ApiVersion;
	void* Reserved;
	const char* ProductId;
	const char* SandboxId;
	EOS_Platform_ClientCredentials ClientCredentials;
	EOS_Bool bIsServer;
	const char* EncryptionKey;
	const char* OverrideCountryCode;
	const char* OverrideLocaleCode;
	const char* DeploymentId;
	uint64 Flags;
	const char* CacheDirectory;
	uint32 TickBudgetInMilliseconds;
	const void* RTCOptions;
	void* IntegratedPlatformOptionsContainerHandle;
	const void* SystemSpecificOptions;
	double* TaskNetworkTimeoutSeconds;
};

struct EOS_Connect_CreateDeviceIdOptions
{
	int32 ApiVersion;
	const char* DeviceModel;
};

struct EOS_Connect_Credentials
{
	int32 ApiVersion;
	const char* Token;
	EOS_EExternalCredentialType Type;
};

struct EOS_Connect_UserLoginInfo
{
	int32 ApiVersion;
	const char* DisplayName;
	const char* NsaIdToken;
};

struct EOS_Connect_LoginOptions
{
	int32 ApiVersion;
	const EOS_Connect_Credentials* Credentials;
	const EOS_Connect_UserLoginInfo* UserLoginInfo;
};

struct EOS_Connect_LoginCallbackInfo
{
	EOS_EResult ResultCode;
	void* ClientData;
	EOS_ProductUserId LocalUserId;
	EOS_ContinuanceToken ContinuanceToken;
};

struct EOS_Connect_CreateDeviceIdCallbackInfo
{
	EOS_EResult ResultCode;
	void* ClientData;
};

struct EOS_P2P_SocketId
{
	int32 ApiVersion;
	char SocketName[EOS_P2P_SOCKETID_SOCKETNAME_SIZE];
};

struct EOS_P2P_SendPacketOptions
{
	int32 ApiVersion;
	EOS_ProductUserId LocalUserId;
	EOS_ProductUserId RemoteUserId;
	const EOS_P2P_SocketId* SocketId;
	uint8 Channel;
	uint32 DataLengthBytes;
	const void* Data;
	EOS_Bool bAllowDelayedDelivery;
	EOS_EPacketReliability Reliability;
	EOS_Bool bDisableAutoAcceptConnection;
};

struct EOS_P2P_GetNextReceivedPacketSizeOptions
{
	int32 ApiVersion;
	EOS_ProductUserId LocalUserId;
	const uint8* RequestedChannel;
};

struct EOS_P2P_ReceivePacketOptions
{
	int32 ApiVersion;
	EOS_ProductUserId LocalUserId;
	uint32 MaxDataSizeBytes;
	const uint8* RequestedChannel;
};

struct EOS_P2P_AddNotifyPeerConnectionRequestOptions
{
	int32 ApiVersion;
	EOS_ProductUserId LocalUserId;
	const EOS_P2P_SocketId* SocketId;
};

struct EOS_P2P_OnIncomingConnectionRequestInfo
{
	void* ClientData;
	EOS_ProductUserId LocalUserId;
	EOS_ProductUserId RemoteUserId;
	const EOS_P2P_SocketId* SocketId;
};

struct EOS_P2P_AddNotifyPeerConnectionEstablishedOptions
{
	int32 ApiVersion;
	EOS_ProductUserId LocalUserId;
	const EOS_P2P_SocketId* SocketId;
};

struct EOS_P2P_OnPeerConnectionEstablishedInfo
{
	void* ClientData;
	EOS_ProductUserId LocalUserId;
	EOS_ProductUserId RemoteUserId;
	const EOS_P2P_SocketId* SocketId;
	EOS_EConnectionEstablishedType ConnectionType;
	EOS_ENetworkConnectionType NetworkType;
};

struct EOS_P2P_AcceptConnectionOptions
{
	int32 ApiVersion;
	EOS_ProductUserId LocalUserId;
	EOS_ProductUserId RemoteUserId;
	const EOS_P2P_SocketId* SocketId;
};

struct EOS_P2P_SetRelayControlOptions
{
	int32 ApiVersion;
	EOS_ERelayControl RelayControl;
};

struct EOS_LogMessage
{
	const char* Category;
	const char* Message;
	EOS_ELogLevel Level;
};

#pragma pack(pop)

// Layout checks against the 8-byte packed SDK structures.
static_assert(sizeof(EOS_InitializeOptions) == 72);
static_assert(offsetof(EOS_Platform_Options, Flags) == 88);
static_assert(sizeof(EOS_Platform_Options) == 144);
static_assert(sizeof(EOS_P2P_SocketId) == 40);
static_assert(offsetof(EOS_P2P_SendPacketOptions, Data) == 40);
static_assert(sizeof(EOS_P2P_SendPacketOptions) == 64);
static_assert(offsetof(EOS_P2P_OnPeerConnectionEstablishedInfo, ConnectionType) == 32);

//-----------------------------------------------------------------------------
// Callbacks
//-----------------------------------------------------------------------------
typedef void (*EOS_Connect_OnCreateDeviceIdCallback)(const EOS_Connect_CreateDeviceIdCallbackInfo* Data);
typedef void (*EOS_Connect_OnLoginCallback)(const EOS_Connect_LoginCallbackInfo* Data);
typedef void (*EOS_P2P_OnIncomingConnectionRequestCallback)(const EOS_P2P_OnIncomingConnectionRequestInfo* Data);
typedef void (*EOS_P2P_OnPeerConnectionEstablishedCallback)(const EOS_P2P_OnPeerConnectionEstablishedInfo* Data);
typedef void (*EOS_LogMessageFunc)(const EOS_LogMessage* Message);

//-----------------------------------------------------------------------------
// Exports of the runtime DLL used by the transport
//-----------------------------------------------------------------------------
struct EosApi_t
{
	EOS_EResult(*Initialize)(const EOS_InitializeOptions* Options);
	EOS_EResult(*Shutdown)(void);
	EOS_HPlatform(*Platform_Create)(const EOS_Platform_Options* Options);
	void(*Platform_Release)(EOS_HPlatform Handle);
	void(*Platform_Tick)(EOS_HPlatform Handle);
	EOS_HConnect(*Platform_GetConnectInterface)(EOS_HPlatform Handle);
	EOS_HP2P(*Platform_GetP2PInterface)(EOS_HPlatform Handle);
	EOS_EResult(*Logging_SetCallback)(EOS_LogMessageFunc Callback);
	EOS_EResult(*Logging_SetLogLevel)(EOS_ELogCategory LogCategory, EOS_ELogLevel LogLevel);
	void(*Connect_CreateDeviceId)(EOS_HConnect Handle, const EOS_Connect_CreateDeviceIdOptions* Options, void* ClientData,
		EOS_Connect_OnCreateDeviceIdCallback CompletionDelegate);
	void(*Connect_Login)(EOS_HConnect Handle, const EOS_Connect_LoginOptions* Options, void* ClientData,
		EOS_Connect_OnLoginCallback CompletionDelegate);
	EOS_EResult(*ProductUserId_ToString)(EOS_ProductUserId AccountId, char* OutBuffer, int32* InOutBufferLength);
	EOS_ProductUserId(*ProductUserId_FromString)(const char* ProductUserIdString);
	EOS_EResult(*P2P_SendPacket)(EOS_HP2P Handle, const EOS_P2P_SendPacketOptions* Options);
	EOS_EResult(*P2P_GetNextReceivedPacketSize)(EOS_HP2P Handle, const EOS_P2P_GetNextReceivedPacketSizeOptions* Options,
		uint32* OutPacketSizeBytes);
	EOS_EResult(*P2P_ReceivePacket)(EOS_HP2P Handle, const EOS_P2P_ReceivePacketOptions* Options, EOS_ProductUserId* OutPeerId,
		EOS_P2P_SocketId* OutSocketId, uint8* OutChannel, void* OutData, uint32* OutBytesWritten);
	EOS_NotificationId(*P2P_AddNotifyPeerConnectionRequest)(EOS_HP2P Handle, const EOS_P2P_AddNotifyPeerConnectionRequestOptions* Options,
		void* ClientData, EOS_P2P_OnIncomingConnectionRequestCallback ConnectionRequestHandler);
	void(*P2P_RemoveNotifyPeerConnectionRequest)(EOS_HP2P Handle, EOS_NotificationId NotificationId);
	EOS_NotificationId(*P2P_AddNotifyPeerConnectionEstablished)(EOS_HP2P Handle, const EOS_P2P_AddNotifyPeerConnectionEstablishedOptions* Options,
		void* ClientData, EOS_P2P_OnPeerConnectionEstablishedCallback ConnectionEstablishedHandler);
	void(*P2P_RemoveNotifyPeerConnectionEstablished)(EOS_HP2P Handle, EOS_NotificationId NotificationId);
	EOS_EResult(*P2P_AcceptConnection)(EOS_HP2P Handle, const EOS_P2P_AcceptConnectionOptions* Options);
	EOS_EResult(*P2P_SetRelayControl)(EOS_HP2P Handle, const EOS_P2P_SetRelayControlOptions* Options);
	EOS_Bool(*EResult_IsOperationComplete)(EOS_EResult Result);
};

// Name of the runtime DLL, looked up next to r1delta.dll.
constexpr wchar_t EOS_RUNTIME_DLL_NAME[] = L"EOSSDK-Win64-Shipping.dll";

// Loads the runtime DLL and resolves every export above once. Returns null
// (and prints why, once) when the DLL is absent or incomplete. Any thread.
const EosApi_t* Api(void);

} // namespace eos

#endif // EOSSDK_EOS_API_H
