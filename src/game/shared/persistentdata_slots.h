#pragma once

namespace PersistentDataSlots {

constexpr int kMaximumSupportedClients = 64;

// The engine reserves its last client slot for the replay proxy: slot 18 with
// the stock 19 slots, slot 64 with the SDK's 65 (MaxPlayers_GetServerSlotCount).
constexpr int ReplayPlayerSlot(int serverSlots)
{
	return serverSlots - 1;
}

constexpr bool IsValidPlayerSlot(int playerSlot, int maxClients)
{
	return maxClients > 0
		&& maxClients <= kMaximumSupportedClients
		&& playerSlot >= 0
		&& playerSlot < maxClients;
}

constexpr bool IsReplayPlayerSlot(int playerSlot, int serverSlots)
{
	return playerSlot == ReplayPlayerSlot(serverSlots);
}

}
