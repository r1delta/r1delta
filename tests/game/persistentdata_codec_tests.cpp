//=============================================================================//
//
// Purpose: Engine-free tests of the persistent data codec, store file format,
//          slot helpers, server write state and schema validator.
//          PData_RunCodecTests returns the number of failed checks.
//
//=============================================================================//
#include "game/shared/persistentdata_codec.h"
#include "game/shared/persistentdata_schema.h"
#include "game/shared/persistentdata_slots.h"
#include "game/shared/persistentdata_state.h"
#include "game/shared/persistentdata_store.h"

#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

int failures = 0;

void Check(bool condition, const char* name)
{
	if (!condition) {
		std::cerr << "FAIL: " << name << '\n';
		++failures;
	}
}

std::vector<PersistentDataCodec::Entry> MakeEntries(size_t count)
{
	std::vector<PersistentDataCodec::Entry> entries;
	entries.reserve(count);
	for (size_t i = 0; i < count; ++i) {
		entries.push_back({
			"pilotLoadouts[" + std::to_string(i) + "].weaponMod",
			(i % 3 == 0 ? "mp_weapon_rspn101" : "value_" + std::to_string(i))
		});
	}
	return entries;
}

void TestPackedRoundTrip()
{
	const std::vector<PersistentDataCodec::Entry> source = MakeEntries(4539);
	std::string encoded;
	Check(PersistentDataCodec::Encode(source, encoded), "encode 4539 entries");
	Check(!encoded.empty(), "encoded payload is non-empty");
	Check(encoded.size() <= PersistentDataCodec::MaxEncodedSize, "encoded payload is bounded");

	std::vector<PersistentDataCodec::Entry> decoded;
	Check(PersistentDataCodec::Decode(encoded, decoded), "decode 4539 entries");
	Check(decoded.size() == source.size(), "decoded entry count");
	if (decoded.size() == source.size()) {
		for (size_t i = 0; i < source.size(); ++i) {
			if (decoded[i].key != source[i].key || decoded[i].value != source[i].value) {
				Check(false, "decoded entry identity");
				break;
			}
		}
	}

	Check(!PersistentDataCodec::Decode({}, decoded), "reject empty payload");
	Check(!PersistentDataCodec::Decode("AAAA", decoded), "reject non-zstd payload");
	Check(!PersistentDataCodec::Decode(encoded.substr(0, encoded.size() - 4), decoded), "reject truncated payload");
	std::string invalidCharacter = encoded;
	invalidCharacter[invalidCharacter.size() / 2] = '!';
	Check(!PersistentDataCodec::Decode(invalidCharacter, decoded), "reject invalid base64 character");
	Check(!PersistentDataCodec::Decode(encoded + "AAAA", decoded), "reject concatenated payload data");
}

void TestPackedLimits()
{
	std::string encoded;
	std::vector<PersistentDataCodec::Entry> entries = {{"", "value"}};
	Check(!PersistentDataCodec::Encode(entries, encoded), "reject empty key");
	entries = {{std::string(PersistentDataCodec::MaxKeySize + 1, 'k'), "value"}};
	Check(!PersistentDataCodec::Encode(entries, encoded), "reject oversized key");
	entries = {{"key", std::string(PersistentDataCodec::MaxValueSize + 1, 'v')}};
	Check(!PersistentDataCodec::Encode(entries, encoded), "reject oversized value");
	entries = {{std::string(PersistentDataCodec::MaxKeySize, 'k'), std::string(PersistentDataCodec::MaxValueSize, 'v')}};
	Check(PersistentDataCodec::Encode(entries, encoded), "accept maximum key and value");
}

void TestStoreRoundTrip()
{
	using namespace PersistentDataStore;
	Entries entries;
	for (int i = 0; i < 4539; ++i)
		entries["pilotLoadouts[" + std::to_string(i % 40) + "].slot" + std::to_string(i)] = "value " + std::to_string(i);
	entries["xp"] = "123456";
	entries["gen"] = "9";

	const std::string serialized = Serialize(entries);
	Entries parsed;
	Check(Parse(serialized, parsed) == ParseStatus::Valid, "serialized store parses as valid");
	Check(parsed == entries, "store round trip preserves every entry");

	Entries empty;
	Check(Parse(Serialize(empty), parsed) == ParseStatus::Valid, "empty store is valid");
	Check(parsed.empty(), "empty store round trips");

	Check(Parse("", parsed) == ParseStatus::Invalid, "reject empty file");
	Check(Parse("garbage\n", parsed) == ParseStatus::Invalid, "reject garbage file");
}

void TestStoreDetectsDamage()
{
	using namespace PersistentDataStore;
	Entries entries{ { "xp", "500" }, { "gen", "3" }, { "ranked.gems", "12" } };
	const std::string serialized = Serialize(entries);
	Entries parsed;

	// Torn write: trailer missing.
	const std::string truncated = serialized.substr(0, serialized.rfind("// end"));
	Check(Parse(truncated, parsed) == ParseStatus::Damaged, "missing trailer is damaged");
	Check(parsed == entries, "missing trailer still salvages all complete entries");

	// Cut in the middle of a line.
	const std::string cut = serialized.substr(0, serialized.find("xp") + 4);
	Check(Parse(cut, parsed) == ParseStatus::Damaged, "mid-line truncation is damaged");
	Check(parsed.count("gen") == 1 && parsed.count("xp") == 0, "mid-line truncation salvages earlier lines only");

	// A value was altered after writing.
	std::string altered = serialized;
	altered.replace(altered.find("\"500\""), 5, "\"999\"");
	Check(Parse(altered, parsed) == ParseStatus::Damaged, "checksum catches altered value");

	// A line was dropped.
	std::string dropped = serialized;
	const size_t line = dropped.find("__ gen");
	dropped.erase(line, dropped.find('\n', line) - line + 1);
	Check(Parse(dropped, parsed) == ParseStatus::Damaged, "entry count catches dropped line");

	// Data after the trailer.
	Check(Parse(serialized + "__ extra \"1\"\n", parsed) == ParseStatus::Damaged, "data after trailer is damaged");

	// CRLF conversion by an editor is tolerated.
	std::string crlf;
	for (char c : serialized) {
		if (c == '\n')
			crlf += '\r';
		crlf += c;
	}
	Check(Parse(crlf, parsed) == ParseStatus::Valid, "CRLF line endings are tolerated");
	Check(parsed == entries, "CRLF parse keeps values");
}

