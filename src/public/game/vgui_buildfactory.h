#ifndef VGUI_BUILDFACTORY_H
#define VGUI_BUILDFACTORY_H
#include "tier0/platform.h"

//-----------------------------------------------------------------------------
// vgui::CBuildFactoryHelper as the client lays it out: names a panel class
// that resource files can create. The constructor pushes the helper onto a
// singly linked list.
//-----------------------------------------------------------------------------
struct CBuildFactoryHelper
{
	CBuildFactoryHelper* m_pNext;
	void* m_pUnknown08;
	void* (*m_CreateFunc)();
	const char* m_pClassName;
};
static_assert(offsetof(CBuildFactoryHelper, m_CreateFunc) == 0x10);
static_assert(offsetof(CBuildFactoryHelper, m_pClassName) == 0x18);

#endif // VGUI_BUILDFACTORY_H
