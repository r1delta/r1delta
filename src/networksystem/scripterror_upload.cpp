//=============================================================================//
//
// Purpose: Upload of anonymous script error reports.
//
// One HTTPS POST of a JSON report to '<service url>/v1/reports' through
// WinHTTP, with no proxy, authentication, cookies, redirects or keep-alive.
// The service answers {"code": "<public report code>", "isNew": bool}.
//
//=============================================================================//
#include "core/stdafx.h"
#include "vscript/languages/squirrel_re/include/sqvm.h"
#include "networksystem/scripterror_report.h"
#include "networksystem/scripterror_telemetry.h"

#include <algorithm>
#include <winhttp.h>
#include <nlohmann/json.hpp>

static const wchar_t SCRIPT_ERROR_USER_AGENT[] = L"R1Delta script error telemetry/1";
static const wchar_t SCRIPT_ERROR_REPORTS_PATH[] = L"/v1/reports";
static const wchar_t SCRIPT_ERROR_HEALTH_PATH[] = L"/health";
static const wchar_t SCRIPT_ERROR_REQUEST_HEADERS[] =
	L"Content-Type: application/json\r\nAccept: application/json\r\nCache-Control: no-store\r\n";

constexpr size_t SCRIPT_ERROR_MAX_RESPONSE_LEN = 4096;
constexpr size_t SCRIPT_ERROR_RESPONSE_CHUNK_LEN = 1024;
constexpr int SCRIPT_ERROR_MAX_RESPONSE_READS = 5;

constexpr int SCRIPT_ERROR_RESOLVE_TIMEOUT_MS = 1000;
constexpr int SCRIPT_ERROR_CONNECT_TIMEOUT_MS = 1500;
constexpr int SCRIPT_ERROR_SEND_TIMEOUT_MS = 1500;
constexpr int SCRIPT_ERROR_RECEIVE_TIMEOUT_MS = 1500;

// Report codes: 8 to SCRIPT_ERROR_MAX_CODE_LEN characters of Crockford base32.
constexpr size_t SCRIPT_ERROR_MIN_CODE_LEN = 8;
static constexpr std::string_view SCRIPT_ERROR_CODE_ALPHABET = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";

struct ScriptErrorEndpoint_t
{
	wstring m_svHost;
	wstring m_svPath;
	INTERNET_PORT m_nPort = INTERNET_DEFAULT_HTTPS_PORT;
};

//-----------------------------------------------------------------------------
// Purpose: owns a WinHTTP handle
//-----------------------------------------------------------------------------
class CInternetHandle
{
public:
	explicit CInternetHandle(const HINTERNET hHandle) : m_hHandle(hHandle) {}
	~CInternetHandle()
	{
		if (m_hHandle)
			WinHttpCloseHandle(m_hHandle);
	}

	CInternetHandle(const CInternetHandle&) = delete;
	CInternetHandle& operator=(const CInternetHandle&) = delete;

	HINTERNET Get() const { return m_hHandle; }
	explicit operator bool() const { return m_hHandle != nullptr; }

private:
	HINTERNET m_hHandle;
};

//-----------------------------------------------------------------------------
static wstring Utf8ToWide(const std::string_view svText)
{
	if (svText.empty() || svText.size() > SCRIPT_ERROR_MAX_SERVICE_URL_LEN)
		return {};

	const int nLen = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, svText.data(),
		static_cast<int>(svText.size()), nullptr, 0);

	if (nLen <= 0)
		return {};

	wstring svWide(static_cast<size_t>(nLen), L'\0');

	if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, svText.data(),
		static_cast<int>(svText.size()), svWide.data(), nLen) != nLen)
	{
		return {};
	}

	return svWide;
}

