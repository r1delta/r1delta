//===========================================================================//
//
// Purpose: Tests of per-key KeyValues override merge semantics and override
//          target selection (filesystem/kv_merge.h).
//
//===========================================================================//
#include "core/stdafx.h"
#include "filesystem/kv_merge.h"
#include "filesystem_tests.h"

using namespace KvMerge;

static void TestTargets()
{
	std::string svCanonical;

	Check(IsOverrideTarget("playlists.txt"), "playlists.txt is an override target");
	Check(CanonicalTarget("tfoplaylists.txt", svCanonical) && svCanonical == "playlists.txt",
		"tfoplaylists.txt aliases playlists.txt as an override target");
	Check(IsOverrideTarget("scripts\\weapons\\mp_weapon_car.txt"), "weapon KeyValues are an override target");
	Check(IsOverrideTarget("scripts\\mp_weapon_car.txt"), "fallback scripts/<weapon>.txt is an override target");
	Check(!IsOverrideTarget("scripts\\weapons\\mp_weapon_car.ctx"), "encrypted .ctx weapon binaries are not KV targets");
	Check(IsOverrideTarget("scripts\\players\\mp\\pilot_grunt.set"), "player class .set is an override target");
	Check(IsOverrideTarget("scripts\\players\\mp\\titan_ctt.set"), "titan class .set is an override target");
	Check(!IsOverrideTarget("scripts\\weapons\\nested\\mp_weapon_car.txt"), "nested weapon paths are not targets");
	Check(!IsOverrideTarget("scripts\\weapon_manifest.txt"), "weapon manifest is not a per-key target");
	Check(!IsOverrideTarget("scripts\\vscripts\\weapons\\mp_weapon_x.nut"), "scripts are not KV targets");
	Check(!IsOverrideTarget("scripts\\players\\mp\\classes.txt"), "class list is not a .set target");
	Check(!IsOverrideTarget("scripts\\weapons\\"), "a bare directory is not a target");
	Check(!CanonicalTarget("other.txt", svCanonical), "unrelated files are not targets");
}

static void TestPlaylistMerge()
{
	const std::string svBase =
		"\"playlists\"\n"
		"{\n"
		"\t\"version\"\t\t\"stable\"\n"
		"\t\"at\"\n"
		"\t{\n"
		"\t\t\"vars\"\n"
		"\t\t{\n"
		"\t\t\t\"name\"\t\t\"#PL_attrition\"\n"
		"\t\t\t\"max players\"\t\t\"12\"\n"
		"\t\t\t\"TDM_scorelimit\"\t\t\"50\"\n"
		"\t\t}\n"
		"\t}\n"
		"}\n";
	const std::vector<std::string> vecPatches =
	{
		"\"playlists\"\n{\n\t\"at\"\n\t{\n\t\t\"vars\"\n\t\t{\n\t\t\t\"max players\"\t\"16\"\n\t\t\t\"base_extra\"\t\"on\"\n\t\t}\n\t}\n}\n",
		"\"playlists\"\n{\n\t\"at\"\n\t{\n\t\t\"vars\"\n\t\t{\n\t\t\t\"max players\"\t\"20\"\n\t\t\t\"second_extra\"\t\"2\"\n\t\t}\n\t}\n}\n"
	};

	std::string svMerged;
	std::string svError;
	Check(Apply(svBase, {}, svMerged, svError) && svMerged == svBase, "no patches leaves the base untouched");
	Check(Apply(svBase, vecPatches, svMerged, svError), "merge playlist patches");
	Check(svMerged.find("\"max players\"\t\t\"20\"") != std::string::npos, "later patch overrides the earlier one");
	Check(svMerged.find("\"base_extra\"\t\t\"on\"") != std::string::npos, "earlier patch adds a key the later one does not name");
	Check(svMerged.find("\"second_extra\"\t\t\"2\"") != std::string::npos, "later patch adds a key");
	Check(svMerged.find("\"TDM_scorelimit\"\t\t\"50\"") != std::string::npos, "unpatched keys are kept");
	Check(svMerged.find("\"name\"\t\t\"#PL_attrition\"") != std::string::npos, "unpatched sibling keys are kept");
	Check(svMerged.find("\"version\"\t\t\"stable\"") != std::string::npos, "unpatched top-level keys are kept");
}