void TestStoreRejectsUnsafeTokens()
{
	using namespace PersistentDataStore;
	Check(IsSafeToken("pilotLoadouts[0].primary", MaxKeySize), "accept normal key");
	Check(IsSafeToken("mp_weapon_rspn101", MaxValueSize), "accept normal value");
	Check(IsSafeToken("with space", MaxValueSize), "accept space in value");
	Check(!IsSafeToken("", MaxValueSize), "reject empty token");
	Check(!IsSafeToken("a;quit", MaxValueSize), "reject command separator");
	Check(!IsSafeToken("a\"b", MaxValueSize), "reject quote");
	Check(!IsSafeToken("a\nb", MaxValueSize), "reject newline");
	Check(!IsSafeToken(std::string(MaxValueSize + 1, 'v'), MaxValueSize), "reject oversized token");

	Entries parsed;
	const std::string hostile =
		"__ good \"1\"\n"
		"__ bad;key \"1\"\n"
		"__ key \"bad;value\"\n"
		"__ embedded \"a\"b\"\n";
	Check(Parse(hostile, parsed) == ParseStatus::Damaged, "unsafe lines make the file damaged");
	Check(parsed.size() == 1 && parsed["good"] == "1", "unsafe lines are never loaded");
}

void TestLegacyProfileMigration()
{
	using namespace PersistentDataStore;
	const std::string profile =
		"cl_fovScale \"1.3\"\n"
		"__ xp \"1000\"\r\n"
		"  __ gen \"2\"\n"
		"__ unquoted 5\n"
		"__ broken \"no-close\n"
		"__ bad;key \"1\"\n"
		"bind \"F\" \"+use\"\n"
		"__ xp \"1500\"\n"
		"__not_persistent \"1\"\n";

	Entries entries;
	Check(ExtractLegacyProfileEntries(profile, entries) == 4, "extract every well-formed legacy entry");
	Check(entries.size() == 3, "later legacy lines override earlier ones");
	Check(entries["xp"] == "1500", "legacy import keeps the last value");
	Check(entries["gen"] == "2", "legacy import tolerates leading whitespace");
	Check(entries["unquoted"] == "5", "legacy import accepts unquoted values");

	const std::string stripped = StripPersistentLines(profile);
	Check(stripped ==
		"cl_fovScale \"1.3\"\n"
		"bind \"F\" \"+use\"\n"
		"__not_persistent \"1\"\n",
		"strip every persistent-data line and keep everything else");
	Check(StripPersistentLines("__ xp \"1\"") == "", "strip unterminated final persistent line");

	Check(ProfileHasOwnerMarker("cl_fovScale \"1\"\ndelta_pdata_store \"1\"\n__ xp \"1\"\n"),
		"detect the owner marker written by this build");
	Check(!ProfileHasOwnerMarker(profile), "older profile has no owner marker");
	Check(!ProfileHasOwnerMarker("delta_pdata_store_other \"1\"\n"), "marker match is exact");
}

void TestLegacyMerge()
{
	using namespace PersistentDataStore;
	Entries store{ { "xp", "500" }, { "gen", "2" }, { "dormant.mod", "1" } };
	Check(MergeLegacyEntries(store, Entries{ { "xp", "500" }, { "gen", "2" } }) == 0,
		"an unchanged mirror imports nothing");
	Check(store.size() == 3, "mirror without dormant entries keeps them");
	Check(MergeLegacyEntries(store, Entries{ { "xp", "600" }, { "ranked.gems", "3" } }) == 2,
		"older-build changes are counted");
	Check(store["xp"] == "600" && store["ranked.gems"] == "3" && store["gen"] == "2",
		"older-build changes are merged over the store");
}

std::string Renamed(std::string_view text)
{
	std::string output;
	return PersistentDataStore::RenameTokens(text, output) ? output : std::string(text);
}

void TestRenameTokens()
{
	Check(Renamed("mp_weapon_mega1") == "mp_weapon_sr_valkyrie", "mega1 becomes the valkyrie");
	Check(Renamed("mp_weapon_mega2") == "mp_weapon_twinb_shotgun", "mega2 becomes the twin-b");
	Check(Renamed("mp_weapon_mega3") == "mp_titanweapon_minigun", "mega3 becomes the minigun");
	Check(Renamed("mp_weapon_mega4") == "mp_titanweapon_charge_cannon", "mega4 becomes the charge cannon");

	// Composite mod names and array keys: the weapon is a prefix or an index.
	Check(Renamed("mp_weapon_mega1_aog") == "mp_weapon_sr_valkyrie_aog", "mod composite is renamed");
	Check(Renamed("mp_weapon_mega1_burn_mod_valkyrie") == "mp_weapon_sr_valkyrie_burn_mod_valkyrie",
		"burn mod composite is renamed");
	Check(Renamed("mp_weapon_mega4_burn_mod_charge_cannon")
		== "mp_titanweapon_charge_cannon_burn_mod_charge_cannon", "charge cannon composite is renamed");
	Check(Renamed("newMods[mp_weapon_mega2_silencer]") == "newMods[mp_weapon_twinb_shotgun_silencer]",
		"array index is renamed");
	Check(Renamed("newLoadoutItems[mp_weapon_mega3]") == "newLoadoutItems[mp_titanweapon_minigun]",
		"loadout array index is renamed");

	// Token boundaries: other slots and glued text are not touched.
	Check(Renamed("mp_weapon_mega10") == "mp_weapon_mega10", "mega10 is not mega1");
	Check(Renamed("mp_weapon_mega11") == "mp_weapon_mega11", "mega11 is not mega1");
	Check(Renamed("mp_weapon_mega12_aog") == "mp_weapon_mega12_aog", "mega12 composite is not mega1");
	Check(Renamed("newLoadoutItems[mp_weapon_mega10]") == "newLoadoutItems[mp_weapon_mega10]",
		"mega10 array index is untouched");
	Check(Renamed("mp_weapon_mega5") == "mp_weapon_mega5", "mega5 has no persistent entry and stays");
	Check(Renamed("mp_weapon_mega6") == "mp_weapon_mega6", "mega6 stays");
	Check(Renamed("mp_weapon_mega") == "mp_weapon_mega", "bare prefix stays");
	Check(Renamed("mp_weapon_mega1x") == "mp_weapon_mega1x", "a letter after the digit is not a token end");
	Check(Renamed("xmp_weapon_mega1") == "xmp_weapon_mega1", "a letter before is not a token start");
	Check(Renamed("_mp_weapon_mega1") == "_mp_weapon_mega1", "an underscore before is not a token start");
	Check(Renamed("mp_weapon_mega_turret") == "mp_weapon_mega_turret", "mega_turret stays");
	Check(Renamed("mp_weapon_mega1mp_weapon_mega2") == "mp_weapon_mega1mp_weapon_mega2",
		"glued names are not tokens");
	Check(Renamed("") == "", "empty text");
	Check(Renamed("mp_weapon_mega") == "mp_weapon_mega", "truncated text at the end");
	Check(Renamed("mp_weapon_mega1") != "mp_weapon_mega1", "token at the very end");

	// Several tokens in one string, and ASCII case.
	Check(Renamed("a mp_weapon_mega1,mp_weapon_mega2.b") == "a mp_weapon_sr_valkyrie,mp_weapon_twinb_shotgun.b",
		"several tokens in one string");
	Check(Renamed("MP_WEAPON_MEGA1_AOG") == "mp_weapon_sr_valkyrie_AOG", "case insensitive match, canonical name");

	std::string output = "stale";
	Check(!PersistentDataStore::RenameTokens("mp_weapon_sniper", output) && output.empty(),
		"no rename reports false and clears the output");
}

