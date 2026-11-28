//========= Copyright Valve Corporation, All rights reserved. ============//
#ifndef VGUI_CONTROLS_LABEL_H
#define VGUI_CONTROLS_LABEL_H
#ifdef _WIN32
#pragma once
#endif

#include "tier0/platform.h"

namespace vgui
{
// Borrowed native Label view. No panel layout or virtual table is declared here;
// native code alone constructs, owns and destroys these controls.
class Label
{
public:
	Label() = delete;
	Label(const Label&) = delete;
	Label& operator=(const Label&) = delete;
	~Label() = delete;

	void SetText(const wchar_t* pwszText, bool bClearUnlocalizedSymbol);
	void SetText(const char* pszText, const char* const* ppFormatArgs, size_t nFormatArgs);
};
}

#endif // VGUI_CONTROLS_LABEL_H
