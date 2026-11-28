//=============================================================================//
//
// Purpose: Account-hold recovery decision rules (engine-free, unit-tested).
//
// A server refuses a join with "Player's account is already on the server"
// while it still holds the platform_user_id of a connection of ours that died
// in a timeout (for example a P2P route that dropped during map load).
//
// Both platform id generators produce a non-negative decimal string (Discord
// snowflake or synthetic 19-digit fallback), so flipping the sign produces a
// derived id neither generator can emit while staying a plain decimal number.
//
// The refusal text alone proves nothing: a first join against an account
// online elsewhere sends the same text. Recovery therefore runs only when this
// process itself lost an accepted connection (signon >= CONNECTED) to a
// timeout within the last 2 minutes, and restores the original id as soon as
// the connection attempt that needed the derived id is over.
//
//=============================================================================//
#ifndef CL_ACCOUNTHOLD_LOGIC_H
#define CL_ACCOUNTHOLD_LOGIC_H

#include "tier0/platform.h"
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <string>

//-----------------------------------------------------------------------------
// Purpose: derives the next account id to offer: a positive id is negated,
//          otherwise stepped one lower so no value is offered twice
// Output : false for a non-integer or an id with no representable successor
//-----------------------------------------------------------------------------
inline bool CL_DeriveReleasedAccountId(const char* const pszId, int64& nOut)
{
	if (!pszId || !*pszId)
		return false;

	char* pszEnd = nullptr;
	errno = 0;
	const int64 nValue = strtoll(pszId, &pszEnd, 10);

	if (pszEnd == pszId || *pszEnd != '\0' || errno == ERANGE || nValue == INT64_MIN)
		return false;

	nOut = nValue > 0 ? -nValue : nValue - 1;
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: true for a derived id written by account-hold recovery ('-' followed
//          by at least 10 decimal digits)
//-----------------------------------------------------------------------------
inline bool CL_IsDerivedAccountId(const char* const pszId)
{
	if (!pszId || pszId[0] != '-')
		return false;

	size_t nDigits = 0;
	for (const char* p = pszId + 1; *p; ++p, ++nDigits)
	{
		if (*p < '0' || *p > '9')
			return false;
	}

	return nDigits >= 10;
}

inline bool CL_ContainsNoCase(const char* const pszText, const char* const pszNeedle)
{
	if (!pszText || !pszNeedle || !*pszNeedle)
		return false;

	const size_t nLength = strlen(pszNeedle);
	for (const char* p = pszText; *p; ++p)
	{
		size_t i = 0;
		while (i < nLength && p[i] && (p[i] | 0x20) == (pszNeedle[i] | 0x20))
			++i;

		if (i == nLength)
			return true;
	}

	return false;
}

//-----------------------------------------------------------------------------
// Purpose: true when a server refusal says the connecting account is held
//-----------------------------------------------------------------------------
inline bool CL_ReasonIsHeldAccount(const char* const pszReason)
{
	return CL_ContainsNoCase(pszReason, "already on the server")
		|| CL_ContainsNoCase(pszReason, "AccountAlreadyOnServer");
}

//-----------------------------------------------------------------------------
// Purpose: true when a disconnect reason describes a connection timeout
//-----------------------------------------------------------------------------
inline bool CL_ReasonIsTimeout(const char* const pszReason)
{
	return CL_ContainsNoCase(pszReason, "DISCONNECT_TIMEDOUT")
		|| CL_ContainsNoCase(pszReason, "timed out");
}

//-----------------------------------------------------------------------------
// Purpose: state machine for one account-hold recovery episode
//-----------------------------------------------------------------------------
class CAccountHoldEpisode
{
public:
	// Engine SIGNONSTATE_CONNECTED: first state where the server holds our account.
	static constexpr int SIGNON_CONNECTED = 2;
	static constexpr int ATTEMPT_LIMIT = 3;
	static constexpr uint64 COOLDOWN_MS = 5000;
	static constexpr uint64 ATTEMPT_WINDOW_MS = 600000;
	// How long after our own accepted connection timed out a refusal can be our hold.
	static constexpr uint64 OWN_TIMEOUT_WINDOW_MS = 120000;
	// Connect packets of one attempt follow at cl_resend (5 s default).
	static constexpr uint64 ATTEMPT_GAP_MS = 15000;
	static constexpr size_t TARGET_BYTES = 24; // sizeof(netadr_t)

	enum class EVerdict
	{
		Recover,             // write DerivedId() and retry
		NoEarlierConnection, // no accepted connection of ours timed out recently
		Exhausted,           // attempt limit or cooldown
		NotNumeric,          // platform_user_id is not a numeric id
	};

	// Records a timeout disconnect seen while at 'nSignonState'.
	void NoteTimeout(const int nSignonState, const uint64 nNowMs)
	{
		if (nSignonState < SIGNON_CONNECTED)
			return;

		m_bHaveTimeout = true;
		m_nTimeoutMs = nNowMs;
	}

	// Evaluates a held-account refusal against the current platform_user_id.
	EVerdict OnHeldRefusal(const char* const pszCurrentId, const uint64 nNowMs)
	{
		int64 nNext = 0;
		if (!CL_DeriveReleasedAccountId(pszCurrentId, nNext))
			return EVerdict::NotNumeric;

		if (!m_bHaveTimeout || nNowMs - m_nTimeoutMs > OWN_TIMEOUT_WINDOW_MS)
			return EVerdict::NoEarlierConnection;

		if (m_nLastAttemptMs && nNowMs - m_nLastAttemptMs > ATTEMPT_WINDOW_MS)
			m_nAttempts = 0;

		if (m_nAttempts >= ATTEMPT_LIMIT || (m_nLastAttemptMs && nNowMs - m_nLastAttemptMs < COOLDOWN_MS))
			return EVerdict::Exhausted;

		if (!m_bActive)
		{
			m_svOriginal = pszCurrentId;
			m_bActive = true;
		}

		++m_nAttempts;
		m_nLastAttemptMs = nNowMs;
		m_bRetryPending = true;
		m_svDerived = std::to_string(nNext);
		return EVerdict::Recover;
	}

	// Called right before a connect packet is built for 'pTarget' (TARGET_BYTES
	// of netadr_t). Returns true when the recovery episode ended and the caller
	// should restore OriginalId() before serializing userinfo.
	bool BeginConnectAttempt(const void* const pTarget, const uint64 nNowMs)
	{
		const bool bSameAttempt = m_bHaveTarget
			&& memcmp(m_Target, pTarget, TARGET_BYTES) == 0
			&& nNowMs - m_nLastConnectMs <= ATTEMPT_GAP_MS;

		memcpy(m_Target, pTarget, TARGET_BYTES);
		m_bHaveTarget = true;
		m_nLastConnectMs = nNowMs;

		if (!m_bActive)
			return false;

		if (m_bRetryPending)
		{
			m_bRetryPending = false;
			return false;
		}

		if (bSameAttempt)
			return false;

		m_bActive = false;
		return true;
	}

	bool Active() const { return m_bActive; }
	const std::string& OriginalId() const { return m_svOriginal; }
	const std::string& DerivedId() const { return m_svDerived; }
	int Attempts() const { return m_nAttempts; }
	uint64 LastAttemptMs() const { return m_nLastAttemptMs; }

private:
	bool m_bHaveTimeout = false;
	uint64 m_nTimeoutMs = 0;
	int m_nAttempts = 0;
	uint64 m_nLastAttemptMs = 0;
	bool m_bActive = false;
	bool m_bRetryPending = false;
	std::string m_svOriginal;
	std::string m_svDerived;
	bool m_bHaveTarget = false;
	byte m_Target[TARGET_BYTES] = {};
	uint64 m_nLastConnectMs = 0;
};

#endif // CL_ACCOUNTHOLD_LOGIC_H
