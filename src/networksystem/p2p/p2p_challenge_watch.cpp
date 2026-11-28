//=============================================================================//
//
// Purpose: Explains a plain "connect" that stays at SIGNONSTATE_CHALLENGE.
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/baseclientstate.h"
#include "networksystem/p2p/p2p_challenge_watch.h"
#include "networksystem/p2p/p2p_log.h"

#include <chrono>
#include <thread>

// Seconds after a plain connect before a silent CHALLENGE is explained.
static constexpr int P2P_CHALLENGE_WARN_SECONDS = 8;
static constexpr auto P2P_CHALLENGE_POLL = std::chrono::milliseconds(250);

//-----------------------------------------------------------------------------
// Purpose: a plain connect to a server that is neither listed nor reachable
//          directly (typically a hide_server 1 host behind NAT) leaves the
//          engine retrying the challenge with no console output
//-----------------------------------------------------------------------------
void p2p::WatchChallengeHang(std::function<bool()> stillCurrent, std::string target, std::string reason, const uint16 port)
{
	std::thread([stillCurrent = std::move(stillCurrent), target = std::move(target), reason = std::move(reason), port] {
		const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(P2P_CHALLENGE_WARN_SECONDS);

		while (std::chrono::steady_clock::now() < until)
		{
			std::this_thread::sleep_for(P2P_CHALLENGE_POLL);

			if (!stillCurrent())
				return;
		}

		if (!g_pClientState || g_pClientState->GetSignonState() != SIGNONSTATE::SIGNONSTATE_CHALLENGE)
			return;

		Log("%s has not answered the connect challenge after %d seconds (%s).\n"
			"  The server is not reachable directly. Ask the host to forward UDP port %u, to turn off hide_server so "
			"NAT traversal can help, or to send a Discord invite from a current R1Delta build.\n",
			target.c_str(), P2P_CHALLENGE_WARN_SECONDS, reason.c_str(), static_cast<unsigned>(port));
	}).detach();
}
