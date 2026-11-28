// Respawn TFO LobbySystem001; reconstructed from the pinned client.dll.
#ifndef ILOBBYSYSTEM_H
#define ILOBBYSYSTEM_H

// Foreign MSVC objects, deliberately incomplete: never substitute this SDK's
// current STL, construct, copy, or destroy these values in SDK C++.
// Native shared_ptr storage is 16 bytes (object/control block); native function
// storage is 64 bytes (56 inline bytes and callable pointer at +56). Both are
// nontrivial by-value parameters, passed indirectly by the native x64 caller.
class LobbyViewSharedPtr;
class LobbyDialogCallback;

// Complete CLobbySystem table client.dll+0x8A5370: 41 entries, with a virtual
// destructor. Original Source has no counterpart.
// All semantic method/type names below are [INFERENCE] from native strings,
// factories, fields, and callers; table order and argument ABI are TFO evidence.
class ILobbySystem
{
public:
	virtual ~ILobbySystem() = default;
	virtual void Init() = 0;
	virtual void Shutdown() = 0;
	virtual void SendEnvironmentLogin() = 0;
	virtual bool SetLobbyState(int state) = 0;
	virtual bool SetRoomState(int state) = 0;
	virtual void OnDisconnect(int reason) = 0;
	virtual void ReleaseLobbyWorld() = 0;
	virtual void UpdateLobbyWorld() = 0;
	virtual void MoveToLobby() = 0;
	virtual bool IsLobbyWorldLoaded() const = 0;
	virtual bool LoadLobbyWorld() = 0;
	virtual void UnloadLobbyWorld() = 0;
	virtual void UpdateRoomData() = 0;
	// Body only checks -tools; no surviving caller. Its original erased
	// parameter list is unrecoverable; no-argument behavioral subset only.
	virtual void UpdateGameData() = 0;
	virtual bool IsRoomReady(int roomId) const = 0;
	virtual int GetLobbyState() const = 0;
	// Bare ret, no target callers. Original erased parameter list is
	// unrecoverable; this no-argument declaration is its behavioral callable
	// subset, not a claim that the original source declaration had no args.
	virtual void OnLobbyTransitionComplete() = 0;
	virtual void SetInGame(bool inGame) = 0;
	virtual void ShowAlert(const char* title, const char* message) = 0;
	virtual void ShowCallSignDialog() = 0;
	virtual void ShowMessageBox(LobbyViewSharedPtr owner, const char* title, const char* message, int type, LobbyDialogCallback callback) = 0;
	virtual void ShowRewardMatch() = 0;
	virtual void ShowMatchingWait() = 0;
	virtual void ForceCloseMatchingWait() = 0;
	virtual void CloseMatchingWait() = 0;
	virtual void AskQuickMatch(int mode) = 0;
	virtual void CancelQuickMatch() = 0;
	virtual void SetQuickMatchPlayerReady() = 0;
	virtual void RequestCallSign() = 0;
	virtual void CancelCallSign() = 0;
	virtual bool CancelMatchAndMoveToLobby() = 0;
	virtual bool IsMatchCancelled() const = 0;
	virtual void ExitGame() = 0;
	virtual void LeaveGame(unsigned char reason) = 0;
	virtual void DisconnectHost(int reason, const char* message = nullptr) = 0;
	virtual void SetGameLeave(bool leaving) = 0;
	virtual void StartTutorial(int tutorialId) = 0;
	virtual void EndTutorial() = 0;
	virtual void StartMusic(const char* soundName) = 0;
	virtual void StopMusic(const char* soundName) = 0;
};

#endif // ILOBBYSYSTEM_H