void TestRenameMigratesProfile()
{
	using namespace PersistentDataStore;
	Entries entries{
		{ "xp", "500" },
		{ "pilotLoadouts[0].primary", "mp_weapon_mega1" },
		{ "pilotLoadouts[0].sidearm", "mp_weapon_mega2" },
		{ "pilotLoadouts[0].primaryMod", "mp_weapon_mega1_aog" },
		{ "titanLoadouts[3].primary", "mp_weapon_mega3" },
		{ "titanLoadouts[3].special", "mp_weapon_mega4" },
		{ "newLoadoutItems[mp_weapon_mega1]", "1" },
		{ "newMods[mp_weapon_mega1_burn_mod_valkyrie]", "1" },
		{ "newMods[mp_weapon_mega2_silencer]", "0" },
		{ "newMods[mp_weapon_mega4_burn_mod_charge_cannon]", "1" },
		{ "newLoadoutItems[mp_weapon_mega10]", "1" },
		{ "pilotLoadouts[1].primary", "mp_weapon_mega10" },
		{ "pilotLoadouts[2].primary", "mp_weapon_rspn101" },
	};
	const size_t before = entries.size();
	Check(MigrateRenamedNames(entries) == 9, "nine entries carry old names");
	Check(entries.size() == before, "migration does not add or lose entries");
	Check(entries.at("pilotLoadouts[0].primary") == "mp_weapon_sr_valkyrie", "value renamed");
	Check(entries.at("pilotLoadouts[0].sidearm") == "mp_weapon_twinb_shotgun", "sidearm value renamed");
	Check(entries.at("pilotLoadouts[0].primaryMod") == "mp_weapon_sr_valkyrie_aog", "mod composite value renamed");
	Check(entries.at("titanLoadouts[3].primary") == "mp_titanweapon_minigun", "titan primary renamed");
	Check(entries.at("titanLoadouts[3].special") == "mp_titanweapon_charge_cannon", "titan special renamed");
	Check(entries.at("newLoadoutItems[mp_weapon_sr_valkyrie]") == "1", "key renamed, value kept");
	Check(entries.count("newLoadoutItems[mp_weapon_mega1]") == 0, "old key is gone");
	Check(entries.at("newMods[mp_weapon_sr_valkyrie_burn_mod_valkyrie]") == "1", "burn mod key renamed");
	Check(entries.at("newMods[mp_weapon_twinb_shotgun_silencer]") == "0", "twin-b mod key renamed");
	Check(entries.at("newMods[mp_titanweapon_charge_cannon_burn_mod_charge_cannon]") == "1",
		"charge cannon mod key renamed");
	Check(entries.at("newLoadoutItems[mp_weapon_mega10]") == "1", "mega10 key untouched");
	Check(entries.at("pilotLoadouts[1].primary") == "mp_weapon_mega10", "mega10 value untouched");
	Check(entries.at("pilotLoadouts[2].primary") == "mp_weapon_rspn101", "other weapons untouched");
	Check(entries.at("xp") == "500", "unrelated keys untouched");

	// What gets written back carries only the new names and round trips.
	const std::string serialized = Serialize(entries);
	Check(serialized.find("mp_weapon_mega1_") == std::string::npos
		&& serialized.find("mp_weapon_mega1\"") == std::string::npos
		&& serialized.find("mp_weapon_mega1]") == std::string::npos
		&& serialized.find("mp_weapon_mega4") == std::string::npos,
		"serialized store holds no old names");
	Entries reloaded;
	Check(Parse(serialized, reloaded) == ParseStatus::Valid && reloaded == entries,
		"migrated store round trips as valid");
}

void TestRenameConflictAndIdempotence()
{
	using namespace PersistentDataStore;

	// Old and new variants of the same key: the new key is authoritative.
	Entries entries{
		{ "newMods[mp_weapon_mega1_aog]", "1" },
		{ "newMods[mp_weapon_sr_valkyrie_aog]", "0" },
		{ "newLoadoutItems[mp_weapon_mega2]", "1" },
	};
	Check(MigrateRenamedNames(entries) == 2, "both variants present: the old entries are counted");
	Check(entries.size() == 2, "the old variant is dropped, not merged");
	Check(entries.at("newMods[mp_weapon_sr_valkyrie_aog]") == "0", "new variant wins over the old one");
	Check(entries.at("newLoadoutItems[mp_weapon_twinb_shotgun]") == "1", "lone old key is moved");

	// Idempotent: a second pass changes nothing.
	const Entries snapshot = entries;
	Check(MigrateRenamedNames(entries) == 0, "second migration changes nothing");
	Check(entries == snapshot, "second migration leaves the entries identical");

	// Case-only collisions resolve deterministically (first in key order).
	Entries collide{
		{ "newMods[MP_WEAPON_MEGA1_aog]", "1" },
		{ "newMods[mp_weapon_mega1_aog]", "0" },
	};
	MigrateRenamedNames(collide);
	Check(collide.size() == 1 && collide.count("newMods[mp_weapon_sr_valkyrie_aog]") == 1,
		"case variants collapse onto one key");
	Check(collide.begin()->second == "1", "the first key in order wins a case collision");

	Entries empty;
	Check(MigrateRenamedNames(empty) == 0, "empty store");

	// A rename that would exceed the size limits is skipped, not truncated.
	const std::string longValue = std::string(MaxValueSize - 20, 'a') + " mp_weapon_mega4";
	Entries oversized{ { "key", longValue } };
	Check(MigrateRenamedNames(oversized) == 0, "an oversized rename is not counted");
	Check(oversized.at("key") == longValue, "a rename that would pass the size limit is skipped");
}

