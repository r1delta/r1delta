//===========================================================================//
//
// Purpose: Preview pictures of addons for the mods menu.
//
// An addon may carry 'addonimage.jpg' next to its 'addoninfo.txt'. The menu
// draws it through a material, so the picture is converted to a texture and
// a material that exist only in memory: the filesystem serves
// 'materials/vgui/addons/<addon>/addonimage.vmt' and '.vtf' to the engine
// (basefilesystem.cpp), and nothing is written to the mod directory. The
// original build had the client's own addon loader write those files with
// the Source texture compiler; docs/re/addon_images.md.
//
//===========================================================================//
#ifndef ADDONIMAGE_H
#define ADDONIMAGE_H

#include "tier0/platform.h"

#include "filesystem/addons.h"
#include "filesystem/ifilehandle.h"

#include <string>

// The mods menu lists the addons: GetMods calls Begin, then Prepare for
// each addon, then End. Pictures of addons that were not prepared since the
// last Begin are dropped.
void AddonImage_BeginList(void);

// Registers the picture of an installed addon. The file is converted when the
// engine first asks for the material, not here, so listing many addons stays
// cheap; a picture that has not changed since the last listing keeps its
// converted files. Output: the name the menu gives to SetImage, "addons/
// <addon>/addonimage", or empty when the addon has no picture.
std::string AddonImage_Prepare(const AddonInfo_t& addon);

void AddonImage_EndList(void);

// The three queries the filesystem answers for a file below
// 'materials/vgui/addons'. 'pszRelative' has '\' or '/' separators. A path
// no prepared picture owns returns false or null at once.
IFileHandle* AddonImage_OpenFile(const char* pszRelative, const char* pszOptions);
bool AddonImage_GetFileSize(const char* pszRelative, uint64& nSize);
bool AddonImage_FileExists(const char* pszRelative);

#endif // ADDONIMAGE_H
