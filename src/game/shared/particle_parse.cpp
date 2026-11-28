//=============================================================================//
//
// Purpose: Game particle manifests and converted-map particle configuration.
//
//=============================================================================//
#include "core/stdafx.h"
#include "filesystem/basefilesystem.h"
#include "particles/particles.h"

static constexpr const char* R2MAPS_PARTICLE_FILE = "particles/r2port.pcf";

DECLARE_HOOK(ParseParticleEffects, "client.dll + 0x21C340 : 4C 8B DC 57 41 56 41 57 48 83 EC 60 49 C7 43 A8 FE FF FF FF",
	[](auto& hook) -> void
{
	hook.Original();
	if (!g_pFullFileSystem || !g_pFullFileSystem->FileExists(R2MAPS_PARTICLE_FILE, "GAME"))
		return;

	const uint8 nLoaded = CParticleSystemMgr::ReadParticleConfigFile(nullptr, R2MAPS_PARTICLE_FILE, false);
	Msg(eDLL_T::CLIENT, "Converted map particle file %s loaded=%d\n", R2MAPS_PARTICLE_FILE, nLoaded);
});
