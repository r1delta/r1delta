//=============================================================================//
//
// Purpose: Engine-free tests of the weapon manifest grammar, the class name
//          rules and the roster token (ported from the original
//          tests/dynamic_weapons_manifest_tests.cpp).
//          DynamicWeapons_RunManifestTests returns the number of failed checks.
//
//=============================================================================//
#include "game/shared/dynamic_weapons_manifest.h"

#include <iostream>
#include <string>
#include <vector>

namespace ManifestTests {

using namespace DynamicWeaponsManifest;

int failures = 0;

void Check(bool condition, const char* name)
{
	if (!condition) {
		std::cerr << "FAIL: " << name << '\n';
		++failures;
	}
}

bool Names(const ParseResult& parse, const std::vector<std::string>& expected)
{
	return parse.ok && parse.names == expected;
}

void TestValidManifest()
{
	const ParseResult parse = Parse(
		"// leading comment\n"
		"weaponscripts\n"
		"{\n"
		"\t\"file\"\t\"mp_weapon_sr_valkyrie\"\n"
		"\t\"file\"\t\"mp_weapon_twinb_shotgun\" // trailing comment\n"
		"}\n");
	Check(Names(parse, { "mp_weapon_sr_valkyrie", "mp_weapon_twinb_shotgun" }), "two quoted entries");
}

void TestBareAndQuotedTokens()
{
	Check(Names(Parse("\"weaponscripts\" { file mp_weapon_a file \"mp_weapon_b\" }"),
		{ "mp_weapon_a", "mp_weapon_b" }), "bare and quoted tokens mix");
	Check(Names(Parse("weaponscripts{\"FILE\"\"mp_weapon_a\"}"), { "mp_weapon_a" }),
		"keyword is case insensitive, no separators needed around quotes");
}

void TestCrlfAndComments()
{
	Check(Names(Parse("weaponscripts\r\n{\r\n\t// \"file\" \"mp_weapon_commented\"\r\n\t\"file\" \"mp_weapon_a\"\r\n}\r\n"),
		{ "mp_weapon_a" }), "CRLF line endings and a commented out entry");
}

void TestSortedUnique()
{
	Check(Names(Parse("w { file mp_weapon_z file mp_weapon_a file MP_WEAPON_A file mp_weapon_m }"),
		{ "mp_weapon_a", "mp_weapon_m", "mp_weapon_z" }), "sorted, unique, lower case");
}

void TestEntryNormalization()
{
	std::string name;
	std::string error;
	Check(NormalizeClassName("scripts/weapons/Mp_Weapon_X.txt", name, error) && name == "mp_weapon_x",
		"folder and extension are dropped, name is lower cased");
	Check(NormalizeClassName("scripts\\weapons\\mp_weapon_x.ctx", name, error) && name == "mp_weapon_x",
		"backslash folders");
	Check(NormalizeClassName("mp_weapon_x", name, error) && name == "mp_weapon_x", "plain class name");
	Check(!NormalizeClassName("", name, error), "empty entry is rejected");
	Check(!NormalizeClassName("mp weapon", name, error), "space is rejected");
	Check(!NormalizeClassName("mp-weapon", name, error), "dash is rejected");
	Check(!NormalizeClassName("weapons/", name, error), "folder without a name is rejected");
	const std::string exact(MaxClassNameLength, 'a');
	Check(NormalizeClassName(exact, name, error) && name == exact, "longest native name is accepted");
	Check(!NormalizeClassName(exact + "a", name, error), "one character over the native char[40] limit is rejected");
}

void TestMalformed()
{
	Check(!Parse("").ok, "empty text");
	Check(!Parse("   // only a comment\n").ok, "comment only");
	Check(!Parse("{ file mp_weapon_a }").ok, "no root key");
	Check(!Parse("weaponscripts").ok, "root key without a block");
	Check(!Parse("weaponscripts { file mp_weapon_a").ok, "missing closing brace");
	Check(!Parse("weaponscripts { }").ok, "empty list is rejected");
	Check(!Parse("weaponscripts { file }").ok, "file without a value");
	Check(!Parse("weaponscripts { file { } }").ok, "file followed by a brace");
	Check(!Parse("weaponscripts { files mp_weapon_a }").ok, "unknown key");
	Check(!Parse("weaponscripts { \"file\" \"mp_weapon_a }").ok, "unterminated string");
	Check(!Parse("weaponscripts { \"file\" \"mp_weapon_a\n\" }").ok, "string across a line break");
	Check(!Parse("weaponscripts { file mp_weapon_a } trailing").ok, "content after the closing brace");
	Check(!Parse("weaponscripts { file mp_weapon_a { } }").ok, "nested block");
	Check(!Parse("weaponscripts { #base file mp_weapon_a }").ok, "directive");
	Check(!Parse("weaponscripts { file \"mp weapon\" }").ok, "invalid class name inside a valid grammar");
	const ParseResult bad = Parse("weaponscripts { file }");
	Check(!bad.error.empty() && bad.names.empty(), "failure carries a message and no names");
}

void TestRosterToken()
{
	Check(MakeRosterToken({}) == "0:cbf29ce484222325", "empty roster token is the FNV offset basis");
	const std::vector<std::string> a = { "mp_weapon_a", "mp_weapon_b" };
	const std::vector<std::string> b = { "mp_weapon_a", "mp_weapon_c" };
	const std::vector<std::string> c = { "mp_weapon_a" };
	Check(MakeRosterToken(a) == MakeRosterToken(a), "token is deterministic");
	Check(MakeRosterToken(a) != MakeRosterToken(b), "different name, different token");
	Check(MakeRosterToken(a) != MakeRosterToken(c), "different count, different token");
	Check(MakeRosterToken(a).rfind("2:", 0) == 0, "token starts with the count");
	// Names are separated, so "ab","c" differs from "a","bc".
	Check(MakeRosterToken({ "ab", "c" }) != MakeRosterToken({ "a", "bc" }), "name boundaries are part of the hash");
	// The shipped CORE manifest, as two clients and a server would read it.
	const ParseResult shipped = Parse(
		"weaponscripts\n{\n\t\"file\"\t\"mp_weapon_sr_valkyrie\"\n\t\"file\"\t\"mp_weapon_twinb_shotgun\"\n"
		"\t\"file\"\t\"mp_titanweapon_minigun\"\n\t\"file\"\t\"mp_titanweapon_charge_cannon\"\n"
		"\t\"file\"\t\"mp_weapon_throwing_knife\"\n}\n");
	const ParseResult reordered = Parse(
		"weaponscripts { file mp_weapon_throwing_knife file mp_titanweapon_charge_cannon file mp_titanweapon_minigun "
		"file mp_weapon_twinb_shotgun file mp_weapon_sr_valkyrie }");
	Check(shipped.ok && reordered.ok && MakeRosterToken(shipped.names) == MakeRosterToken(reordered.names),
		"entry order and formatting do not change the token");
	// Equal to the token the original R1Delta logs for the same manifest.
	Check(shipped.ok && MakeRosterToken(shipped.names) == "5:34624381bf2a3726",
		"shipped five weapon roster token");
}

void TestNetworkOrder()
{
	// A few of the names both TFO modules register natively.
	const char* const stock[] = { "mp_titanweapon_minigun", "mp_titanweapon_charge_cannon", "mp_weapon_sr_valkyrie",
		"mp_weapon_twinb_shotgun", "mp_titanweapon_mortar" };
	const size_t stockCount = sizeof(stock) / sizeof(stock[0]);

	const ParseResult shipped = Parse(
		"weaponscripts\n{\n\t\"file\"\t\"mp_weapon_sr_valkyrie\"\n\t\"file\"\t\"mp_weapon_twinb_shotgun\"\n"
		"\t\"file\"\t\"mp_titanweapon_minigun\"\n\t\"file\"\t\"mp_titanweapon_charge_cannon\"\n"
		"\t\"file\"\t\"mp_weapon_throwing_knife\"\n}\n");
	Check(shipped.ok && NetworkOrder(shipped.names, stock, stockCount) == std::vector<std::string>{ "mp_weapon_throwing_knife" },
		"stock classes keep their native IDs; the others are numbered");

	// The order depends on the set only, not on the entry order or on which
	// classes a process registered earlier: two mounts of one manifest agree.
	const ParseResult a = Parse("w { file mp_weapon_softball file mp_titanweapon_mortar file mp_weapon_bow file mp_weapon_pdw }");
	const ParseResult b = Parse("w { file mp_weapon_pdw file mp_weapon_bow file mp_weapon_softball file mp_titanweapon_mortar }");
	const std::vector<std::string> expected = { "mp_weapon_bow", "mp_weapon_pdw", "mp_weapon_softball" };
	Check(a.ok && b.ok && NetworkOrder(a.names, stock, stockCount) == expected && NetworkOrder(b.names, stock, stockCount) == expected,
		"network order is the sorted non-stock names");
	Check(NetworkOrder({}, stock, stockCount).empty(), "no manifest, no network IDs");
}

void TestRejectReasonAndDisablePlan()
{
	RejectTokens newTokens;
	RejectTokens legacyTokens;
	Check(ParseRejectReason("Weapon roster mismatch: server=5:34624381bf2a3726 client=6:deadbeef00000000.", newTokens),
		"new reject reason format parsed");
	Check(ParseRejectReason("Weapon manifest mismatch: differs (server 5:34624381bf2a3726, you 6:deadbeef00000000)", legacyTokens),
		"legacy v5.1.3 reject reason format parsed");
	Check(newTokens.serverToken == legacyTokens.serverToken && newTokens.clientToken == legacyTokens.clientToken,
		"both reject formats yield identical tokens");

	size_t nDisableNew = 0;
	size_t nDisableLegacy = 0;
	const std::vector<std::string> candidates = { "6:deadbeef00000000", "5:34624381bf2a3726" };
	Check(PlanMinimalDisableCount(candidates, "none", newTokens.serverToken, nDisableNew) && nDisableNew == 1,
		"minimal disable plan removes only conflicting prefix");
	Check(PlanMinimalDisableCount(candidates, "none", legacyTokens.serverToken, nDisableLegacy) && nDisableLegacy == 1,
		"legacy reject reason produces identical minimal disable plan");
	Check(!ParseRejectReason("Weapon roster mismatch: server=invalid client=none", newTokens),
		"invalid server token rejected");
}

}

int DynamicWeapons_RunManifestTests()
{
	using namespace ManifestTests;

	failures = 0;
	TestValidManifest();
	TestBareAndQuotedTokens();
	TestCrlfAndComments();
	TestSortedUnique();
	TestEntryNormalization();
	TestMalformed();
	TestRosterToken();
	TestNetworkOrder();
	TestRejectReasonAndDisablePlan();

	if (failures) {
		std::cerr << failures << " dynamic weapon manifest test(s) failed\n";
		return failures;
	}
	std::cout << "All dynamic weapon manifest tests passed\n";
	return 0;
}
