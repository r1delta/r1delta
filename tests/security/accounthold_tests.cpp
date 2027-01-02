//===========================================================================//
//
// Purpose: Unit tests for account-hold recovery decision rules
//          (engine/client/cl_accounthold_logic.h).
//
//===========================================================================//
#include "core/stdafx.h"
#include "security_tests.h"
#include "engine/client/cl_accounthold_logic.h"
#include "engine/sv_mute.h"

namespace
{
constexpr char kAccount[] = "1234567890123456789";
constexpr char kDerived[] = "-1234567890123456789";
constexpr uint64 kSecond = 1000;

struct TestTarget_t
{
	byte bytes[CAccountHoldEpisode::TARGET_BYTES];
	explicit TestTarget_t(const byte nTag) { memset(bytes, nTag, sizeof(bytes)); }
};

void TestDerivation()
{
	int64 nNext = 0;
	Check(CL_DeriveReleasedAccountId(kAccount, nNext) && nNext == -1234567890123456789LL,
		"accounthold: positive id flips its sign");
	Check(CL_DeriveReleasedAccountId(kDerived, nNext) && nNext == -1234567890123456790LL,
		"accounthold: refused derived id steps one further");
	Check(!CL_DeriveReleasedAccountId("12ab", nNext) && !CL_DeriveReleasedAccountId("", nNext)
		&& !CL_DeriveReleasedAccountId(nullptr, nNext),
		"accounthold: non-numeric ids are not derived");
	Check(CL_DeriveReleasedAccountId("9223372036854775807", nNext) && nNext == -9223372036854775807LL
		&& CL_DeriveReleasedAccountId("-9223372036854775807", nNext) && nNext == INT64_MIN,
		"accounthold: signed id boundaries derive without overflow");
	Check(!CL_DeriveReleasedAccountId("-9223372036854775808", nNext)
		&& !CL_DeriveReleasedAccountId("9223372036854775808", nNext)
		&& !CL_DeriveReleasedAccountId("-9223372036854775809", nNext),
		"accounthold: exhausted and out-of-range ids are not derived");
	Check(CL_IsDerivedAccountId(kDerived) && CL_IsDerivedAccountId("-9000000000000000001"),
		"accounthold: derived ids are recognized");
	Check(!CL_IsDerivedAccountId(kAccount) && !CL_IsDerivedAccountId("-123")
		&& !CL_IsDerivedAccountId("-12345678901x") && !CL_IsDerivedAccountId(nullptr),
		"accounthold: plain, short and malformed ids are not derived ids");
}

void TestReasons()
{
	Check(CL_ReasonIsHeldAccount("Player's account is already on the server")
		&& CL_ReasonIsHeldAccount("Connection rejected: Player's account is ALREADY ON THE SERVER")
		&& !CL_ReasonIsHeldAccount("Server is full") && !CL_ReasonIsHeldAccount(nullptr),
		"accounthold: held account reason detection");
	Check(CL_ReasonIsHeldAccount("#AccountAlreadyOnServer")
		&& !CL_ReasonIsHeldAccount("#DISCONNECT_TIMEDOUT")
		&& !CL_ReasonIsHeldAccount("Disconnect by user.")
		&& !CL_ReasonIsHeldAccount("Kicked and banned"),
		"accounthold: only a duplicate-account refusal triggers rotation");
}

void TestRepeatedRefusals()
{
	CAccountHoldEpisode episode;
	const TestTarget_t server(1);
	const TestTarget_t other(2);
	episode.BeginConnectAttempt(server.bytes, 0);
	std::string current = kAccount;
	for (int attempt = 1; attempt <= CAccountHoldEpisode::AUTO_RETRY_LIMIT + 2; ++attempt)
	{
		const auto verdict = episode.OnHeldRefusal(current.c_str(), kSecond);
		Check(verdict == (attempt <= CAccountHoldEpisode::AUTO_RETRY_LIMIT
				? CAccountHoldEpisode::EVerdict::Recover : CAccountHoldEpisode::EVerdict::RotateOnly),
			"accounthold: only automatic retries stop at the limit");
		Check(episode.OriginalId() == kAccount && episode.DerivedId() == std::to_string(-1234567890123456789LL - (attempt - 1)),
			"accounthold: every refusal rotates, including first join and immediate repeats");
		current = episode.DerivedId();
		Check(!episode.BeginConnectAttempt(server.bytes, kSecond),
			"accounthold: the new id is used on the next packet");
	}
	Check(episode.BeginConnectAttempt(other.bytes, 2 * kSecond)
		&& episode.OnHeldRefusal(kAccount, 2 * kSecond) == CAccountHoldEpisode::EVerdict::Recover,
		"accounthold: another server has its own retry budget");
}

void TestDirectConnectionRecovery()
{
	CAccountHoldEpisode episode;
	const TestTarget_t server(7);
	const TestTarget_t other(9);

	episode.BeginConnectAttempt(server.bytes, 100 * kSecond);
	Check(episode.OnHeldRefusal(kAccount, 105 * kSecond) == CAccountHoldEpisode::EVerdict::Recover,
		"accounthold: direct join refusal recovers without timeout history");
	Check(episode.Active() && episode.DerivedId() == kDerived && episode.OriginalId() == kAccount,
		"accounthold: derived and original ids preserved");

	Check(!episode.BeginConnectAttempt(server.bytes, 106 * kSecond),
		"accounthold: recovery retry keeps derived id");
	Check(!episode.BeginConnectAttempt(server.bytes, 111 * kSecond)
		&& !episode.BeginConnectAttempt(server.bytes, 116 * kSecond),
		"accounthold: resends of same attempt keep derived id");
	Check(episode.Active(), "accounthold: episode remains active during resends");

	Check(episode.BeginConnectAttempt(other.bytes, 120 * kSecond),
		"accounthold: different target ends episode and restores original id");
	Check(!episode.Active() && episode.OriginalId() == kAccount,
		"accounthold: episode ended with original id available");
	Check(!episode.BeginConnectAttempt(other.bytes, 121 * kSecond),
		"accounthold: inactive episode does not restore again");

	CAccountHoldEpisode second;
	second.BeginConnectAttempt(server.bytes, 0);
	Check(second.OnHeldRefusal(kAccount, kSecond) == CAccountHoldEpisode::EVerdict::Recover,
		"accounthold: second episode recovers");
	Check(!second.BeginConnectAttempt(server.bytes, 2 * kSecond),
		"accounthold: second episode retry keeps derived id");
	Check(second.BeginConnectAttempt(server.bytes, 2 * kSecond + CAccountHoldEpisode::HOLD_WINDOW_MS + 1),
		"accounthold: direct connect after hold expiry restores original id");
}

void TestPendingRetryScope()
{
	CAccountHoldEpisode episode;
	const TestTarget_t server(1);
	const TestTarget_t other(2);
	episode.BeginConnectAttempt(server.bytes, kSecond);
	Check(episode.OnHeldRefusal("not-a-number", kSecond) == CAccountHoldEpisode::EVerdict::NotNumeric
		&& !episode.Active(), "accounthold: non-numeric id is not a valid account");
	Check(episode.OnHeldRefusal(kAccount, 600 * kSecond) == CAccountHoldEpisode::EVerdict::Recover
		&& episode.DerivedId() == kDerived, "accounthold: a late refusal still rotates");
	Check(episode.BeginConnectAttempt(other.bytes, 601 * kSecond) && !episode.Active(),
		"accounthold: manual connect to a different address does not inherit a pending rotation");
}

void TestNameCollisionAcrossReconnect()
{
	CAccountHoldEpisode episode;
	const TestTarget_t first(1), retry(2), nextMap(3);
	episode.SetServerIdentity("203.0.113.10:37015");
	episode.BeginConnectAttempt(first.bytes, 0);
	episode.OnHeldRefusal(kAccount, kSecond);
	Check(!episode.BeginConnectAttempt(retry.bytes, 2 * kSecond) && episode.DerivedId() == kDerived,
		"reconnect: new route keeps the rotated id while the old channel is connected");

	using Action = ENameCollisionAction;
	const char* slots[] = { "PILOT", "(1)Pilot", "(2)Pilot" };
	const auto nameAt = [&](int i) { return slots[i]; };
	Check(SV_CheckNameCollision(slots[2], "Pilot", true, 3, nameAt) == Action::Keep,
		"reconnect: an existing owner reserves its name case-insensitively");
	Check(!episode.BeginConnectAttempt(nextMap.bytes, 5 * kSecond) && episode.Active(),
		"reconnect: changing maps and routes does not undo account recovery");
	slots[1] = nullptr;
	Check(SV_CheckNameCollision(slots[2], "Pilot", true, 3, nameAt) == Action::Keep,
		"reconnect: clearing a numbered slot cannot displace the original owner");
	slots[0] = nullptr;
	Check(SV_CheckNameCollision(slots[2], "Pilot", false, 3, nameAt) == Action::WaitForActivation,
		"reconnect: wait for the new map's player entity");
	Check(SV_CheckNameCollision(slots[2], "Pilot", true, 3, nameAt) == Action::Restore,
		"reconnect: the last lingering slot cleared, restore the requested name");
	slots[0] = "Pilot";
	Check(SV_CheckNameCollision(slots[2], "Pilot", true, 3, nameAt) == Action::Keep,
		"reconnect: recheck ownership after a slot was reused");
	Check(SV_CheckNameCollision(slots[2], "(2)Pilot", true, 3, nameAt) == Action::Keep,
		"reconnect: do not strip a literal prefix");
}

void TestLogicalServerIdentityAcrossP2PRoutes()
{
	const TestTarget_t routeTurn(1);
	const TestTarget_t routeIroh(2);
	const TestTarget_t routePunch(3);
	const TestTarget_t otherServer(4);

	// Same logical server key keeps derived id across different netadr_t routes and retry.
	{
		CAccountHoldEpisode episode;
		episode.SetServerIdentity("203.0.113.10:37015");
		episode.BeginConnectAttempt(routeTurn.bytes, 10 * kSecond);
		Check(episode.OnHeldRefusal(kAccount, 22 * kSecond) == CAccountHoldEpisode::EVerdict::Recover
			&& episode.RetryPending(),
			"accounthold: P2P server refusal arms pending retry");

		// Re-stating the same logical server identity during retry preserves pending state.
		episode.SetServerIdentity("203.0.113.10:37015");
		Check(episode.RetryPending(),
			"accounthold: same server identity keeps retry pending");

		Check(!episode.BeginConnectAttempt(routeIroh.bytes, 25 * kSecond)
			&& episode.Active() && !episode.RetryPending(),
			"accounthold: retry on new P2P route netadr keeps derived id");
		Check(!episode.BeginConnectAttempt(routePunch.bytes, 50 * kSecond) && episode.Active(),
			"accounthold: subsequent P2P route switch with same server key keeps derived id");

		// Switching to a genuinely different server key ends the episode and restores original id.
		episode.SetServerIdentity("198.51.100.20:37015");
		Check(episode.BeginConnectAttempt(otherServer.bytes, 55 * kSecond)
			&& !episode.Active() && episode.OriginalId() == kAccount,
			"accounthold: different server key ends episode and restores original id");
	}

	// Switching server key even while retry is pending ends the episode.
	{
		CAccountHoldEpisode episode;
		episode.SetServerIdentity("server-a");
		Check(episode.OnHeldRefusal(kAccount, 12 * kSecond) == CAccountHoldEpisode::EVerdict::Recover,
			"accounthold: armed episode on server-a");
		episode.SetServerIdentity("server-b");
		Check(episode.BeginConnectAttempt(otherServer.bytes, 14 * kSecond)
			&& !episode.Active() && !episode.RetryPending() && episode.OriginalId() == kAccount,
			"accounthold: switching to another server key cancels pending retry and restores id");
	}

	// Clearing server identity (direct connect) to a different target ends the episode.
	{
		CAccountHoldEpisode episode;
		episode.SetServerIdentity("server-a");
		Check(episode.OnHeldRefusal(kAccount, 12 * kSecond) == CAccountHoldEpisode::EVerdict::Recover,
			"accounthold: armed episode before direct connect switch");
		Check(!episode.BeginConnectAttempt(routeTurn.bytes, 13 * kSecond),
			"accounthold: retry keeps derived id");
		episode.SetServerIdentity(nullptr);
		Check(episode.BeginConnectAttempt(otherServer.bytes, 15 * kSecond)
			&& !episode.Active() && episode.OriginalId() == kAccount,
			"accounthold: cleared server identity with different target restores original id");
	}

	// A completed match must not leave a derived ID on the next session.
	{
		CAccountHoldEpisode episode;
		episode.SetServerIdentity("server-a");
		Check(episode.OnHeldRefusal(kAccount, 12 * kSecond) == CAccountHoldEpisode::EVerdict::Recover,
			"accounthold: episode starts at the refusal");
		Check(!episode.BeginConnectAttempt(routeTurn.bytes, 13 * kSecond),
			"accounthold: retry connects with derived id");
		const uint64 nAfterMatch = 12 * kSecond + CAccountHoldEpisode::HOLD_WINDOW_MS + 60 * kSecond;
		Check(episode.BeginConnectAttempt(routeIroh.bytes, nAfterMatch + 2 * kSecond)
			&& !episode.Active() && episode.OriginalId() == kAccount,
			"accounthold: reconnect to same server after hold window expires restores original id");
	}
}
}

void AccountHold_RunTests()
{
	TestDerivation();
	TestReasons();
	TestRepeatedRefusals();
	TestDirectConnectionRecovery();
	TestPendingRetryScope();
	TestNameCollisionAcrossReconnect();
	TestLogicalServerIdentityAcrossP2PRoutes();
}