//-----------------------------------------------------------------------------
// Purpose: splits the service URL; only https without credentials is
//          accepted. '/v1/reports' is appended unless the path ends with it.
//-----------------------------------------------------------------------------
static bool ScriptError_ParseEndpoint(const std::string_view svServiceUrl, ScriptErrorEndpoint_t& endpoint)
{
	const wstring svUrl = Utf8ToWide(svServiceUrl);

	if (svUrl.empty())
		return false;

	URL_COMPONENTS components{};
	components.dwStructSize = sizeof(components);
	components.dwSchemeLength = static_cast<DWORD>(-1);
	components.dwHostNameLength = static_cast<DWORD>(-1);
	components.dwUserNameLength = static_cast<DWORD>(-1);
	components.dwPasswordLength = static_cast<DWORD>(-1);
	components.dwUrlPathLength = static_cast<DWORD>(-1);
	components.dwExtraInfoLength = static_cast<DWORD>(-1);

	if (!WinHttpCrackUrl(svUrl.c_str(), static_cast<DWORD>(svUrl.size()), 0, &components))
		return false;

	if (components.nScheme != INTERNET_SCHEME_HTTPS || !components.lpszHostName
		|| components.dwHostNameLength == 0 || components.dwUserNameLength != 0
		|| components.dwPasswordLength != 0)
	{
		return false;
	}

	endpoint.m_svHost.assign(components.lpszHostName, components.dwHostNameLength);
	endpoint.m_nPort = components.nPort ? components.nPort : INTERNET_DEFAULT_HTTPS_PORT;

	if (components.lpszUrlPath && components.dwUrlPathLength)
		endpoint.m_svPath.assign(components.lpszUrlPath, components.dwUrlPathLength);
	if (endpoint.m_svPath.empty())
		endpoint.m_svPath = L"/";

	while (endpoint.m_svPath.size() > 1 && endpoint.m_svPath.back() == L'/')
		endpoint.m_svPath.pop_back();

	const std::wstring_view svReportsPath = SCRIPT_ERROR_REPORTS_PATH;
	const std::wstring_view svPath = endpoint.m_svPath;

	if (svPath.size() < svReportsPath.size() || svPath.substr(svPath.size() - svReportsPath.size()) != svReportsPath)
	{
		if (endpoint.m_svPath == L"/")
			endpoint.m_svPath.clear();

		endpoint.m_svPath.append(svReportsPath);
	}

	return true;
}

//-----------------------------------------------------------------------------
static bool ScriptError_IsValidCode(const std::string_view svCode)
{
	if (svCode.size() < SCRIPT_ERROR_MIN_CODE_LEN || svCode.size() > SCRIPT_ERROR_MAX_CODE_LEN)
		return false;

	return std::all_of(svCode.begin(), svCode.end(), [](const char ch) {
		return SCRIPT_ERROR_CODE_ALPHABET.find(ch) != std::string_view::npos;
	});
}