void TestRenameLegacyProfile()
{
	using namespace PersistentDataStore;

	// An old profile.cfg mirror: parse, migrate, merge over a store that already
	// holds new names, and the older build's progress still wins.
	const std::string profile =
		"cl_fovScale \"1.1\"\n"
		"__ pilotLoadouts[0].primary \"mp_weapon_mega1\"\n"
		"__ newMods[mp_weapon_mega1_stabilizer] \"1\"\n"
		"__ newLoadoutItems[mp_weapon_mega10] \"1\"\n";
	Entries legacy;
	Check(ExtractLegacyProfileEntries(profile, legacy) == 3, "three legacy entries");
	Check(MigrateRenamedNames(legacy) == 2, "two legacy entries use old names");

	Entries store{
		{ "pilotLoadouts[0].primary", "mp_weapon_rspn101" },
		{ "newMods[mp_weapon_sr_valkyrie_stabilizer]", "0" },
	};
	Check(MergeLegacyEntries(store, legacy) == 3, "legacy import changes three entries");
	Check(store.at("pilotLoadouts[0].primary") == "mp_weapon_sr_valkyrie", "legacy loadout lands under the new name");
	Check(store.at("newMods[mp_weapon_sr_valkyrie_stabilizer]") == "1", "legacy mod flag wins over the store");
	Check(store.count("newMods[mp_weapon_mega1_stabilizer]") == 0, "no old key survives the import");
	Check(store.at("newLoadoutItems[mp_weapon_mega10]") == "1", "mega10 imported unchanged");

	Check(IsSafeToken("newMods[mp_titanweapon_charge_cannon_burn_mod_charge_cannon]", MaxKeySize),
		"the longest new key is a safe token within the limit");
}

void TestLoadoutVerdicts()
{
	using namespace PersistentDataStore;
	const auto verdict = [](const char* key, const char* value) {
		return JudgeLoadoutValue(key, value);
	};

	// Pilot loadouts: pilot weapons stay legal, titan weapons are illegal.
	Check(verdict("pilotLoadouts[0].primary", "mp_weapon_sr_valkyrie") == LoadoutVerdict::Neutral,
		"valkyrie is legal for pilots");
	Check(verdict("pilotLoadouts[0].sidearm", "mp_weapon_twinb_shotgun") == LoadoutVerdict::Neutral,
		"twin-b is legal for pilots");
	Check(verdict("pilotLoadouts[0].primary", "mp_weapon_rspn101") == LoadoutVerdict::Neutral,
		"stock pilot weapon is legal for pilots");
	Check(verdict("pilotLoadouts[0].primaryMod", "mp_weapon_sr_valkyrie_aog") == LoadoutVerdict::Neutral,
		"valkyrie mod composite is legal for pilots");
	Check(verdict("pilotLoadouts[0].primary", "mp_titanweapon_minigun") == LoadoutVerdict::Reject,
		"minigun is illegal for pilots");
	Check(verdict("pilotLoadouts[0].special", "mp_titanweapon_charge_cannon") == LoadoutVerdict::Reject,
		"charge cannon is illegal for pilots");
	Check(verdict("pilotLoadouts[0].primaryMod", "mp_titanweapon_minigun_burn_mod_thunderbolt") == LoadoutVerdict::Reject,
		"titan weapon composite is illegal for pilots");
	Check(verdict("pilotLoadouts[0].primary", "mp_titanweapon_xo16") == LoadoutVerdict::Reject,
		"stock titan weapon is illegal for pilots");

	// Titan loadouts: titan weapons are legal, pilot weapons are not.
	Check(verdict("titanLoadouts[0].primary", "mp_titanweapon_minigun") == LoadoutVerdict::Accept,
		"minigun is legal for titans");
	Check(verdict("titanLoadouts[0].special", "mp_titanweapon_charge_cannon") == LoadoutVerdict::Accept,
		"charge cannon is legal for titans");
	Check(verdict("titanLoadouts[0].primaryMod", "mp_titanweapon_minigun_burn_mod_thunderbolt") == LoadoutVerdict::Accept,
		"minigun composite is legal for titans");
	Check(verdict("titanLoadouts[0].primary", "mp_weapon_sr_valkyrie") == LoadoutVerdict::Reject,
		"valkyrie is illegal for titans");
	Check(verdict("titanLoadouts[0].primary", "mp_weapon_twinb_shotgun") == LoadoutVerdict::Reject,
		"twin-b is illegal for titans");
	Check(verdict("titanLoadouts[0].primary", "mp_weapon_rspn101") == LoadoutVerdict::Reject,
		"stock pilot weapon is illegal for titans");
	Check(verdict("titanLoadouts[0].primary", "mp_titanweapon_xo16") == LoadoutVerdict::Neutral,
		"stock titan weapon goes to the schema for titans");
	Check(verdict("titanLoadouts[0].primary", "mp_weapon_mega6") == LoadoutVerdict::Accept,
		"the remaining mega slots keep their titan exemption");
	Check(verdict("titanLoadouts[0].primary", "mp_weapon_mega10") == LoadoutVerdict::Accept,
		"mega10 keeps its titan exemption");
	Check(verdict("titanLoadouts[0].name", "scout") == LoadoutVerdict::Neutral,
		"a name has no weapon rule");

	// Keys without a loadout have no weapon rule at all.
	Check(verdict("newLoadoutItems[mp_weapon_sr_valkyrie]", "1") == LoadoutVerdict::Neutral,
		"unlock flags have no weapon rule");
	Check(verdict("newMods[mp_titanweapon_minigun_burn_mod_thunderbolt]", "1") == LoadoutVerdict::Neutral,
		"titan mod flag has no weapon rule");

	// Old names from an older client are migrated first and then follow the new rules.
	const std::string oldTitan = Renamed("mp_weapon_mega3");
	Check(JudgeLoadoutValue("titanLoadouts[1].primary", oldTitan) == LoadoutVerdict::Accept,
		"old minigun name is accepted for titans once migrated");
	Check(JudgeLoadoutValue("pilotLoadouts[1].primary", oldTitan) == LoadoutVerdict::Reject,
		"old minigun name is rejected for pilots once migrated");
	const std::string oldPilot = Renamed("mp_weapon_mega1");
	Check(JudgeLoadoutValue("pilotLoadouts[1].primary", oldPilot) == LoadoutVerdict::Neutral,
		"old valkyrie name is legal for pilots once migrated");
	Check(JudgeLoadoutValue("titanLoadouts[1].primary", oldPilot) == LoadoutVerdict::Reject,
		"old valkyrie name is rejected for titans once migrated");
}

void TestPersistentPlayerSlots()
{
	using PersistentDataSlots::IsValidPlayerSlot;
	using PersistentDataSlots::IsReplayPlayerSlot;
	Check(!IsValidPlayerSlot(-1, 18), "reject negative player slot");
	Check(IsValidPlayerSlot(0, 18), "accept first player slot");
	Check(IsValidPlayerSlot(17, 18), "accept final 18-player slot");
	Check(!IsValidPlayerSlot(18, 18), "reject replay slot after 18 players");
	Check(IsReplayPlayerSlot(18, 19), "identify replay slot");
	Check(!IsReplayPlayerSlot(17, 19), "do not identify final client as replay");
	Check(IsReplayPlayerSlot(64, 65), "identify replay slot of 65 slots");
	Check(!IsReplayPlayerSlot(18, 65), "slot 18 is a player with 65 slots");
	Check(!IsValidPlayerSlot(0, 0), "reject player slot before server initialization");
	Check(!IsValidPlayerSlot(0, 65), "reject unsupported max-client count");
}

