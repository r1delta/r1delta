//=============================================================================//
//
// Purpose: The P2P layer's interface to the rest of the SDK (ban filter,
//          Discord invites).
//
//=============================================================================//
#include "core/stdafx.h"
#include "networksystem/p2p.h"
#include "networksystem/p2p/p2p.h"
#include "networksystem/p2p/p2p_connect.h"
#include "networksystem/p2p/p2p_identity.h"
#include "networksystem/p2p/p2p_invite.h"
#include "networksystem/p2p/p2p_mux.h"
#include "networksystem/p2p/p2p_server.h"

bool P2P_GetAttestedIPv4(const uint8 pAddress[16], uint32& nIPv4)
{
	return p2p::IsEnabled() && p2p::LookupIdentityIpv4(pAddress, nIPv4);
}

std::string P2P_GetInviteSecret(const uint8 pAddress[16], const uint16 nPort)
{
	if (!p2p::IsEnabled() || nPort == 0)
		return std::string();

	p2p::Ipv6Bytes address;
	std::memcpy(address.data(), pAddress, address.size());

	// The target delta_connect was given, or the invite of the overlay peer.
	std::string svSecret = p2p::ClientInviteTarget(address, nPort);

	if (svSecret.empty())
	{
		if (p2p::IsOverlayAddress(address.data()))
		{
			svSecret = p2p::PeerInviteTarget(address, nPort);
			if (svSecret.empty())
			{
				Msg(eDLL_T::CLIENT, "Discord: No portable invite for this live overlay peer; target unavailable, unsupported, or exceeds 127 bytes.\n");
				return std::string();
			}
		}
		else if (p2p::IsEosFakeAddress(address.data()))
		{
			svSecret = p2p::FormatIpv6Connect(address, nPort);
		}
		else
		{
			// A server joined directly: the caller's own address form applies.
			return std::string();
		}
	}

	if (svSecret.size() > P2P_INVITE_SECRET_MAX_LENGTH)
	{
		Msg(eDLL_T::CLIENT, "Discord: Portable invite exceeds Discord's 127-byte limit; not advertising.\n");
		return std::string();
	}

	if (!p2p::ParseInviteTarget(svSecret))
	{
		Msg(eDLL_T::CLIENT, "Discord: Invalid portable invite target; not advertising.\n");
		return std::string();
	}

	return svSecret;
}

std::string P2P_GetHostInviteSecret(const uint16 nPort, bool& bPending)
{
	bPending = false;

	if (!p2p::IsEnabled())
		return std::string();

	const std::string svSecret = p2p::ServerHostInvite(nPort, &bPending);

	if (svSecret.empty())
		return std::string();

	// The joiner revalidates it; never publish what ParseInviteTarget refuses.
	if (svSecret.size() > P2P_INVITE_SECRET_MAX_LENGTH || !p2p::ParseInviteTarget(svSecret))
	{
		Msg(eDLL_T::CLIENT, "Discord: Invalid host invite; falling back to ip:port.\n");
		return std::string();
	}

	return svSecret;
}

bool P2P_GetInviteCommand(const char* const pszSecret, std::string& svCommand)
{
	svCommand.clear();

	if (!p2p::IsEnabled() || !pszSecret)
		return false;

	const size_t nLength = strnlen(pszSecret, P2P_INVITE_SECRET_MAX_LENGTH + 1);
	const std::optional<p2p::InviteTarget> target = p2p::ParseInviteTarget(std::string_view(pszSecret, nLength));

	if (!target)
		return false;

	svCommand = p2p::InviteConnectCommand(*target);
	return !svCommand.empty();
}
