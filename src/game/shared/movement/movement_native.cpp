//=============================================================================//
//
// Purpose: Readiness of the movement VM's two modules
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/shared/movement/movement_runtime.h"

//-----------------------------------------------------------------------------
// Purpose: true once the module's hooks attached
//-----------------------------------------------------------------------------
bool Movement_DomainReady(const MovementDomain_t domain)
{
	return Movement_Native(domain).Ready();
}