// The client's connect-time data arrived (a client without any data).
void ReceiveClientData(PersistentDataState::PlayerState& state)
{
	PersistentDataState::EntryList none;
	PersistentDataState::ApplyClientUpdate(state, none, {}, PersistentDataState::ReportKind::Signon, false);
}

void TestSessionBinding()
{
	using namespace PersistentDataState;
	PlayerState state;
	Check(!BeginSession(state, SessionKey{}), "reject a session without a netchannel");
	Check(BeginSession(state, SessionKey{ 0x1000, -1 }), "bind first connection");
	Check(RecordServerWrite(state, "__ xp", "100", nullptr, 0.0, true) == WriteOutcome::KeepLocal, "a write before the client data stays local");
	Check(BeginSession(state, SessionKey{ 0x1000, 7 }), "late userid on same connection");
	Check(state.local.size() == 1, "late userid keeps the session's writes");
	Check(BeginSession(state, SessionKey{ 0x1000, 8 }), "new userid in same slot");
	Check(state.local.empty() && state.pending.empty() && state.values.empty(), "new userid wipes the previous player's writes");
	RecordServerWrite(state, "__ xp", "100", nullptr, 0.0, true);
	Check(BeginSession(state, SessionKey{ 0x2000, 8 }), "new netchannel in same slot");
	Check(state.local.empty() && state.pending.empty() && state.values.empty() && !state.dataReceived, "new netchannel wipes the previous player's writes");
}

void TestServerWriteSurvivesReconnectSnapshot()
{
	// The changelevel rollback: the server writes, the netchannel is cleared
	// before the command reaches the client, and the client reconnects with
	// its old snapshot.
	using namespace PersistentDataState;
	PlayerState state;
	BeginSession(state, SessionKey{ 0x1000, 3 });

	const std::string clientXp = "100";
	ReceiveClientData(state);
	Check(RecordServerWrite(state, "__ xp", "250", &clientXp, 10.0, false) == WriteOutcome::Send, "server write must be sent");
	Check(*Find(state, "__ xp") == "250", "reads see the pending write immediately");

	EntryList snapshot{ { "__ xp", "100" }, { "__ gen", "1" } };
	ApplyClientUpdate(state, snapshot, {}, ReportKind::FullSnapshot, false);
	Check(snapshot[0].second == "250", "stale snapshot value is rewritten to the pending write");
	Check(snapshot[1].second == "1", "unrelated values pass through");
	Check(state.pending.count("__ xp") == 1, "stale snapshot does not acknowledge the write");

	EntryList due = CollectResends(state, 10.1);
	Check(due.size() == 1 && due[0].first == "__ xp" && due[0].second == "250",
		"full snapshot triggers an immediate resend");
	Check(CollectResends(state, 10.2).empty(), "no duplicate resend right away");

	EntryList echo{ { "__ xp", "250" } };
	ApplyClientUpdate(state, echo, {}, ReportKind::Delta, false);
	Check(state.pending.empty(), "client echo acknowledges the write");
	Check(Find(state, "__ xp") == nullptr, "acknowledged write falls back to the engine table");
}

void TestSnapshotMissingPendingKeyIsAppended()
{
	using namespace PersistentDataState;
	PlayerState state;
	BeginSession(state, SessionKey{ 0x1000, 3 });
	ReceiveClientData(state);
	RecordServerWrite(state, "__ challenges[5].progress", "3", nullptr, 0.0, false);

	EntryList snapshot{ { "__ xp", "100" } };
	ApplyClientUpdate(state, snapshot, {}, ReportKind::FullSnapshot, false);
	Check(snapshot.size() == 2, "pending key missing from a full snapshot is appended");
	Check(snapshot[1].first == "__ challenges[5].progress" && snapshot[1].second == "3",
		"appended entry carries the pending value");

	EntryList delta{ { "__ xp", "101" } };
	ApplyClientUpdate(state, delta, {}, ReportKind::Delta, false);
	Check(delta.size() == 1, "deltas are never padded");
}

void TestOlderEchoDoesNotAcknowledgeNewerWrite()
{
	using namespace PersistentDataState;
	PlayerState state;
	BeginSession(state, SessionKey{ 0x1000, 3 });
	ReceiveClientData(state);
	RecordServerWrite(state, "__ xp", "200", nullptr, 0.0, false);
	RecordServerWrite(state, "__ xp", "300", nullptr, 0.1, false);

	EntryList olderEcho{ { "__ xp", "200" } };
	ApplyClientUpdate(state, olderEcho, {}, ReportKind::Delta, false);
	Check(olderEcho[0].second == "300", "echo of an older write is rewritten to the newest");
	Check(state.pending.count("__ xp") == 1, "echo of an older write keeps the newest pending");

	EntryList newestEcho{ { "__ xp", "300" } };
	ApplyClientUpdate(state, newestEcho, {}, ReportKind::Delta, false);
	Check(state.pending.empty(), "echo of the newest write acknowledges it");
}

void TestDuplicateReportsCannotReplacePendingWrite()
{
	using namespace PersistentDataState;
	for (bool fullSnapshot : { false, true }) {
		for (bool keepMirror : { false, true }) {
			PlayerState state;
			BeginSession(state, SessionKey{ 0x1000, 3 });
			ReceiveClientData(state);
			RecordServerWrite(state, "__ xp", "300", nullptr, 0.0, keepMirror);

			EntryList reports{ { "__ xp", "300" }, { "__ xp", "100" } };
			ApplyClientUpdate(state, reports, {}, fullSnapshot ? ReportKind::FullSnapshot : ReportKind::Delta, keepMirror);
			Check(reports[0].second == "300" && reports[1].second == "300",
				"an early acknowledgement cannot expose a later stale report");
			Check(state.pending.count("__ xp") == 1 && *Find(state, "__ xp") == "300",
				"the last stale report keeps the write pending");

			EntryList acknowledged{ { "__ xp", "100" }, { "__ xp", "300" } };
			ApplyClientUpdate(state, acknowledged, {}, fullSnapshot ? ReportKind::FullSnapshot : ReportKind::Delta, keepMirror);
			Check(acknowledged[0].second == "300" && acknowledged[1].second == "300",
				"every duplicate report is reconciled before acknowledging");
			Check(state.pending.empty(), "the last current report acknowledges the write");
			if (keepMirror)
				Check(*Find(state, "__ xp") == "300", "the mirror retains the acknowledged value");
		}
	}
}

