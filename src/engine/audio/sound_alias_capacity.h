//=============================================================================//
//
// Purpose: More room in the native sound-alias tables (LOCAL CHANGE, not upstream).
//
// The TFO engine keeps its aliases, their sorted names and their variations in
// fixed .data tables of 18552 aliases and 22204 variations; the stock scripts
// fill all but about 70 of the alias slots, and every alias past the end is
// dropped without a warning. This moves the three tables to one allocation
// within disp32 reach of engine.dll and raises the bounds the code checks, so
// addon sound scripts (scripts/addon_sounds, addon manifests) have room.
// Re-added locally after upstream 6fd00b8 removed the relocation with the
// generated-alias audio; see docs/LOCAL_CHANGES.md.
//
//=============================================================================//
#ifndef ENGINE_AUDIO_SOUND_ALIAS_CAPACITY_H
#define ENGINE_AUDIO_SOUND_ALIAS_CAPACITY_H

#include "tier0/platform.h"

// The moved alias records (512 bytes each) or variation records (400 bytes
// each); null when the tables were not moved (allocation failed, or the stock
// tables were already in use).
const uint8* SoundAliasCapacity_GetAliasRecords(void);
const uint8* SoundAliasCapacity_GetVariationRecords(void);

// Prints the table capacities and how full they are.
void SoundAliasCapacity_Report(void);

#endif // ENGINE_AUDIO_SOUND_ALIAS_CAPACITY_H
