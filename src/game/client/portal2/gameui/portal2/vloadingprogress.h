//========= Copyright © 1996-2008, Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
//=====================================================================================//

#ifndef __VLOADINGPROGRESS_H__
#define __VLOADINGPROGRESS_H__

#include "game/client/portal2/gameui/portal2/basemodframe.h"

namespace BaseModUI {

class LoadingProgress : public CBaseModFrame
{

public:
	static void PaintBackground(LoadingProgress* progress);
	static void SetupControlStates(LoadingProgress* progress, const char* pszLevelName, const char* pszGameMode);

	virtual void		Close();


protected:
	LoadingProgress() = delete;
	~LoadingProgress() override;
	virtual void		OnThink();
	virtual void		ApplySchemeSettings( vgui::IScheme *pScheme );
	virtual void		PaintBackground();
	virtual void		PostChildPaint();

private:
	struct BackgroundImage_t
	{
		int m_nTextureID;
		bool m_bOwnedByPanel;
	};
};

};

#endif // __VLOADINGPROGRESS_H__