void TestRedundantWritesAreNotSent()
{
	using namespace PersistentDataState;
	PlayerState state;
	BeginSession(state, SessionKey{ 0x1000, 3 });
	ReceiveClientData(state);
	const std::string clientValue = "5";
	Check(RecordServerWrite(state, "__ gen", "5", &clientValue, 0.0, false) == WriteOutcome::Unchanged, "write equal to the client value is skipped");
	Check(state.pending.empty(), "skipped write is not pending");
	Check(RecordServerWrite(state, "__ gen", "6", &clientValue, 0.0, false) == WriteOutcome::Send, "changed value is sent");
	Check(RecordServerWrite(state, "__ gen", "6", &clientValue, 0.0, false) == WriteOutcome::Unchanged, "repeat of a pending value is skipped");
	const std::string staleClient = "6";
	Check(RecordServerWrite(state, "__ gen", "5", &staleClient, 0.0, false) == WriteOutcome::Send,
		"write compares against the pending value, not the engine table");
}

void TestTimedResendBackoff()
{
	using namespace PersistentDataState;
	PlayerState state;
	BeginSession(state, SessionKey{ 0x1000, 3 });
	ReceiveClientData(state);
	RecordServerWrite(state, "__ xp", "1", nullptr, 0.0, false);

	Check(CollectResends(state, 1.0).empty(), "no resend before the first delay");
	Check(CollectResends(state, 2.0).size() == 1, "first timed resend after 2s");
	Check(CollectResends(state, 5.0).empty(), "second resend waits 4s");
	Check(CollectResends(state, 6.0).size() == 1, "second timed resend after 4s");
	double now = 6.0;
	int sent = 2;
	for (int i = 0; i < 20; ++i) {
		now += 1000.0;
		sent += static_cast<int>(CollectResends(state, now).size());
	}
	Check(sent == kMaxTimedResends, "timed resends are capped");

	EntryList snapshot{ { "__ xp", "0" } };
	ApplyClientUpdate(state, snapshot, {}, ReportKind::FullSnapshot, false);
	Check(CollectResends(state, now + 0.01).size() == 1, "a reconnect snapshot resends even after the cap");
}

void TestMirrorKeepsFullDataSet()
{
	// R1O servers mirror the whole data set. A delta must never shrink it (the
	// old implementation treated any large delta as a full replacement).
	using namespace PersistentDataState;
	PlayerState state;
	BeginSession(state, SessionKey{ 0x1000, 3 });
	ReceiveClientData(state);
	EntryList snapshot;
	for (int i = 0; i < 100; ++i)
		snapshot.emplace_back("__ k" + std::to_string(i), std::to_string(i));
	ApplyClientUpdate(state, snapshot, {}, ReportKind::FullSnapshot, true);
	Check(state.values.size() == 100, "snapshot fills the mirror");

	EntryList bigDelta;
	for (int i = 0; i < 40; ++i)
		bigDelta.emplace_back("__ k" + std::to_string(i), "changed");
	ApplyClientUpdate(state, bigDelta, {}, ReportKind::Delta, true);
	Check(state.values.size() == 100, "large delta keeps the rest of the mirror");
	Check(state.values["__ k0"] == "changed" && state.values["__ k99"] == "99", "delta merges into the mirror");

	RecordServerWrite(state, "__ k50", "server", nullptr, 0.0, true);
	Check(*Find(state, "__ k50") == "server", "mirror reads see the server write");
	EntryList staleSnapshot{ { "__ k50", "50" } };
	ApplyClientUpdate(state, staleSnapshot, {}, ReportKind::FullSnapshot, true);
	Check(state.values.size() == 1 && state.values["__ k50"] == "server",
		"full snapshot replaces the mirror but keeps the pending write");
}

void TestSchema()
{
	const std::string code =
		"::Gens <- { gen0 = 0, [\"gen1\"] = 1, gen2 = 2 }\n"
		"AddPersistenceEnum(\"genEnum\", Gens)\n"
		"AddPersistenceArray(\"pilotLoadouts\", 3)\n"
		"AddPersistenceArray(\"byGen\", \"genEnum\")\n"
		"AddPersistenceKey(\"gen\", \"int\")\n"
		"AddPersistenceKey(\"ranked\", \"bool\")\n"
		"AddPersistenceKey(\"pilotLoadouts.primary\", \"string\")\n"
		"AddPersistenceKey(\"byGen.kills\", \"int\")\n"
		"AddPersistenceKey(\"favorite\", \"genEnum\")\n";
	const CPersistentDataSchema schema = CPersistentDataSchema::Parse(code);
	Check(schema.KeyCount() == 5, "schema keys parsed");
	Check(schema.IsValid("gen", "9"), "gen 9 is valid");
	Check(!schema.IsValid("gen", "10"), "gen above 9 is rejected");
	Check(schema.IsValid("ranked", "true") && !schema.IsValid("ranked", "2"), "bool values");
	Check(schema.IsValid("pilotLoadouts[2].primary", "mp_weapon_rspn101"), "fixed array index in range");
	Check(!schema.IsValid("pilotLoadouts[3].primary", "mp_weapon_rspn101"), "fixed array index out of range");
	Check(!schema.IsValid("pilotLoadouts[0].primary", "mp_titanweapon_xo16"), "pilot loadout rejects titan weapons");
	Check(schema.IsValid("byGen[GEN1].kills", "5"), "enum index matches case-insensitively");
	Check(schema.IsValid("byGen[2].kills", "5") && !schema.IsValid("byGen[3].kills", "5"), "numeric enum index bounded by the enum");
	Check(schema.IsValid("favorite", "pdata_null") && !schema.IsValid("favorite", "gen9"), "enum values");
	Check(!schema.IsValid("unknown", "1"), "unknown key is rejected");
	std::string badIndex;
	std::string badArray;
	Check(!schema.ValidateArrayIndices("pilotLoadouts[7].primary", &badIndex, &badArray)
		&& badIndex == "7" && badArray == "pilotLoadouts", "out of bound index is reported");
}

void TestWritesBeforeClientDataStayLocal()
{
	// A write computed before the client's data arrived (new-player defaults,
	// loadout repairs from default reads) must never reach the client.
	using namespace PersistentDataState;
	for (bool keepMirror : { false, true }) {
		PlayerState state;
		BeginSession(state, SessionKey{ 0x1000, 3 });
		Check(RecordServerWrite(state, "__ pilotLoadouts[0].primary", "mp_weapon_rspn101", nullptr, 0.0, keepMirror)
			== WriteOutcome::KeepLocal, "a write before the client data is kept local");
		Check(state.pending.empty(), "a local write is not pending");
		Check(*Find(state, "__ pilotLoadouts[0].primary") == "mp_weapon_rspn101", "reads see the local write");
		Check(CollectResends(state, 100.0).empty(), "a local write is never sent");

		EntryList snapshot{ { "__ pilotLoadouts[0].primary", "mp_weapon_car" }, { "__ xp", "422000" } };
		ApplyClientUpdate(state, snapshot, {}, ReportKind::FullSnapshot, keepMirror);
		Check(state.dataReceived, "the full snapshot is the client's data");
		Check(snapshot[0].second == "mp_weapon_car", "a local write never rewrites the client's value");
		Check(state.local.empty(), "the client's data replaces local writes");
		if (keepMirror)
			Check(*Find(state, "__ pilotLoadouts[0].primary") == "mp_weapon_car", "reads see the client's value");
		else
			Check(Find(state, "__ pilotLoadouts[0].primary") == nullptr, "reads fall back to the engine table");
		Check(RecordServerWrite(state, "__ xp", "422100", nullptr, 1.0, keepMirror) == WriteOutcome::Send,
			"writes after the data arrived are sent");
	}
}

