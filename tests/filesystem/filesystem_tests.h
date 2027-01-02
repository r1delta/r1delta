//===========================================================================//
//
// Purpose: Shared helpers of the filesystem tests.
//
//===========================================================================//
#ifndef FILESYSTEM_TESTS_H
#define FILESYSTEM_TESTS_H

// Records a failed check and prints its name.
void Check(bool bCondition, const char* pszName);

// Each suite returns normally; failures are counted by Check. An unexpected
// exception propagates to main.
void PackedStore_RunTests();
void AddonListState_RunTests();
void AddonImage_RunTests();
void FileCache_RunTests();
void KvMerge_RunTests();
void R5Provider_RunTests();

#endif // FILESYSTEM_TESTS_H
