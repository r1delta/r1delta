//=============================================================================//
//
// Purpose: Engine-free tests of the script error report: frame and module
//          classification, the content manifest, the report body of schema 1
//          and 2 and the schema choice. Exits nonzero when a check fails.
//
//=============================================================================//
#include "core/stdafx.h"
#include "networksystem/scripterror_report.h"

#include <cstdio>
#include <nlohmann/json.hpp>

using namespace ScriptModding;

namespace
{
int g_failures = 0;

void Check(bool condition, const char* what)
{
	if (!condition)
	{
		std::printf("FAIL: %s\n", what);
		++g_failures;
	}
}

const std::string HASH_A(64, 'a');
const std::string HASH_B(64, 'b');
const std::string HASH_C(64, 'c');

std::string ManifestText()
{
	return std::string(MANIFEST_HEADER) + "\n"
		"S " + HASH_A + " scripts/vscripts/client/cl_player.nut\n"
		"S " + HASH_B + " resource/ui/hud.res\n"
		"N " + HASH_A + " bin_delta/r1delta.dll\n"
		"N " + HASH_B + " bin_tfo/engine.dll\n";
}

Manifest_t ParsedManifest()
{
	Manifest_t manifest;
	std::string error;
	Check(ParseManifest(ManifestText(), manifest, &error), "manifest parses");
	return manifest;
}

void TestManifest()
{
	const Manifest_t manifest = ParsedManifest();
	Check(manifest.m_Content.size() == 2 && manifest.m_Modules.size() == 2, "manifest entry counts");

	Manifest_t untouched;
	untouched.m_Content["keep"] = "x";
	std::string error;

	Check(!ParseManifest("r1delta-content-manifest 2\n", untouched, &error), "other header is rejected");
	Check(!ParseManifest(std::string(MANIFEST_HEADER) + "\nS " + HASH_A + " Scripts/vscripts/a.nut\n", untouched, &error), "upper case path is rejected");
	Check(!ParseManifest(std::string(MANIFEST_HEADER) + "\nS " + HASH_A + " scripts/vscripts/../a.nut\n", untouched, &error), "parent path is rejected");
	Check(!ParseManifest(std::string(MANIFEST_HEADER) + "\nS " + HASH_A + " maps/a.bsp\n", untouched, &error), "untracked content is rejected");
	Check(!ParseManifest(std::string(MANIFEST_HEADER) + "\nN " + HASH_A + " bin/tier0.dll\n", untouched, &error), "module outside bin_delta and bin_tfo is rejected");
	Check(!ParseManifest(std::string(MANIFEST_HEADER) + "\nN " + HASH_A + " bin_delta/a.dll\nN " + HASH_B + " bin_delta/a.dll\n", untouched, &error), "duplicate path is rejected");
	Check(!ParseManifest(std::string(MANIFEST_HEADER) + "\nN " + HASH_A + " bin_delta/a.dll\n", untouched, &error), "manifest without content is rejected");
	Check(untouched.m_Content.size() == 1 && untouched.m_Content.count("keep") == 1, "a rejected manifest leaves the old one");

	Check(ParseManifest("\xEF\xBB\xBFr1delta-content-manifest 1\n", untouched, &error) == false, "byte order mark is rejected");
}

void TestPaths()
{
	Check(NormalizePath(".\\Scripts\\VScripts/A.nut") == "scripts/vscripts/a.nut", "path normalization");
	Check(FrameContentPath("client/cl_player.nut") == "scripts/vscripts/client/cl_player.nut", "frame path");
	Check(FrameContentPath("console").empty(), "console is no file");
	Check(FrameContentPath("../x.nut").empty(), "parent frame path is no file");
	Check(FrameContentPath("C:/x.nut").empty(), "drive frame path is no file");
	Check(IsTrackedContentPath("resource/ui/a.menu") && !IsTrackedContentPath("resource/ui/a.txt"), "tracked resources");
	Check(IsTrackedModulePath("bin_tfo/client.dll") && !IsTrackedModulePath("bin_tfo/client.pdb"), "tracked modules");
}

void TestFrames()
{
	const Manifest_t manifest = ParsedManifest();
	const std::string path = "scripts/vscripts/client/cl_player.nut";

	FrameFacts_t facts;
	facts.m_pfnAddonProvides = [](const std::string&) { return false; };
	std::string hash = HASH_A;
	facts.m_pfnHashCoreFile = [&hash](const std::string&, std::string& out) { out = hash; return true; };

	FrameVerdict_t verdict = ClassifyFrame(manifest, "client/cl_player.nut", facts);
	Check(!verdict.m_bModded && verdict.m_nReasons == 0, "stock frame");

	hash = HASH_C;
	verdict = ClassifyFrame(manifest, "client/cl_player.nut", facts);
	Check(verdict.m_bModded && verdict.m_nReasons == REASON_CORE, "edited stock file is core");

	verdict = ClassifyFrame(manifest, "client/cl_added.nut", facts);
	Check(verdict.m_bModded && verdict.m_nReasons == REASON_CORE, "file absent from the manifest is core");

	facts.m_pfnAddonProvides = [&path](const std::string& relative) { return relative == path; };
	hash = HASH_A;
	verdict = ClassifyFrame(manifest, "client/cl_player.nut", facts);
	Check(verdict.m_bModded && verdict.m_nReasons == REASON_ADDONS, "addon file is addons");

	verdict = ClassifyFrame(manifest, "console", facts);
	Check(!verdict.m_bModded && verdict.m_nReasons == 0, "console frame is never modded");

	Check(ReasonText(REASON_ADDONS | REASON_NATIVE) == "addons,native" && ReasonText(0) == "none", "reason text");
}

void TestModules()
{
	const Manifest_t manifest = ParsedManifest();

	ModuleContext_t context;
	context.m_svSystemRoot = "c:/windows";
	context.m_svGameRoot = "c:/games/r1d";
	context.m_svModRoot = "c:/games/r1d/r1delta";
	context.m_pManifest = &manifest;

	const auto Kind = [&](const char* name, const char* path) {
		return ClassifyModule({ name, path }, context);
	};

	Check(Kind("kernel32.dll", "C:\\Windows\\System32\\kernel32.dll") == ModuleKind_t::SYSTEM, "system module");
	Check(Kind("r1delta.dll", "C:\\Games\\R1D\\r1delta\\bin_delta\\r1delta.dll") == ModuleKind_t::SHIPPED, "shipped module without hash");
	Check(Kind("pilotbots.dll", "C:\\Games\\R1D\\r1delta\\bin_delta\\pilotbots.dll") == ModuleKind_t::FOREIGN_GAME, "foreign module in the mod tree");
	Check(Kind("pilotbots.dll", "C:\\Games\\R1D\\pilotbots.dll") == ModuleKind_t::FOREIGN_GAME, "foreign module in the game tree");
	Check(Kind("hook.dll", "D:\\overlay\\hook.dll") == ModuleKind_t::FOREIGN_OTHER, "foreign module elsewhere");
	Check(Kind("engine.dll", "D:\\tfo\\bin\\engine.dll") == ModuleKind_t::RETAIL, "game module outside the mod tree is retail by name");
	Check(!IsNativeModdingKind(ModuleKind_t::FOREIGN_OTHER) && IsNativeModdingKind(ModuleKind_t::FOREIGN_GAME), "native kinds");

	context.m_pfnHashFile = [](const std::string&, std::string& out) { out = HASH_C; return true; };
	Check(Kind("r1delta.dll", "C:\\Games\\R1D\\r1delta\\bin_delta\\r1delta.dll") == ModuleKind_t::MODIFIED, "changed shipped module");

	context.m_pfnHashFile = [](const std::string&, std::string& out) { out = HASH_A; return true; };
	Check(Kind("r1delta.dll", "C:\\Games\\R1D\\r1delta\\bin_delta\\r1delta.dll") == ModuleKind_t::SHIPPED, "unchanged shipped module");

	context.m_pManifest = nullptr;
	Check(Kind("pilotbots.dll", "C:\\Games\\R1D\\r1delta\\bin_delta\\pilotbots.dll") == ModuleKind_t::UNVERIFIABLE, "no manifest, no verdict");
}

ScriptErrorReport_t MakeReport()
{
	ScriptErrorReport_t report;
	report.m_pszVmContext = "CLIENT";
	report.m_pszProcessMode = "CLIENT";
	report.m_svError = "the index 'x' does not exist";
	report.m_Frames.push_back({ "Foo", "client/cl_player.nut", 12, true });
	report.m_Frames.push_back({ "Bar", "client/cl_other.nut", 3, false });
	report.m_nModdedReasons = REASON_ADDONS | REASON_CORE;
	return report;
}

void TestPayload()
{
	ScriptErrorReport_t report = MakeReport();

	const nlohmann::json legacy = nlohmann::json::parse(ScriptError_BuildPayload(report, SCRIPT_ERROR_SCHEMA_LEGACY));
	Check(legacy["schema"] == 1 && !legacy.contains("modded") && !legacy["frames"][0].contains("modded"), "schema 1 carries no classification");
	Check(legacy["frames"][0]["function"] == "Foo" && legacy["frames"][0]["line"] == 12, "schema 1 frame");

	// Schema 1 stays byte for byte what every deployed service parses.
	Check(ScriptError_BuildPayload(report, SCRIPT_ERROR_SCHEMA_LEGACY)
		== "{\"cascade\":false,\"error\":\"the index 'x' does not exist\",\"frames\":[{\"function\":\"Foo\",\"line\":12,\"source\":\"client/cl_player.nut\"},"
		"{\"function\":\"Bar\",\"line\":3,\"source\":\"client/cl_other.nut\"}],\"processMode\":\"CLIENT\",\"schema\":1,\"vmContext\":\"CLIENT\"}", "schema 1 bytes");

	const nlohmann::json modded = nlohmann::json::parse(ScriptError_BuildPayload(report, SCRIPT_ERROR_SCHEMA_MODDED));
	Check(modded["schema"] == 2, "schema 2 number");
	Check(modded["modded"] == nlohmann::json::array({ "addons", "core" }), "schema 2 reasons");
	Check(modded["frames"][0]["modded"] == true && modded["frames"][1]["modded"] == false, "schema 2 frame flags");

	report.m_nModdedReasons = 0;
	Check(nlohmann::json::parse(ScriptError_BuildPayload(report, SCRIPT_ERROR_SCHEMA_MODDED))["modded"].empty(), "stock game lists no reason");

	// Size limit: frames go first, then the error is cut.
	ScriptErrorReport_t big = MakeReport();
	big.m_svError.assign(1024, 'e');
	for (int i = 0; i < 400; ++i)
		big.m_Frames.push_back({ std::string(100, 'f'), std::string(150, 's'), i, false });
	const std::string body = ScriptError_BuildPayload(big, SCRIPT_ERROR_SCHEMA_MODDED);
	Check(!body.empty() && body.size() <= SCRIPT_ERROR_MAX_PAYLOAD_LEN, "oversized report is shortened");
	Check(big.m_svError.size() == 1024, "the error stays when dropping frames is enough");
}

void TestSchemaSelection()
{
	Check(ScriptError_SelectSchema("{\"status\":\"ok\",\"schemas\":[1,2]}") == 2, "service with schema 2");
	Check(ScriptError_SelectSchema("{\"status\":\"ok\",\"schemas\":[1]}") == 1, "service with schema 1 only");
	Check(ScriptError_SelectSchema("{\"status\":\"ok\"}") == 1, "service that predates schemas");
	Check(ScriptError_SelectSchema("{\"status\":\"down\",\"schemas\":[1,2]}") == 1, "unhealthy service");
	Check(ScriptError_SelectSchema("not json") == 1, "unparsable answer");
	Check(ScriptError_SelectSchema("{\"status\":\"ok\",\"schemas\":[\"2\"]}") == 1, "schema as text");
}
}

int main()
{
	TestManifest();
	TestPaths();
	TestFrames();
	TestModules();
	TestPayload();
	TestSchemaSelection();
	std::printf("%s\n", g_failures == 0 ? "script error tests passed" : "script error tests FAILED");
	return g_failures == 0 ? 0 : 1;
}
