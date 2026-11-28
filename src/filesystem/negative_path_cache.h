//===========================================================================//
//
// Purpose: Negative path cache for the filesystem's loose file opens.
//
// The filesystem looks for a file on every loose search path in turn and
// asks the disk each time ('<install>\r1\models\...', '<root>\r1delta\...',
// '<content>\...', '<root>\r1delta\platform\...') before the SDK's VPK reader
// serves it. Most of those directories do not exist. The cache remembers
// which directory prefixes of the probed paths exist, so a probe below a
// missing directory fails without a CreateFile.
//
// Only read-only opens of search path relative names consult the cache, and
// only directories are cached, never the file itself: a file written into an
// existing directory is seen at once. A directory created after its absence
// was cached is seen after the next addon search path update, after
// 'r1delta_audio_rebuild' (it rescans loose files), or at once when the
// filesystem itself opens a file below it for writing.
//
// '-r1delta_disable_negative_path_cache' turns the cache off from process
// start, 'fs_negative_path_cache 0' at run time.
//
//===========================================================================//
#ifndef NEGATIVE_PATH_CACHE_H
#define NEGATIVE_PATH_CACHE_H

// Forgets every cached directory. Run when search paths change or content
// directories may have been created.
void FileSystem_InvalidateNegativePathCache();


#endif // NEGATIVE_PATH_CACHE_H