void TestSignonWithoutDataIsReady()
{
	// A client without any data omits the full-snapshot marker; its signon
	// still tells the server there is nothing to wait for.
	using namespace PersistentDataState;
	PlayerState state;
	BeginSession(state, SessionKey{ 0x1000, 3 });
	EntryList delta;
	ApplyClientUpdate(state, delta, {}, ReportKind::Delta, false);
	Check(!state.dataReceived, "a delta is not the client's data set");
	EntryList signon;
	ApplyClientUpdate(state, signon, {}, ReportKind::Signon, false);
	Check(state.dataReceived, "the signon makes a new player's data known");
	Check(RecordServerWrite(state, "__ previouslyInitialized", "1", nullptr, 0.0, false) == WriteOutcome::Send,
		"new-player defaults reach a client that has no data");

	Check(ClassifyReport(true, true) == ReportKind::FullSnapshot, "the marker wins");
	Check(ClassifyReport(true, false) == ReportKind::FullSnapshot, "marker without signon");
	Check(ClassifyReport(false, true) == ReportKind::Signon, "signon without marker");
	Check(ClassifyReport(false, false) == ReportKind::Delta, "neither");
}

void TestRejectedKeysAreNeverOverwritten()
{
	// A server whose schema rejects a client value (another version, a mod)
	// reads a default for it; its "repair" must not replace the client's value.
	using namespace PersistentDataState;
	for (bool keepMirror : { false, true }) {
		PlayerState state;
		BeginSession(state, SessionKey{ 0x1000, 3 });
		const std::string primary = "__ pilotLoadouts[0].primary";
		EntryList snapshot{ { "__ xp", "422000" } };
		ApplyClientUpdate(state, snapshot, { primary }, ReportKind::FullSnapshot, keepMirror);
		Check(RecordServerWrite(state, primary, "mp_weapon_rspn101", nullptr, 0.0, keepMirror) == WriteOutcome::KeepLocal,
			"a write to a rejected key stays local");
		Check(*Find(state, primary) == "mp_weapon_rspn101", "the server reads its own fallback");
		Check(CollectResends(state, 100.0).empty(), "the fallback is never sent");
		Check(RecordServerWrite(state, "__ xp", "422100", nullptr, 0.0, keepMirror) == WriteOutcome::Send,
			"readable keys are written as usual");

		// The client switches to a value this server can read: writes resume.
		EntryList readable{ { primary, "mp_weapon_r97" } };
		ApplyClientUpdate(state, readable, {}, ReportKind::Delta, keepMirror);
		Check(state.rejected.empty() && state.local.empty(), "a readable report ends the rejection");
		Check(RecordServerWrite(state, primary, "mp_weapon_g2", nullptr, 0.0, keepMirror) == WriteOutcome::Send,
			"a readable key is written again");

		// The client changes it to an unreadable value: the pending write is stale.
		EntryList none;
		ApplyClientUpdate(state, none, { primary }, ReportKind::Delta, keepMirror);
		Check(state.pending.count(primary) == 0, "a rejected report drops the server's pending write");
		if (keepMirror)
			Check(Find(state, primary) == nullptr, "the mirror forgets the stale value");

		// A reconnect snapshot that the server can read clears the rejection.
		EntryList again{ { primary, "mp_weapon_car" } };
		ApplyClientUpdate(state, again, {}, ReportKind::FullSnapshot, keepMirror);
		Check(state.rejected.empty(), "a full snapshot replaces the rejected set");
	}
}

