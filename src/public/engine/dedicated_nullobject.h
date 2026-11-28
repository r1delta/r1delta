// Dedicated-only providers for native interfaces called without null checks.
#ifndef DEDICATED_NULLOBJECT_H
#define DEDICATED_NULLOBJECT_H

#include "tier0/platform.h"
#include "engine/ilobbysystem.h"
#include "engine/ivideomode.h"

// Keep the old headless providers' zero field storage behind the real compiler
// vptr: native code also performs direct reads instead of virtual dispatch.
constexpr size_t DEDICATED_PROVIDER_FIELD_BYTES = 0x200;

class CDedicatedVideoMode final : public IVideoMode
{
public:
	~CDedicatedVideoMode() override = default;
	// Permanent static provider: the former null destructor never freed it.
	static void operator delete(void*) noexcept {}
	bool Init() override { return false; }
	void Shutdown() override {}
	void DrawStartupGraphic() override {}
	bool CreateGameWindow(int, int, bool, bool) override { return false; }
	void SetGameWindow(void*) override {}
	bool SetMode(int, int, bool, bool) override { return false; }
	int GetModeCount() override { return 0; }
	vmode_s* GetMode(int) override { return nullptr; }
	void DrawNullBackground(void*, int, int) override {}
	void InvalidateWindow() override {}
	int GetModeWidth() const override { return 0; }
	int GetModeHeight() const override { return 0; }
	bool IsWindowedMode() const override { return false; }
	bool NoWindowBorder() const override { return false; }
	// Assembly returns the legacy NULL RAX representation without fabricating
	// a rectangle or evaluating an undefined C++ null reference.
	const vrect_t& GetClientViewRect() const override;
	void SetClientViewRect(const vrect_t&) override {}
	void MarkClientViewRectDirty() override {}
	void TakeSnapshotTGA(const char*) override {}
	void TakeSnapshotTGARect(const char*, int, int, int, int, int, int, bool) override {}
	void WriteMovieFrame(const MovieInfo_t&) override {}
	void TakeSnapshotToCallback(SnapshotCallback_t) override {}
	void TakeSnapshotJPEG(const char*, int) override {}
	bool TakeSnapshotJPEGToBuffer(CUtlBuffer&, int) override { return false; }
	bool TakeSnapshotJPEGToBufferResized(CUtlBuffer&, int, int, int) override { return false; }
	void EncodeJPEGToBuffer(const void*, CUtlBuffer&, int, int, int) override {}
	void ResetAsyncSnapshot() override {}
	void StartAsyncSnapshot(bool, int, int) override {}
	void UpdateAsyncSnapshot() override {}
	CUtlBuffer* GetAsyncSnapshotBuffer() override { return nullptr; }

private:
	uint8 m_Fields[DEDICATED_PROVIDER_FIELD_BYTES] = {};
};

class CDedicatedLobbySystem final : public ILobbySystem
{
public:
	~CDedicatedLobbySystem() override = default;
	static void operator delete(void*) noexcept {}
	void Init() override {}
	void Shutdown() override {}
	void SendEnvironmentLogin() override {}
	bool SetLobbyState(int) override { return false; }
	bool SetRoomState(int) override { return false; }
	void OnDisconnect(int) override {}
	void ReleaseLobbyWorld() override {}
	void UpdateLobbyWorld() override {}
	void MoveToLobby() override {}
	bool IsLobbyWorldLoaded() const override { return false; }
	bool LoadLobbyWorld() override { return false; }
	void UnloadLobbyWorld() override {}
	void UpdateRoomData() override {}
	void UpdateGameData() override {}
	bool IsRoomReady(int) const override { return false; }
	int GetLobbyState() const override { return 0; }
	void OnLobbyTransitionComplete() override {}
	void SetInGame(bool) override {}
	void ShowAlert(const char*, const char*) override {}
	void ShowCallSignDialog() override {}
	// Native-owned foreign values stay incomplete. The dedicated ASM entry
	// preserves the previous headless no-cleanup behavior, rather than using
	// this compiler's incompatible STL layout or inventing SDK lifetimes.
	void ShowMessageBox(LobbyViewSharedPtr, const char*, const char*, int, LobbyDialogCallback) override;
	void ShowRewardMatch() override {}
	void ShowMatchingWait() override {}
	void ForceCloseMatchingWait() override {}
	void CloseMatchingWait() override {}
	void AskQuickMatch(int) override {}
	void CancelQuickMatch() override {}
	void SetQuickMatchPlayerReady() override {}
	void RequestCallSign() override {}
	void CancelCallSign() override {}
	bool CancelMatchAndMoveToLobby() override { return false; }
	bool IsMatchCancelled() const override { return false; }
	void ExitGame() override {}
	void LeaveGame(unsigned char) override {}
	void DisconnectHost(int, const char*) override {}
	void SetGameLeave(bool) override {}
	void StartTutorial(int) override {}
	void EndTutorial() override {}
	void StartMusic(const char*) override {}
	void StopMusic(const char*) override {}

private:
	uint8 m_Fields[DEDICATED_PROVIDER_FIELD_BYTES] = {};
};

static_assert(sizeof(CDedicatedVideoMode) == sizeof(void*) + DEDICATED_PROVIDER_FIELD_BYTES);
static_assert(sizeof(CDedicatedLobbySystem) == sizeof(void*) + DEDICATED_PROVIDER_FIELD_BYTES);

#endif // DEDICATED_NULLOBJECT_H
