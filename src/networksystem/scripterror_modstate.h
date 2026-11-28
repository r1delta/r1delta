//=============================================================================//
//
// Purpose: The running process' facts for scripterror_modding.h: the shipped
//          content manifest, whether the game's 'r1delta' tree and loaded
//          native modules match the release, and which addons are enabled.
//
// Everything expensive (hashing the content tree and the loaded DLLs) runs
// on a low-priority background thread or on the upload worker; nothing here
// runs on a game thread.
//
//=============================================================================//
#ifndef SCRIPTERROR_MODSTATE_H
#define SCRIPTERROR_MODSTATE_H

#include "networksystem/scripterror_report.h"

struct ScriptModClassification_t
{
	ScriptModding::ReasonMask_t m_nReasons = 0;

	// False when the shipped content manifest could not be read: 'core' could
	// not be checked, so an unmodded verdict is no statement about the game's
	// 'r1delta' tree.
	bool m_bManifestAvailable = false;
};

// Starts the one-per-process scan of the content tree and the loaded modules
// (idempotent, returns at once) and adds the "Modded" section to the crash
// report.
void ScriptModState_Init(void);

// Sets the modded flag of each frame and returns the game level
// classification. Blocks until the process scan finished. Worker thread only.
ScriptModClassification_t ScriptModState_Classify(vector<ScriptErrorFrame_t>& frames);

#endif // SCRIPTERROR_MODSTATE_H
