//===========================================================================//
//
// Purpose: Unit tests for account-hold recovery decision rules
//          (engine/client/cl_accounthold_logic.h).
//
//===========================================================================//
#include "core/stdafx.h"
#include "security_tests.h"
#include "engine/client/cl_accounthold_logic.h"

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
	Check(CL_ReasonIsTimeout("#DISCONNECT_TIMEDOUT") && CL_ReasonIsTimeout("Connection to server timed out")
		&& !CL_ReasonIsTimeout("Disconnect by user.") && !CL_ReasonIsTimeout(""),
		"accounthold: timeout reason detection");
	Check(CL_ReasonIsUserDisconnect("Disconnect by user.")
		&& CL_ReasonIsUserDisconnect("Disconnect: DISCONNECT BY USER.\n")
		&& !CL_ReasonIsUserDisconnect("Server is full")
		&& !CL_ReasonIsUserDisconnect(nullptr),
		"accounthold: user disconnect reason detection");
}

void TestFirstJoinKeepsIdentity()
{
	CAccountHoldEpisode episode;
	Check(episode.OnHeldRefusal(kAccount, 10 * kSecond) == CAccountHoldEpisode::EVerdict::NoEarlierConnection,
		"accounthold: refusal on first join does not recover");
	Check(!episode.Active() && episode.Attempts() == 0,
		"accounthold: nothing changed on first join");

	// Timeout at SIGNONSTATE_CHALLENGE (1) leaves nothing held on the server.
	episode.NoteTimeout(1, 20 * kSecond);
	Check(episode.OnHeldRefusal(kAccount, 21 * kSecond) == CAccountHoldEpisode::EVerdict::NoEarlierConnection,
		"accounthold: timeout at challenge stage is not our hold");
}

void TestRecoveryAfterOwnTimeout()
{
	CAccountHoldEpisode episode;
	const TestTarget_t server(7);
	const TestTarget_t other(9);

	episode.NoteTimeout(8, 100 * kSecond);
	Check(episode.OnHeldRefusal(kAccount, 105 * kSecond) == CAccountHoldEpisode::EVerdict::Recover,
		"accounthold: own timeout then refusal recovers");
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
	second.NoteTimeout(6, 0);
	Check(second.OnHeldRefusal(kAccount, kSecond) == CAccountHoldEpisode::EVerdict::Recover,
		"accounthold: second episode recovers");
	Check(!second.BeginConnectAttempt(server.bytes, 2 * kSecond),
		"accounthold: second episode retry keeps derived id");
	Check(second.BeginConnectAttempt(server.bytes, 2 * kSecond + CAccountHoldEpisode::ATTEMPT_GAP_MS + 1),
		"accounthold: connect after resend cadence gap ends episode");
}

void TestStalenessAndLimits()
{
	{
		CAccountHoldEpisode episode;
		episode.NoteTimeout(8, 0);
		Check(CAccountHoldEpisode::OWN_TIMEOUT_WINDOW_MS == 180000,
			"accounthold: hold window covers 3 minutes for server timeout + P2P reprobe");
		Check(episode.OnHeldRefusal(kAccount, 150 * kSecond) == CAccountHoldEpisode::EVerdict::Recover,
			"accounthold: refusal within 3-minute window recovers");
	}
	{
		CAccountHoldEpisode episode;
		episode.NoteTimeout(8, 0);
		Check(episode.OnHeldRefusal(kAccount, CAccountHoldEpisode::OWN_TIMEOUT_WINDOW_MS + 1)
			== CAccountHoldEpisode::EVerdict::NoEarlierConnection,
			"accounthold: stale timeout no longer explains refusal");
	}
	{
		CAccountHoldEpisode episode;
		episode.NoteTimeout(8, 0);
		uint64 nNow = kSecond;
		Check(episode.OnHeldRefusal(kAccount, nNow) == CAccountHoldEpisode::EVerdict::Recover,
			"accounthold: attempt 1");
		Check(episode.OnHeldRefusal(kDerived, nNow + kSecond) == CAccountHoldEpisode::EVerdict::Exhausted,
			"accounthold: cooldown blocks immediate repeat");
		nNow += CAccountHoldEpisode::COOLDOWN_MS;
		Check(episode.OnHeldRefusal(kDerived, nNow) == CAccountHoldEpisode::EVerdict::Recover
			&& episode.DerivedId() == "-1234567890123456790",
			"accounthold: attempt 2 steps further");
		Check(episode.OriginalId() == kAccount,
			"accounthold: original id stays first id across attempts");
		nNow += CAccountHoldEpisode::COOLDOWN_MS;
		Check(episode.OnHeldRefusal("-1234567890123456790", nNow) == CAccountHoldEpisode::EVerdict::Recover,
			"accounthold: attempt 3");
		nNow += CAccountHoldEpisode::COOLDOWN_MS;
		Check(episode.OnHeldRefusal("-1234567890123456791", nNow) == CAccountHoldEpisode::EVerdict::Exhausted,
			"accounthold: attempt limit enforced");
	}
	{
		CAccountHoldEpisode episode;
		episode.NoteTimeout(8, 0);
		Check(episode.OnHeldRefusal("not-a-number", kSecond) == CAccountHoldEpisode::EVerdict::NotNumeric
			&& !episode.Active(),
			"accounthold: non-numeric id is never rewritten");
	}
}

