//=============================================================================//
//
// Purpose: The JSON body of a script error report in each wire schema, and
//          the choice of schema from a service's 'GET /health' answer.
//
//=============================================================================//
#include "core/stdafx.h"
#include "networksystem/scripterror_report.h"

#include <nlohmann/json.hpp>

// Characters cut from the error message per step while the payload is too big.
constexpr size_t SCRIPT_ERROR_ERROR_TRIM_STEP = 64;

//-----------------------------------------------------------------------------
static string ScriptError_Serialize(const nlohmann::json& payload)
{
	return payload.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

//-----------------------------------------------------------------------------
string ScriptError_BuildPayload(ScriptErrorReport_t& report, const int nSchema)
{
	nlohmann::json payload;
	payload["schema"] = nSchema;
	payload["vmContext"] = report.m_pszVmContext ? report.m_pszVmContext : "";
	payload["processMode"] = report.m_pszProcessMode ? report.m_pszProcessMode : "";
	payload["cascade"] = report.m_bCascade;
	payload["error"] = report.m_svError;
	payload["frames"] = nlohmann::json::array();

	for (const ScriptErrorFrame_t& frame : report.m_Frames)
	{
		nlohmann::json entry = {
			{ "function", frame.m_svFunction },
			{ "source", frame.m_svSource },
			{ "line", frame.m_nLine }
		};

		if (nSchema >= SCRIPT_ERROR_SCHEMA_MODDED)
			entry["modded"] = frame.m_bModded;

		payload["frames"].push_back(std::move(entry));
	}

	if (nSchema >= SCRIPT_ERROR_SCHEMA_MODDED)
	{
		payload["modded"] = nlohmann::json::array();

		for (const std::string_view svReason : ScriptModding::ReasonNames(report.m_nModdedReasons))
			payload["modded"].push_back(string(svReason));
	}

	string svSerialized = ScriptError_Serialize(payload);

	while (svSerialized.size() > SCRIPT_ERROR_MAX_PAYLOAD_LEN && !payload["frames"].empty())
	{
		payload["frames"].erase(payload["frames"].end() - 1);
		svSerialized = ScriptError_Serialize(payload);
	}

	while (svSerialized.size() > SCRIPT_ERROR_MAX_PAYLOAD_LEN && report.m_svError.size() > SCRIPT_ERROR_ERROR_TRIM_STEP)
	{
		report.m_svError.resize(report.m_svError.size() - SCRIPT_ERROR_ERROR_TRIM_STEP);
		payload["error"] = report.m_svError;
		svSerialized = ScriptError_Serialize(payload);
	}

	return svSerialized.size() <= SCRIPT_ERROR_MAX_PAYLOAD_LEN ? svSerialized : string();
}

//-----------------------------------------------------------------------------
int ScriptError_SelectSchema(const std::string_view svHealthResponse)
{
	const nlohmann::json health = nlohmann::json::parse(svHealthResponse, nullptr, false);

	if (health.is_discarded() || !health.is_object())
		return SCRIPT_ERROR_SCHEMA_LEGACY;

	const auto status = health.find("status");
	const auto schemas = health.find("schemas");

	if (status == health.end() || !status->is_string() || *status != "ok"
		|| schemas == health.end() || !schemas->is_array())
	{
		return SCRIPT_ERROR_SCHEMA_LEGACY;
	}

	for (const nlohmann::json& schema : *schemas)
	{
		if (schema.is_number_integer() && schema.get<int>() == SCRIPT_ERROR_SCHEMA_MODDED)
			return SCRIPT_ERROR_SCHEMA_MODDED;
	}

	return SCRIPT_ERROR_SCHEMA_LEGACY;
}
