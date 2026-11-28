//========= Copyright Valve Corporation, All rights reserved. ============//
#ifndef GAME_CLIENT_VIEWRENDER_H
#define GAME_CLIENT_VIEWRENDER_H

struct RenderViewSetup;

// Native CViewRender instance view. No SDK construction or virtual additions.
class CViewRender
{
public:
	void ViewDrawScene(const RenderViewSetup* pView, void* pArg3, void* pArg4,
		bool bArg5, void* pArg6, void* pArg7);

protected:
	CViewRender() = delete;
	~CViewRender() = default;
};

#endif // GAME_CLIENT_VIEWRENDER_H