static void TestSetFileAndDirectives()
{
	const std::string svBase =
		"#base \"pilot_male_cq.set\"\n"
		"\"pilot_grunt\"\n"
		"{\n"
		"\t\"global\"\n"
		"\t{\n"
		"\t\tmodel\t\t\t\t\"models/a.mdl\"\n"
		"\t\tbodymodel_imc\t\t\"models/old.mdl\"\n"
		"\t}\n"
		"}\n";
	const std::vector<std::string> vecPatches =
	{
		"\"pilot_grunt\"\n{\n\t\"global\"\n\t{\n\t\t\"bodyModel_IMC\"\t\"models/new.mdl\"\n\t\t\"armsmodel_imc\"\t\"models/arms.mdl\"\n\t}\n}\n"
	};

	std::string svMerged;
	std::string svError;
	Check(Apply(svBase, vecPatches, svMerged, svError), "merge a .set patch with unquoted base keys");
	Check(svMerged.rfind("#base \"pilot_male_cq.set\"\n", 0) == 0, "keep the #base directive of a .set file");
	Check(svMerged.find("\"bodymodel_imc\"\t\t\"models/new.mdl\"") != std::string::npos,
		"key comparison is case-insensitive and the base key is updated in place");
	Check(svMerged.find("\"model\"\t\t\"models/a.mdl\"") != std::string::npos, "unpatched set key is kept");
	Check(svMerged.find("\"armsmodel_imc\"\t\t\"models/arms.mdl\"") != std::string::npos, "missing set key is added");
}

static void TestEscapesAndEmptyBase()
{
	std::string svMerged;
	std::string svError;
	const std::vector<std::string> vecPatch =
	{
		"\"WeaponData\"\n{\n\t\"printname\"\t\"a \\\"quoted\\\" \\\\ value\\nline\"\n}\n"
	};

	Check(Apply("", vecPatch, svMerged, svError), "an empty base adopts the patch document");
	Check(svMerged.find("\"a \\\"quoted\\\" \\\\ value\\nline\"") != std::string::npos, "escape values on write");

	const std::vector<std::string> vecEcho = { svMerged };
	std::string svAgain;
	Check(Apply(svMerged, vecEcho, svAgain, svError) && svAgain == svMerged, "merged output parses again");
}

static void TestMalformed()
{
	std::string svMerged = "unchanged";
	std::string svError;
	const std::string svBase = "\"playlists\"\n{\n\t\"a\"\t\"1\"\n}\n";

	Check(!Apply(svBase, { "\"other\"\n{\n\t\"a\"\t\"2\"\n}\n" }, svMerged, svError)
		&& svMerged == "unchanged" && !svError.empty(), "reject a patch with another root key");
	Check(!Apply(svBase, { "" }, svMerged, svError), "reject an empty patch");
	Check(!Apply(svBase, { "\"playlists\"\n{\n\t\"a\"\n" }, svMerged, svError), "reject an unterminated patch");
	Check(!Apply(svBase, { "\"playlists\"\n{\n\t\"a\"\t\"2\"\n}\ntrailing\n" }, svMerged, svError),
		"reject trailing data after the root block");
	Check(!Apply("\"broken\"\n{\n\t\"a\"\t\"1\"\n", { "\"broken\"\n{\n\t\"a\"\t\"2\"\n}\n" }, svMerged, svError),
		"reject a malformed base");
}

static void TestConditionalsAndRawPaths()
{
	const std::string svBase =
		"\"WeaponData\"\n"
		"{\n"
		"\t\"viewmodel\"\t\"models\\weapons\\car\\ptpov_car.mdl\"\n"
		"\t\"damage_near_value\"\t\"25\" [!$X360]\n"
		"\t\"damage_near_value\"\t\"99\" [$DURANGO]\n"
		"\t\"ConsoleBlock\" [$DURANGO]\n"
		"\t{\n"
		"\t\t\"bad\"\t\"1\"\n"
		"\t}\n"
		"\t\"LocalizedStrings\"\n"
		"\t{\n"
		"\t\t\"lang\"\t\"english\"\n"
		"\t\t\"lang\"\t\"french\"\n"
		"\t}\n"
		"}\n";
	const std::vector<std::string> vecPatches =
	{
		"\"WeaponData\"\n"
		"{\n"
		"\t\"damage_near_value\"\t\"30\"\n"
		"\t\"LocalizedStrings\"\n"
		"\t{\n"
		"\t\t\"lang\"\t\"english_override\"\n"
		"\t\t\"lang\"\t\"french_override\"\n"
		"\t}\n"
		"}\n"
	};

	std::string svMerged;
	std::string svError;
	Check(Apply(svBase, vecPatches, svMerged, svError), "merge weapon KV with conditionals, raw Windows paths, and duplicate siblings");
	Check(svMerged.find("\"models\\weapons\\car\\ptpov_car.mdl\"") != std::string::npos,
		"raw Windows backslash paths are not doubled");
	Check(svMerged.find("\"damage_near_value\"\t\t\"30\"") != std::string::npos,
		"PC conditional key merged cleanly");
	Check(svMerged.find("ConsoleBlock") == std::string::npos, "false [$DURANGO] block skipped");
	Check(svMerged.find("\"english_override\"") != std::string::npos
		&& svMerged.find("\"french_override\"") != std::string::npos,
		"duplicate sibling keys updated by occurrence");
}

void KvMerge_RunTests()
{
	TestTargets();
	TestPlaylistMerge();
	TestSetFileAndDirectives();
	TestEscapesAndEmptyBase();
	TestConditionalsAndRawPaths();
	TestMalformed();
}
