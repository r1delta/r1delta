//=============================================================================//
//
// Purpose: Account-hold recovery decision rules (engine-free, unit-tested).
//
// A duplicate-account refusal can be the first event this process sees.
// Rotate on every refusal, but bound automatic retries against a server
// that keeps refusing. Restore the original ID when leaving that server.
//
// Both platform id generators produce a non-negative decimal string (Discord
// snowflake or synthetic 19-digit fallback), so flipping the sign produces a
// derived id neither generator can emit while staying a plain decimal number.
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
// Purpose: state machine for one account-hold recovery episode
//-----------------------------------------------------------------------------
class CAccountHoldEpisode
{
public:
	static constexpr int AUTO_RETRY_LIMIT = 3;
	static constexpr uint64 HOLD_WINDOW_MS = 180000;
	// Connect packets of one attempt follow at cl_resend (5 s default).
	static constexpr uint64 ATTEMPT_GAP_MS = 15000;
	static constexpr size_t TARGET_BYTES = 24; // sizeof(netadr_t)

	enum class EVerdict
	{
		Recover,             // write DerivedId() and retry
		RotateOnly,          // write DerivedId() for a manual retry
		NotNumeric,          // platform_user_id is not a numeric id
	};

	// Identifies the logical server across P2P route changes; nullptr or empty
	// resets to per-netadr tracking.
	void SetServerIdentity(const char* const pszServerKey)
	{
		m_svServerKey = (pszServerKey && *pszServerKey) ? pszServerKey : "";
	}

	// Only the retry command is rate limited, never the ID change.
	EVerdict OnHeldRefusal(const char* const pszCurrentId, const uint64 nNowMs)
	{
		int64 nNext = 0;
		if (!CL_DeriveReleasedAccountId(pszCurrentId, nNext))
			return EVerdict::NotNumeric;

		if (!m_bActive)
		{
			m_svOriginal = pszCurrentId;
			m_bActive = true;
			m_nAttempts = 0;
		}

		++m_nAttempts;
		m_nLastAttemptMs = nNowMs;
		m_bRetryPending = true;
		m_svEpisodeServerKey = m_svServerKey;
		m_svDerived = std::to_string(nNext);
		return m_nAttempts <= AUTO_RETRY_LIMIT ? EVerdict::Recover : EVerdict::RotateOnly;
	}

	// Called right before a connect packet is built for 'pTarget' (TARGET_BYTES
	// of netadr_t). Returns true when the recovery episode ended and the caller
	// should restore OriginalId() before serializing userinfo.
	bool BeginConnectAttempt(const void* const pTarget, const uint64 nNowMs)
	{
		const bool bSameTarget = m_bHaveTarget
			&& memcmp(m_Target, pTarget, TARGET_BYTES) == 0;
		const bool bWithinAttemptGap = m_bHaveTarget
			&& nNowMs >= m_nLastConnectMs
			&& nNowMs - m_nLastConnectMs <= ATTEMPT_GAP_MS;
		const bool bSameAttempt = bSameTarget && bWithinAttemptGap;
		const bool bWithinHoldWindow = nNowMs - m_nLastAttemptMs <= HOLD_WINDOW_MS;

		memcpy(m_Target, pTarget, TARGET_BYTES);
		m_bHaveTarget = true;
		m_nLastConnectMs = nNowMs;

		if (!m_bActive)
			return false;

		const bool bSameServer = m_svServerKey == m_svEpisodeServerKey
			&& (!m_svServerKey.empty() || bSameTarget);
		m_bRetryPending = false;
		if (bSameServer && (bWithinHoldWindow || bSameAttempt))
			return false;

		m_bActive = false;
		m_svEpisodeServerKey.clear();
		return true;
	}

	bool Active() const { return m_bActive; }
	bool RetryPending() const { return m_bRetryPending; }
	const std::string& OriginalId() const { return m_svOriginal; }
	const std::string& DerivedId() const { return m_svDerived; }
	const std::string& ServerKey() const { return m_svServerKey; }
	int Attempts() const { return m_nAttempts; }
	uint64 LastAttemptMs() const { return m_nLastAttemptMs; }

private:
	int m_nAttempts = 0;
	uint64 m_nLastAttemptMs = 0;
	bool m_bActive = false;
	bool m_bRetryPending = false;
	std::string m_svOriginal;
	std::string m_svDerived;
	std::string m_svServerKey;
	std::string m_svEpisodeServerKey;
	bool m_bHaveTarget = false;
	byte m_Target[TARGET_BYTES] = {};
	uint64 m_nLastConnectMs = 0;
};

#endif // CL_ACCOUNTHOLD_LOGIC_H
