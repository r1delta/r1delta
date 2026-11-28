//=============================================================================//
// Purpose: Native server team interface.
//=============================================================================//
#ifndef SERVER_TEAM_H
#define SERVER_TEAM_H
#include "game/server/baseentity.h"

class CTeam : public CBaseEntity
{
public:
	CTeam() = delete;
	CTeam(const CTeam&) = delete;
	CTeam& operator=(const CTeam&) = delete;
	virtual void Init(const char* name, int teamNumber); // 239
	virtual int GetTeamNumber() const; // 240
	virtual const char* GetName() const; // 241
	virtual void UpdateClientData(CBasePlayer* player); // 242
	virtual bool ShouldTransmitToPlayer(CBasePlayer* recipient, CBaseEntity* entity) const; // 243
	virtual void InitializeSpawnpoints(); // 244
	virtual void AddSpawnpoint(CBaseEntity* spawnpoint); // 245
	virtual void RemoveSpawnpoint(CBaseEntity* spawnpoint); // 246
	virtual void SpawnPlayer(CBasePlayer* player); // 247
	virtual void InitializePlayers(); // 248
	virtual void AddPlayer(CBasePlayer* player); // 249
	virtual void RemovePlayer(CBasePlayer* player); // 250
	virtual int GetNumPlayers() const; // 251
	virtual CBasePlayer* GetPlayer(int index) const; // 252
	virtual int GetScore() const; // 253
	virtual void AddScore(int score); // 254
	virtual void SetScore(int score); // 255
	float GetAverageSample();
	void AppendPlayerRecords(uint8* pRecord);
protected:
	~CTeam() override;
};

#endif // SERVER_TEAM_H
