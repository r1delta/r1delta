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
}

void AccountHold_RunTests()
{
	TestDerivation();
	TestReasons();
	TestFirstJoinKeepsIdentity();
	TestRecoveryAfterOwnTimeout();
	TestStalenessAndLimits();
}