void TestProgressionVerdicts()
{
	using namespace PersistentDataStore;
	const Entries store{
		{ "xp", "422000" }, { "gen", "1" }, { "initializedVersion", "22" }, { "previouslyInitialized", "1" },
		{ "pilotLoadouts[0].primary", "mp_weapon_car" },
	};
	const auto judge = [&](const char* key, const char* value) { return JudgeServerProgressionWrite(store, key, value); };
	Check(judge("xp", "422550") == ProgressionVerdict::Accept, "xp may grow");
	Check(judge("xp", "422000") == ProgressionVerdict::Accept, "an unchanged xp is accepted");
	Check(judge("xp", "550") == ProgressionVerdict::AwaitRegen, "an xp fall waits for a regeneration");
	Check(judge("xp", "0") == ProgressionVerdict::AwaitRegen, "a regeneration's xp 0 waits for its gen");
	Check(judge("gen", "2") == ProgressionVerdict::CompletesRegen, "a gen increase completes a regeneration");
	Check(judge("gen", "1") == ProgressionVerdict::Accept, "an unchanged gen is accepted");
	Check(judge("gen", "0") == ProgressionVerdict::Refuse, "gen never falls");
	Check(judge("initializedVersion", "0") == ProgressionVerdict::Refuse, "initializedVersion never falls");
	Check(judge("initializedVersion", "23") == ProgressionVerdict::Accept, "initializedVersion may grow");
	Check(judge("previouslyInitialized", "0") == ProgressionVerdict::Refuse, "an initialized player stays initialized");
	Check(judge("previouslyInitialized", "pdata_null") == ProgressionVerdict::Refuse, "a cleared flag is refused");
	Check(judge("previouslyInitialized", "1") == ProgressionVerdict::Accept, "setting the flag again is fine");
	Check(judge("pilotLoadouts[0].primary", "mp_weapon_rspn101") == ProgressionVerdict::Accept,
		"other keys are not judged");

	const Entries fresh;
	Check(JudgeServerProgressionWrite(fresh, "xp", "0") == ProgressionVerdict::Accept, "a new player takes any xp");
	Check(JudgeServerProgressionWrite(fresh, "previouslyInitialized", "0") == ProgressionVerdict::Accept,
		"a new player takes any flag");
}
void TestScoreboard64SchemaAndRoundTrip()
{
	// Matches CORE fbf1c48's expanded savedScoreboardData arrays (32 per team = 64 players).
	const std::string code =
		"::gameModes <- { tdm = 0, cp = 1, at = 2, coop = 8 }\n"
		"AddPersistenceEnum(\"gameModes\", gameModes)\n"
		"::maps <- { mp_fracture = 7, mp_angel_city = 3 }\n"
		"AddPersistenceEnum(\"maps\", maps)\n"
		"AddPersistenceKey(\"savedScoreboardData.maxTeamPlayers\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.numPlayersIMC\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.numPlayersMCOR\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playerIndex\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.gameMode\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.map\", \"int\")\n"
		"AddPersistenceArray(\"savedScoreboardData.playersIMC\", 32)\n"
		"AddPersistenceKey(\"savedScoreboardData.playersIMC.name\", \"string\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersIMC.xuid\", \"string\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersIMC.level\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersIMC.gen\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersIMC.score_assault\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersIMC.score_defense\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersIMC.score_kills\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersIMC.score_deaths\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersIMC.score_titanKills\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersIMC.score_npcKills\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersIMC.score_assists\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersIMC.playingRanked\", \"bool\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersIMC.rank\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersIMC.matchPerformance\", \"float\")\n"
		"AddPersistenceArray(\"savedScoreboardData.playersMCOR\", 32)\n"
		"AddPersistenceKey(\"savedScoreboardData.playersMCOR.name\", \"string\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersMCOR.xuid\", \"string\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersMCOR.level\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersMCOR.gen\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersMCOR.score_assault\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersMCOR.score_defense\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersMCOR.score_kills\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersMCOR.score_deaths\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersMCOR.score_titanKills\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersMCOR.score_npcKills\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersMCOR.score_assists\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersMCOR.playingRanked\", \"bool\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersMCOR.rank\", \"int\")\n"
		"AddPersistenceKey(\"savedScoreboardData.playersMCOR.matchPerformance\", \"float\")\n";

	const CPersistentDataSchema schema = CPersistentDataSchema::Parse(code);
	Check(schema.IsValid("savedScoreboardData.playersIMC[0].name", "Pilot0"), "EOG 64p: IMC[0] valid");
	Check(schema.IsValid("savedScoreboardData.playersIMC[9].score_kills", "14"), "EOG 64p: IMC[9] past legacy 9-row cap valid");
	Check(schema.IsValid("savedScoreboardData.playersIMC[31].score_titanKills", "3"), "EOG 64p: IMC[31] valid");
	Check(schema.IsValid("savedScoreboardData.playersMCOR[31].matchPerformance", "1.25"), "EOG 64p: MCOR[31] float valid");
	Check(!schema.IsValid("savedScoreboardData.playersIMC[32].name", "Overflow"), "EOG 64p: IMC[32] rejected");
	Check(!schema.IsValid("savedScoreboardData.playersMCOR[32].score_kills", "1"), "EOG 64p: MCOR[32] rejected");

	// Full 64-player end-of-game payload (32 IMC + 32 MCOR x 14 fields + summary keys) round-trips
	// cleanly through both the packed wire codec and the persistent store file format.
	std::vector<PersistentDataCodec::Entry> wireEntries;
	PersistentDataStore::Entries storeEntries;
	const auto addEntry = [&](const std::string& key, const std::string& value) {
		Check(schema.IsValid(key, value), "EOG 64p: generated key/value valid");
		wireEntries.push_back({ key, value });
		storeEntries.emplace(key, value);
	};

	addEntry("savedScoreboardData.maxTeamPlayers", "32");
	addEntry("savedScoreboardData.numPlayersIMC", "32");
	addEntry("savedScoreboardData.numPlayersMCOR", "32");
	addEntry("savedScoreboardData.playerIndex", "31");
	addEntry("savedScoreboardData.gameMode", "0");
	addEntry("savedScoreboardData.map", "7");

	for (const char* team : { "playersIMC", "playersMCOR" }) {
		for (int i = 0; i < 32; ++i) {
			const std::string prefix = std::string("savedScoreboardData.") + team + "[" + std::to_string(i) + "].";
			addEntry(prefix + "name", std::string("Pilot_") + team + "_" + std::to_string(i));
			addEntry(prefix + "xuid", "0");
			addEntry(prefix + "level", std::to_string(1 + (i % 50)));
			addEntry(prefix + "gen", std::to_string(i % 10));
			addEntry(prefix + "score_assault", std::to_string(i * 10));
			addEntry(prefix + "score_defense", std::to_string(i * 5));
			addEntry(prefix + "score_kills", std::to_string(i));
			addEntry(prefix + "score_deaths", std::to_string(31 - i));
			addEntry(prefix + "score_titanKills", std::to_string(i / 4));
			addEntry(prefix + "score_npcKills", std::to_string(i * 2));
			addEntry(prefix + "score_assists", std::to_string(i % 7));
			addEntry(prefix + "playingRanked", "false");
			addEntry(prefix + "rank", "0");
			addEntry(prefix + "matchPerformance", "0");
		}
	}

	std::string encoded;
	std::vector<PersistentDataCodec::Entry> decoded;
	Check(PersistentDataCodec::Encode(wireEntries, encoded), "EOG 64p: codec encodes 902 entries");
	Check(PersistentDataCodec::Decode(encoded, decoded) && decoded.size() == wireEntries.size(),
		"EOG 64p: codec decodes all 902 entries");
	Check(decoded.back().key == wireEntries.back().key && decoded.back().value == wireEntries.back().value,
		"EOG 64p: codec preserves 32nd MCOR row");

	const std::string serialized = PersistentDataStore::Serialize(storeEntries);
	PersistentDataStore::Entries parsed;
	Check(PersistentDataStore::Parse(serialized, parsed) == PersistentDataStore::ParseStatus::Valid
		&& parsed == storeEntries, "EOG 64p: store round-trips all 902 entries");
}
}

int PData_RunCodecTests()
{
	failures = 0;
	TestPackedRoundTrip();
	TestPackedLimits();
	TestStoreRoundTrip();
	TestStoreDetectsDamage();
	TestStoreRejectsUnsafeTokens();
	TestLegacyProfileMigration();
	TestLegacyMerge();
	TestRenameTokens();
	TestRenameMigratesProfile();
	TestRenameConflictAndIdempotence();
	TestRenameLegacyProfile();
	TestLoadoutVerdicts();
	TestPersistentPlayerSlots();
	TestSessionBinding();
	TestServerWriteSurvivesReconnectSnapshot();
	TestSnapshotMissingPendingKeyIsAppended();
	TestOlderEchoDoesNotAcknowledgeNewerWrite();
	TestDuplicateReportsCannotReplacePendingWrite();
	TestRedundantWritesAreNotSent();
	TestTimedResendBackoff();
	TestMirrorKeepsFullDataSet();
	TestWritesBeforeClientDataStayLocal();
	TestSignonWithoutDataIsReady();
	TestRejectedKeysAreNeverOverwritten();
	TestProgressionVerdicts();
	TestSchema();
	TestScoreboard64SchemaAndRoundTrip();

	if (failures) {
		std::cerr << failures << " persistent-data test(s) failed\n";
		return failures;
	}
	std::cout << "All persistent-data tests passed\n";
	return 0;
}
