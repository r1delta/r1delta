//=============================================================================//
//
// Purpose: Explains a plain "connect" that stays at SIGNONSTATE_CHALLENGE.
//
//=============================================================================//
#ifndef NETWORKSYSTEM_P2P_P2P_CHALLENGE_WATCH_H
#define NETWORKSYSTEM_P2P_P2P_CHALLENGE_WATCH_H

#include "tier0/platform.h"
#include <functional>
#include <string>

namespace p2p
{

// After the engine was told to "connect <target>" directly, waits a few
// seconds and, if the client is still at SIGNONSTATE_CHALLENGE and
// stillCurrent() still holds, prints why the server did not answer and what
// its host can do. The engine itself prints nothing while it retries the
// challenge forever. Runs on its own thread; reason names why no route
// assistance was used.
void WatchChallengeHang(std::function<bool()> stillCurrent, std::string target, std::string reason, uint16 port);

} // namespace p2p

#endif // NETWORKSYSTEM_P2P_P2P_CHALLENGE_WATCH_H
