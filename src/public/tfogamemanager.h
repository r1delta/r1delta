// Pinned Titanfall Online 2017 native interface recovery.
// No equivalent TFO-specific declaration exists in Source 2013.
#ifndef TFOGAMEMANAGER_H
#define TFOGAMEMANAGER_H
#pragma once
#include "tier0/platform.h"
#include <string>
#include <vector>

struct TFOPlayerInfo;
struct TFOMatchInfo;
struct TFOServerInfo;
struct TFOQuickMatchSelection;
struct TFOBattleRecord;
struct TFOGameMode;
struct TFOGameMap;
struct TFOModeTable;
struct TFOMapTable;
struct TFORoomInfo;
struct TFORoomTable;
struct TFOExperienceTable;
struct TFOMatchResult;
struct TFORewardMatch;

// Engine table +5598D8: 37 entries, destructor followed by 36 pure calls.
// Concrete table +5597A8 has exactly the same extent. Semantic names below
// are [INFERENCE] from the pinned bodies/callers, except SetRewardMatch and
// CheckShowRewardMatch, which are spelled out in native log strings. Opaque
// nonvirtual record types deliberately do not assert an unrecovered full layout.
class ITFOGameManager
{
protected:
	virtual ~ITFOGameManager() = default; // 0: scalar deleting destructor

public:
	virtual bool Initialize() = 0; // 1: reads maplist/modelist/exp and ServerInfo
	virtual void Shutdown() = 0;
	virtual void ClearScriptLists() = 0;
	virtual TFOPlayerInfo* GetPlayerInfo() = 0; // native +8
	virtual TFOMatchInfo* GetMatchInfo() = 0; // +288, server record consumer
	virtual TFOServerInfo* GetServerInfo() = 0; // +480, lobby address/port strings
	virtual TFOQuickMatchSelection* GetQuickMatchSelection() = 0; // +672: mode/map IDs
	virtual TFOBattleRecord* GetBattleRecord() = 0; // +680
	virtual uint32 GetGameServerAddress() = 0; // reads native +824
	virtual int GetGameServerPort() = 0;
	virtual void SetGameServerPort(int port) = 0;
	virtual int GetGameModeId(const char* name) = 0;
	virtual const char* GetGameModeString(int modeId) = 0;
	virtual TFOGameMode* GetGameMode(int modeId) = 0;
	virtual TFOModeTable* GetGameModeTable() = 0;
	virtual std::vector<std::string>* GetGameModeScripts(int modeId, const char* context) = 0;
	virtual TFOGameMap* GetGameMap(int mapId) = 0;
	virtual int GetGameMapId(const char* name) = 0;
	virtual TFOMapTable* GetGameMapTable() = 0;
	virtual TFORoomTable* GetRoomTable() = 0;
	virtual bool AddRoom(const TFORoomInfo* room) = 0;
	virtual bool GetGameModeField(TFOGameMode* mode, const char* name, int* type, void** value) = 0;
	virtual bool GetGameMapField(TFOGameMap* map, const char* name, int* type, void** value) = 0;
	virtual void ClearRooms() = 0;
	virtual int GetLevelExperiencePercent(const TFOPlayerInfo* player) = 0;
	virtual int64 GetExperienceToNextLevel(const TFOPlayerInfo* player) = 0;
	// Native code destroys the first two indirect arguments: these are MSVC
	// std::string values, not const-char pointers or borrowed string references.
	virtual void SplitString(std::string text, std::string delimiter, std::vector<std::string>& output) = 0;
	virtual void SetMatchResult(const TFOMatchResult* result) = 0;
	virtual TFOMatchResult* GetMatchResult() = 0;
	virtual bool HasMatchResult() = 0;
	virtual void ClearMatchResult() = 0;
	virtual void SetRewardMatch(const TFORewardMatch* reward) = 0;
	virtual TFORewardMatch* GetRewardMatch() = 0;
	virtual void CheckShowRewardMatch() = 0;
	virtual void ClearRewardMatch() = 0;
	virtual TFOExperienceTable* GetExperienceTable() = 0; // 36

protected:
	ITFOGameManager() = delete;
	ITFOGameManager(const ITFOGameManager&) = delete;
	ITFOGameManager& operator=(const ITFOGameManager&) = delete;
};

#endif // TFOGAMEMANAGER_H
