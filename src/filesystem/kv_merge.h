//=============================================================================//
//
// Purpose: Per-key KeyValues overrides: merges a partial KeyValues document
//          into a base document instead of replacing the whole file.
//
// An enabled addon provides a patch as 'overrides/<resolved relative path>'
// in its root (for a directory addon or a '.vpk' archive). The patch has the
// same root block as the file it patches; only the keys it names change, the
// rest of the base file is kept. A block in the patch merges recursively into
// the matching block of the base; a scalar replaces the existing value (or
// adds the key). Keys compare ASCII case-insensitively, as KeyValues does.
// '#base' / '#include' lines before the root block of a base file are kept.
//
// The merge is pure string/KeyValues logic, kept apart from the game so tests
// and tools can run it without the filesystem.
//
//=============================================================================//
#ifndef FILESYSTEM_KV_MERGE_H
#define FILESYSTEM_KV_MERGE_H

#include <string>
#include <string_view>
#include <vector>

namespace KvMerge {

// True for the KV files a mod may patch per key: playlists, weapon definition
// KeyValues and player class '.set' files. 'svNormalizedPath' is a path as
// CModFileCache::NormalizePath returns it (lower case, '\' separators).
bool IsOverrideTarget(std::string_view svNormalizedPath);

// Canonical target of a read path: the playlist alias maps to the file it
// resolves to; other target paths are returned unchanged. False for paths
// that are not KV override targets.
bool CanonicalTarget(std::string_view svNormalizedPath, std::string& svCanonical);

// Merges 'vecPatches' into 'svBase' in order, so a later patch overrides an
// earlier one for the keys both name. An empty base adopts the first patch's
// document. False with the reason in 'svError' and 'svMerged' untouched when
// the base or a patch does not parse, is empty, or has another root key.
bool Apply(std::string_view svBase, const std::vector<std::string>& vecPatches,
	std::string& svMerged, std::string& svError);

}

#endif // FILESYSTEM_KV_MERGE_H
