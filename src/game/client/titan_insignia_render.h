//=============================================================================//
//
// Purpose: Draws custom Titan insignias.
//
// Every stock insignia material (CORE materials/models/titans/custom_decals/
// decal_pack_01/<name>.vmt) carries the material proxy 'R1DeltaTitanInsignia'.
// When it binds for an entity that belongs to a player wearing a custom
// insignia, it points $basetexture at that insignia's texture, and back at the
// stock texture otherwise. The insignia files are served from memory
// (filesystem/runtimefiles.h):
//   materials/models/r1delta/insignia/<id>.vtf
//   materials/models/r1delta/insignia/<id>.vmt   VertexLitGeneric, loads the texture for the proxy
//   materials/vgui/r1delta/insignia/<id>.vmt     interface image, for menu image panels
//
// Addresses and vtable slots: docs/re/titan_insignias.md.
//
//=============================================================================//
#ifndef TITAN_INSIGNIA_RENDER_H
#define TITAN_INSIGNIA_RENDER_H

#include "game/shared/titan_insignia_image.h"

#include <string>

namespace TitanInsigniaRender {

constexpr int kMaxPlayers = 64;

// Registers the proxy with client.dll's material proxy dictionary. Run once
// client.dll has initialized, before a map loads. False (and a warning) when
// the dictionary is unavailable.
bool Install();
bool IsInstalled();

// Main thread. Serves an insignia's files; its material loads on the next
// Frame(). 'bLocal' insignias (the player's own and the menu's) are always
// kept; at most 128 received from servers are, and false means this one was
// not.
bool Add(const std::string& svId, const TitanInsignia::TopMip& mip, const bool bLocal);
bool Has(const std::string& svId);

// Image name for a menu image panel (SetImage) showing the insignia.
std::string MenuImage(const std::string& svId);

// Main thread. The insignia the player with entity index 'nEntityIndex'
// (1-based) wears; empty for none.
void Assign(const int nEntityIndex, const std::string& svId);
void ClearAssignments();

// Main thread, every frame: loads added materials and publishes which player
// wears which texture. Without 'bShowOthers' only the local player's own
// insignia is drawn.
void Frame(const bool bShowOthers);

}


#endif // TITAN_INSIGNIA_RENDER_H
