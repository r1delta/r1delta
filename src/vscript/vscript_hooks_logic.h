//=============================================================================//
//
// Purpose: Engine-free ordering, duplicate and phase rules of the Squirrel
//          mod hook API (vscript/vscript_hooks.cpp).
//
//=============================================================================//
#ifndef VSCRIPT_HOOKS_LOGIC_H
#define VSCRIPT_HOOKS_LOGIC_H

#include <cstdint>
#include <string>

namespace ScriptHooksLogic
{
struct HookKey
{
	std::string m_svTarget;
	std::string m_svModId;
	std::uint64_t m_nCallbackPtr = 0;
	std::uint32_t m_nCallbackType = 0;
	bool m_bPost = false;
};

struct HookOrder
{
	int m_nPriority = 0;
	std::string m_svModId;
	std::uint64_t m_nOrder = 0;
};

// Case-insensitive "pre"/"before" and "post"/"after".
inline bool ParsePhase(const char* const pszPhase, bool& bPost)
{
	if (!pszPhase)
		return false;

	std::string sv;
	sv.reserve(8);

	for (const char* p = pszPhase; *p; ++p)
	{
		const char c = *p;

		sv.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c);
	}

	if (sv == "pre" || sv == "before")
	{
		bPost = false;
		return true;
	}

	if (sv == "post" || sv == "after")
	{
		bPost = true;
		return true;
	}

	return false;
}

inline int CompareModId(const std::string& a, const std::string& b)
{
	const std::size_t nMin = a.size() < b.size() ? a.size() : b.size();

	for (std::size_t i = 0; i < nMin; ++i)
	{
		char ca = a[i];
		char cb = b[i];

		if (ca >= 'A' && ca <= 'Z')
			ca = static_cast<char>(ca - 'A' + 'a');
		if (cb >= 'A' && cb <= 'Z')
			cb = static_cast<char>(cb - 'A' + 'a');

		if (ca != cb)
			return ca < cb ? -1 : 1;
	}

	if (a.size() != b.size())
		return a.size() < b.size() ? -1 : 1;

	return a.compare(b);
}

// Lower priority runs first; ties by mod id, then registration order.
inline bool HookOrderLess(const HookOrder& a, const HookOrder& b)
{
	if (a.m_nPriority != b.m_nPriority)
		return a.m_nPriority < b.m_nPriority;

	const int nMod = CompareModId(a.m_svModId, b.m_svModId);

	if (nMod != 0)
		return nMod < 0;

	return a.m_nOrder < b.m_nOrder;
}

inline bool SameHookKey(const HookKey& a, const HookKey& b)
{
	return a.m_bPost == b.m_bPost
		&& a.m_svTarget == b.m_svTarget
		&& a.m_svModId == b.m_svModId
		&& a.m_nCallbackType == b.m_nCallbackType
		&& a.m_nCallbackPtr == b.m_nCallbackPtr;
}
}

#endif // VSCRIPT_HOOKS_LOGIC_H
