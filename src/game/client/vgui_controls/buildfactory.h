#ifndef BUILDFACTORY_H
#define BUILDFACTORY_H
#include "game/vgui_buildfactory.h"

/* ==== BUILDFACTORY ==================================================================================================================================================== */
// The "ListPanel" factory function: new vgui::ListPanel(nullptr, nullptr).
inline void*(*v_Create_ListPanel)();

// CBuildFactoryHelper::m_sHelpers
inline CBuildFactoryHelper** g_ppBuildFactoryHelpers;


#endif // BUILDFACTORY_H