//-----------------------------------------------------------------------------
// Purpose: one HTTPS round trip to the host of 'endpoint'
// Input  : *pwszVerb - "GET" or "POST"
//          &svPath - request path
//          svBody - request body; empty for none
// Output : true for a 200 answer; 'svResponse' holds its body
//-----------------------------------------------------------------------------
static bool ScriptError_SendRequest(const ScriptErrorEndpoint_t& endpoint, const wchar_t* const pwszVerb,
	const wstring& svPath, const std::string_view svBody, string& svResponse)
{
	if (svBody.size() > MAXDWORD)
		return false;

	const CInternetHandle session(WinHttpOpen(SCRIPT_ERROR_USER_AGENT,
		WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));

	if (!session)
		return false;

	if (!WinHttpSetTimeouts(session.Get(), SCRIPT_ERROR_RESOLVE_TIMEOUT_MS, SCRIPT_ERROR_CONNECT_TIMEOUT_MS,
		SCRIPT_ERROR_SEND_TIMEOUT_MS, SCRIPT_ERROR_RECEIVE_TIMEOUT_MS))
	{
		return false;
	}

	DWORD nConnectRetries = 0;

	if (!WinHttpSetOption(session.Get(), WINHTTP_OPTION_CONNECT_RETRIES, &nConnectRetries, sizeof(nConnectRetries)))
		return false;

	const CInternetHandle connection(WinHttpConnect(session.Get(), endpoint.m_svHost.c_str(), endpoint.m_nPort, 0));

	if (!connection)
		return false;

	const CInternetHandle request(WinHttpOpenRequest(connection.Get(), pwszVerb, svPath.c_str(),
		nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));

	if (!request)
		return false;

	DWORD nDisabledFeatures = WINHTTP_DISABLE_AUTHENTICATION | WINHTTP_DISABLE_COOKIES
		| WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_KEEP_ALIVE;

	if (!WinHttpSetOption(request.Get(), WINHTTP_OPTION_DISABLE_FEATURE, &nDisabledFeatures, sizeof(nDisabledFeatures)))
		return false;

	const DWORD nBodyLen = static_cast<DWORD>(svBody.size());

	if (!WinHttpSendRequest(request.Get(), SCRIPT_ERROR_REQUEST_HEADERS, static_cast<DWORD>(-1),
		svBody.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(svBody.data()), nBodyLen, nBodyLen, 0))
	{
		return false;
	}

	if (!WinHttpReceiveResponse(request.Get(), nullptr))
		return false;

	DWORD nStatusCode = 0;
	DWORD nStatusCodeSize = sizeof(nStatusCode);

	if (!WinHttpQueryHeaders(request.Get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
		WINHTTP_HEADER_NAME_BY_INDEX, &nStatusCode, &nStatusCodeSize, WINHTTP_NO_HEADER_INDEX)
		|| nStatusCode != HTTP_STATUS_OK)
	{
		return false;
	}

	svResponse.clear();
	char szChunk[SCRIPT_ERROR_RESPONSE_CHUNK_LEN];

	// The response is read in at most four chunks; a fifth read must find
	// the end of the body.
	for (int nRead = 0; nRead < SCRIPT_ERROR_MAX_RESPONSE_READS; ++nRead)
	{
		DWORD nBytesRead = 0;

		if (!WinHttpReadData(request.Get(), szChunk, static_cast<DWORD>(sizeof(szChunk)), &nBytesRead))
			return false;
		if (nBytesRead == 0)
			break;
		if (svResponse.size() + nBytesRead > SCRIPT_ERROR_MAX_RESPONSE_LEN)
			return false;

		svResponse.append(szChunk, nBytesRead);

		if (nRead == SCRIPT_ERROR_MAX_RESPONSE_READS - 1)
			return false;
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: asks the service which schemas it accepts. A service that predates
//          schema 2 answers {"status":"ok"} and stays on schema 1.
// Output : false when the service could not be reached, so the answer is not
//          cached
//-----------------------------------------------------------------------------
static bool ScriptError_ProbeSchema(const ScriptErrorEndpoint_t& endpoint, int& nSchema)
{
	const std::wstring_view svReportsPath = SCRIPT_ERROR_REPORTS_PATH;
	const wstring svHealthPath = endpoint.m_svPath.substr(0, endpoint.m_svPath.size() - svReportsPath.size()) + SCRIPT_ERROR_HEALTH_PATH;

	string svResponse;

	if (!ScriptError_SendRequest(endpoint, L"GET", svHealthPath, {}, svResponse))
		return false;

	nSchema = ScriptError_SelectSchema(svResponse);
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: the newest schema the service at 'svServiceUrl' accepts. Probed
//          once per URL and cached; an unreachable service is not cached and
//          gets schema 1 for this report. Worker thread only.
//-----------------------------------------------------------------------------
static int ScriptError_GetSchema(const string& svServiceUrl, const ScriptErrorEndpoint_t& endpoint)
{
	static string s_svProbedUrl;
	static int s_nProbedSchema = SCRIPT_ERROR_SCHEMA_LEGACY;

	if (!s_svProbedUrl.empty() && s_svProbedUrl == svServiceUrl)
		return s_nProbedSchema;

	int nSchema = SCRIPT_ERROR_SCHEMA_LEGACY;

	if (!ScriptError_ProbeSchema(endpoint, nSchema))
		return SCRIPT_ERROR_SCHEMA_LEGACY;

	s_svProbedUrl = svServiceUrl;
	s_nProbedSchema = nSchema;

	return nSchema;
}

//-----------------------------------------------------------------------------
bool ScriptError_Upload(ScriptErrorReport_t& report, string& svCode, bool& bIsNew)
{
	ScriptErrorEndpoint_t endpoint;

	if (!ScriptError_ParseEndpoint(report.m_svServiceUrl, endpoint))
		return false;

	report.m_nSchema = ScriptError_GetSchema(report.m_svServiceUrl, endpoint);
	const string svPayload = ScriptError_BuildPayload(report, report.m_nSchema);

	if (svPayload.empty())
		return false;

	DevMsg(eDLL_T::ENGINE, "Script error report payload (schema %d): %s\n", report.m_nSchema, svPayload.c_str());

	string svResponse;

	if (!ScriptError_SendRequest(endpoint, L"POST", endpoint.m_svPath, svPayload, svResponse))
		return false;

	const nlohmann::json parsed = nlohmann::json::parse(svResponse, nullptr, false);

	if (parsed.is_discarded() || !parsed.is_object())
		return false;

	const auto codeIt = parsed.find("code");
	const auto isNewIt = parsed.find("isNew");

	if (codeIt == parsed.end() || !codeIt->is_string() || isNewIt == parsed.end() || !isNewIt->is_boolean())
		return false;

	const string& svParsedCode = codeIt->get_ref<const string&>();

	if (!ScriptError_IsValidCode(svParsedCode))
		return false;

	svCode = svParsedCode;
	bIsNew = isNewIt->get<bool>();

	return true;
}