void TestChallengeTimeoutAfterConnectPacket()
{
	const TestTarget_t server(3);

	// Timeout at SIGNONSTATE_CHALLENGE (1) after C2S_CONNECT went out rotates:
	// server marks the slot CONNECTED on C2S_CONNECT even if S2C_CONNACCEPT is lost.
	{
		CAccountHoldEpisode episode;
		Check(!episode.BeginConnectAttempt(server.bytes, 10 * kSecond) && episode.ConnectPacketSent(),
			"accounthold: connect packet marks attempt in flight");
		episode.NoteTimeout(CAccountHoldEpisode::SIGNON_CHALLENGE, 25 * kSecond);
		Check(!episode.ConnectPacketSent(),
			"accounthold: timeout clears in-flight connect packet flag");
		Check(episode.OnHeldRefusal(kAccount, 26 * kSecond) == CAccountHoldEpisode::EVerdict::Recover
			&& episode.DerivedId() == kDerived,
			"accounthold: signon-1 timeout after connect packet rotates");
	}

	// Timeout at SIGNONSTATE_NONE (0) never rotates even after a connect packet.
	{
		CAccountHoldEpisode episode;
		episode.BeginConnectAttempt(server.bytes, 10 * kSecond);
		episode.NoteTimeout(0, 20 * kSecond);
		Check(episode.OnHeldRefusal(kAccount, 21 * kSecond) == CAccountHoldEpisode::EVerdict::NoEarlierConnection,
			"accounthold: signon-0 timeout does not rotate");
	}

	// Explicit server reject clears in-flight flag so immediate cleanup cannot arm rotation.
	{
		CAccountHoldEpisode episode;
		episode.BeginConnectAttempt(server.bytes, 10 * kSecond);
		episode.NoteConnectRejected();
		Check(!episode.ConnectPacketSent(),
			"accounthold: connect rejection clears in-flight connect packet flag");
		episode.NoteTimeout(CAccountHoldEpisode::SIGNON_CHALLENGE, 12 * kSecond);
		Check(episode.OnHeldRefusal(kAccount, 13 * kSecond) == CAccountHoldEpisode::EVerdict::NoEarlierConnection,
			"accounthold: signon-1 timeout after connect rejection does not rotate");
	}

	// After a stale timeout, another signon-1 timeout with NO new connect packet does not re-arm.
	{
		CAccountHoldEpisode episode;
		episode.BeginConnectAttempt(server.bytes, 10 * kSecond);
		episode.NoteTimeout(CAccountHoldEpisode::SIGNON_CHALLENGE, 20 * kSecond);
		const uint64 nAfterWindow = 20 * kSecond + CAccountHoldEpisode::OWN_TIMEOUT_WINDOW_MS + 10 * kSecond;
		episode.NoteTimeout(CAccountHoldEpisode::SIGNON_CHALLENGE, nAfterWindow);
		Check(episode.OnHeldRefusal(kAccount, nAfterWindow + kSecond) == CAccountHoldEpisode::EVerdict::NoEarlierConnection,
			"accounthold: signon-1 timeout without a new connect packet does not re-arm");
	}
}

void TestVoluntaryDisconnectRecovery()
{
	const TestTarget_t server(5);

	CAccountHoldEpisode episode;
	episode.BeginConnectAttempt(server.bytes, 10 * kSecond);
	episode.NoteLostConnection(12 * kSecond);
	Check(!episode.ConnectPacketSent(),
		"accounthold: lost connection clears in-flight connect packet flag");
	Check(episode.OnHeldRefusal(kAccount, 15 * kSecond) == CAccountHoldEpisode::EVerdict::Recover
		&& episode.DerivedId() == kDerived,
		"accounthold: voluntary disconnect after connect allows rotation");

	// Voluntary disconnect window also expires after OWN_TIMEOUT_WINDOW_MS.
	CAccountHoldEpisode stale;
	stale.NoteLostConnection(0);
	Check(stale.OnHeldRefusal(kAccount, CAccountHoldEpisode::OWN_TIMEOUT_WINDOW_MS + 1)
		== CAccountHoldEpisode::EVerdict::NoEarlierConnection,
		"accounthold: stale voluntary disconnect does not rotate");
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
		episode.NoteTimeout(CAccountHoldEpisode::SIGNON_CHALLENGE, 20 * kSecond);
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
		episode.NoteLostConnection(10 * kSecond);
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
		episode.NoteTimeout(8, 10 * kSecond);
		Check(episode.OnHeldRefusal(kAccount, 12 * kSecond) == CAccountHoldEpisode::EVerdict::Recover,
			"accounthold: armed episode before direct connect switch");
		Check(!episode.BeginConnectAttempt(routeTurn.bytes, 13 * kSecond),
			"accounthold: retry keeps derived id");
		episode.SetServerIdentity(nullptr);
		Check(episode.BeginConnectAttempt(otherServer.bytes, 15 * kSecond)
			&& !episode.Active() && episode.OriginalId() == kAccount,
			"accounthold: cleared server identity with different target restores original id");
	}

	// Same server key restores original id once the hold window expires (even after a later disconnect).
	{
		CAccountHoldEpisode episode;
		episode.SetServerIdentity("server-a");
		episode.NoteTimeout(8, 10 * kSecond);
		Check(episode.OnHeldRefusal(kAccount, 12 * kSecond) == CAccountHoldEpisode::EVerdict::Recover,
			"accounthold: episode starts at t=10s hold");
		Check(!episode.BeginConnectAttempt(routeTurn.bytes, 13 * kSecond),
			"accounthold: retry connects with derived id");
		const uint64 nAfterMatch = 10 * kSecond + CAccountHoldEpisode::OWN_TIMEOUT_WINDOW_MS + 60 * kSecond;
		episode.NoteLostConnection(nAfterMatch);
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
	TestFirstJoinKeepsIdentity();
	TestRecoveryAfterOwnTimeout();
	TestStalenessAndLimits();
	TestChallengeTimeoutAfterConnectPacket();
	TestVoluntaryDisconnectRecovery();
	TestLogicalServerIdentityAcrossP2PRoutes();
}
