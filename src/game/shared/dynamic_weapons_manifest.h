//=============================================================================//
//
// Purpose: engine independent half of the dynamic weapon registration: the
//          scripts/weapon_manifest.txt grammar, the class name rules and the
//          roster token (docs/re/dynamic_weapons.md). Kept apart from
//          dynamic_weapons.cpp so tests/game can run it without the game.
//
// Origin: R1Delta shared/dynamic_weapons_manifest.{h,cpp} (final state).
//
//=============================================================================//
#ifndef DYNAMIC_WEAPONS_MANIFEST_H
#define DYNAMIC_WEAPONS_MANIFEST_H

#include "tier0/platform.h"
#include <string>
#include <vector>

namespace DynamicWeaponsManifest {

// Longest weapon class name: the engine's class map keeps names in char[40].
constexpr size_t MaxClassNameLength = 39;

struct ParseResult
{
	bool ok = false;
	std::vector<std::string> names; // sorted, unique, lower case class names
	std::string error;              // set when !ok
};

// Normalizes one manifest entry to a weapon class name: a folder and an
// extension are dropped ("scripts/weapons/Mp_Weapon_X.txt" -> "mp_weapon_x"),
// the name is lower cased and may only contain [a-z0-9_].
bool NormalizeClassName(const std::string& entry, std::string& name, std::string& error);

// Grammar: `rootkey { "file" "<weapon>" ... }`, bare or quoted tokens, `//`
// line comments. Anything else is an error, so a typo in a mod never drops a
// weapon without a word. An empty weapon list is an error.
ParseResult Parse(const std::string& text);

// "<count>:<fnv1a64 hex>" of the sorted names: the same on every machine that
// mounts the same manifest. Clients send it to the server in the
// delta_weapon_roster userinfo.
std::string MakeRosterToken(const std::vector<std::string>& names);

// The classes of a roster that travel under a network weapon ID of their own:
// the sorted names without the ones every TFO module registers natively
// ('stockNames', which keep their native IDs 1..stockCount). The class at
// index i travels as ID stockCount + 1 + i.
// Every process that mounts the same manifest (equal roster tokens) derives
// the same order, whatever order its registry learnt the classes in; it is
// also the order R1Delta 5.0.8 registered a startup manifest in, so its
// registry indices are these IDs.
std::vector<std::string> NetworkOrder(const std::vector<std::string>& names, const char* const* stockNames, size_t stockCount);

}

#endif // DYNAMIC_WEAPONS_MANIFEST_H
