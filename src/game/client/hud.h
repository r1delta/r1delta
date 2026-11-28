//=============================================================================//
// Purpose: Borrowed native client HUD access.
//=============================================================================//
#ifndef CLIENT_HUD_H
#define CLIENT_HUD_H

// Its storage and split-screen array remain client-owned.
class CHud
{
public:
	CHud() = delete;
	CHud(const CHud&) = delete;
	CHud& operator=(const CHud&) = delete;
	~CHud() = delete;

	void* FindElement(const char* pszName);
};

#endif // CLIENT_HUD_H
