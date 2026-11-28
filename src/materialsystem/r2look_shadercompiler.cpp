//=============================================================================//
//
// Purpose: HLSL to VCS v6 shader files for the Titanfall 2 look features.
//
// VCS v6 as read by TFO materialsystem_dx11.dll (docs/re/r2look.md):
//  - header, 28 bytes: version 6, total combo count, dynamic combos per static
//    combo (ShaderCombo_Load 0x703D0 divides a requested combo id by it), two
//    zero words, static entry count including the end sentinel, checksum (not
//    read);
//  - static table: {static id, file offset} per static combo, then
//    {0xFFFFFFFF, file size}, then the dynamic alias count (0);
//  - per static combo: stored chunks (tag 0x80000000 | payload size) of
//    {dynamic id, size, DXBC} records, closed by 0xFFFFFFFF. The chunk loader
//    (0x700A0) copies a chunk into a fixed 0x60000 byte buffer, so payloads stay
//    at or below 0x50000 bytes.
//
//=============================================================================//
#include "core/stdafx.h"
#include "materialsystem/r2look_shadercompiler.h"

#include <d3d11shader.h>
#include <d3dcompiler.h>

#include <deque>
#include <future>

constexpr uint32 VCS_VERSION = 6;
constexpr uint32 VCS_STORED_CHUNK = 0x80000000u;
constexpr uint32 VCS_CHUNK_KIND_MASK = 0xC0000000u;
constexpr uint32 VCS_CHUNK_SIZE_MASK = 0x3FFFFFFFu;
constexpr uint32 VCS_CHUNK_END = 0xFFFFFFFFu;
constexpr uint32 VCS_HEADER_BYTES = 28;
constexpr uint32 VCS_LOADER_BUFFER_BYTES = 0x60000;  // operator new(0x60000) in the chunk loader 0x700A0
constexpr uint32 VCS_MAX_CHUNK_PAYLOAD = 0x50000;
constexpr uint32 VCS_VS_HEADER_WORD = 4;             // stock vertex shader files carry 4 in header word 1
constexpr uint32 DXBC_MIN_BYTES = 32;

constexpr int MAX_DYNAMIC_COMBOS = 64;
constexpr int MAX_STATIC_COMBOS = 8;
constexpr int VLG_DYNAMIC_COMBOS = 24;

//-----------------------------------------------------------------------------
// Purpose: the system's d3dcompiler_47.dll, bound at first use so the SDK does
//          not import it
//-----------------------------------------------------------------------------
static HMODULE R2Look_GetCompilerModule()
{
	static const HMODULE s_hCompiler = []() -> HMODULE
	{
		const HMODULE hModule = LoadLibraryExW(D3DCOMPILER_DLL_W, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
		if (!hModule)
			Warning(eDLL_T::MS, "R2 shaders: %s is not available (error %lu)\n", D3DCOMPILER_DLL_A, GetLastError());
		return hModule; // Kept loaded for the process lifetime.
	}();
	return s_hCompiler;
}

static pD3DCompile R2Look_GetCompile()
{
	static const pD3DCompile s_pfnCompile = []() -> pD3DCompile
	{
		const HMODULE hModule = R2Look_GetCompilerModule();
		return hModule ? reinterpret_cast<pD3DCompile>(GetProcAddress(hModule, "D3DCompile")) : nullptr;
	}();
	return s_pfnCompile;
}

R2LookReflect_t R2Look_GetReflect(void)
{
	static const R2LookReflect_t s_pfnReflect = []() -> R2LookReflect_t
	{
		const HMODULE hModule = R2Look_GetCompilerModule();
		return hModule ? reinterpret_cast<R2LookReflect_t>(GetProcAddress(hModule, "D3DReflect")) : nullptr;
	}();
	return s_pfnReflect;
}

//-----------------------------------------------------------------------------
// Purpose: #include handler over the caller's resolver
//-----------------------------------------------------------------------------
class CR2LookIncludeHandler final : public ID3DInclude
{
public:
	CR2LookIncludeHandler(const R2LookIncludeResolver_t pfnResolver, const void* const pContext)
		: m_pfnResolver(pfnResolver), m_pContext(pContext) {}

	HRESULT STDMETHODCALLTYPE Open(D3D_INCLUDE_TYPE, LPCSTR pszFileName, LPCVOID, LPCVOID* ppData, UINT* pBytes) override
	{
		std::string svText;
		if (!m_pfnResolver || !m_pfnResolver(m_pContext, pszFileName, svText))
			return E_FAIL;

		m_storage.push_back(std::move(svText));
		*ppData = m_storage.back().data();
		*pBytes = static_cast<UINT>(m_storage.back().size());
		return S_OK;
	}

	HRESULT STDMETHODCALLTYPE Close(LPCVOID) override { return S_OK; }

private:
	R2LookIncludeResolver_t m_pfnResolver;
	const void* m_pContext;
	std::deque<std::string> m_storage; // Stable addresses: the compiler reads earlier includes later.
};

static void R2Look_Put32(std::vector<uint8>& out, const uint32 nValue)
{
	const uint8* const pBytes = reinterpret_cast<const uint8*>(&nValue);
	out.insert(out.end(), pBytes, pBytes + sizeof(nValue));
}

static uint32 R2Look_Get32(const std::vector<uint8>& data, const size_t nOffset)
{
	uint32 nValue = 0;
	memcpy(&nValue, data.data() + nOffset, sizeof(nValue));
	return nValue;
}

uint64 R2Look_HashBytes(std::string_view svData, const uint64 nSeed)
{
	uint64 nHash = nSeed;
	for (const unsigned char c : svData)
	{
		nHash ^= c;
		nHash *= 1099511628211ull;
	}
	return nHash;
}

//-----------------------------------------------------------------------------
// Purpose: D3DCompile one entry point
//-----------------------------------------------------------------------------
R2LookCompileResult R2Look_CompileHlsl(const R2LookCompileRequest& request)
{
	R2LookCompileResult result;
	const pD3DCompile pfnCompile = R2Look_GetCompile();
	if (!pfnCompile)
	{
		result.svMessages = "d3dcompiler_47.dll (D3DCompile) is not available";
		return result;
	}

	std::vector<D3D_SHADER_MACRO> macros;
	macros.reserve(request.macros.size() + 1);
	for (const R2LookShaderMacro& macro : request.macros)
		macros.push_back({ macro.svName.c_str(), macro.svValue.c_str() });
	macros.push_back({ nullptr, nullptr });

	CR2LookIncludeHandler includeHandler(request.pfnIncludes, request.pIncludeContext);
	ID3DBlob* pCode = nullptr;
	ID3DBlob* pErrors = nullptr;
	const HRESULT hr = pfnCompile(request.svSource.data(), request.svSource.size(), request.svSourceName.c_str(),
		macros.data(), request.pfnIncludes ? &includeHandler : nullptr, request.pszEntry, request.pszProfile,
		D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &pCode, &pErrors);

	if (pErrors)
	{
		if (pErrors->GetBufferSize() > 0)
		{
			result.svMessages.assign(static_cast<const char*>(pErrors->GetBufferPointer()), pErrors->GetBufferSize());
			while (!result.svMessages.empty() && (result.svMessages.back() == '\0' || result.svMessages.back() == '\n'))
				result.svMessages.pop_back();
		}
		pErrors->Release();
	}

	if (FAILED(hr) || !pCode)
	{
		if (result.svMessages.empty())
		{
			char szText[64];
			snprintf(szText, sizeof(szText), "D3DCompile failed hr=0x%08lX", static_cast<unsigned long>(hr));
			result.svMessages = szText;
		}
		if (pCode)
			pCode->Release();
		return result;
	}

	const uint8* const pBytes = static_cast<const uint8*>(pCode->GetBufferPointer());
	result.dxbc.assign(pBytes, pBytes + pCode->GetBufferSize());
	pCode->Release();
	result.bOk = true;
	return result;
}

//-----------------------------------------------------------------------------
// Purpose: one record per static combo
//-----------------------------------------------------------------------------
std::vector<uint8> R2Look_BuildVcs(const std::vector<std::vector<uint8>>& combos, const bool bVertexShader)
{
	const uint32 nCount = static_cast<uint32>(combos.size());
	std::vector<uint8> out;
	if (nCount == 0)
		return out;

	R2Look_Put32(out, VCS_VERSION);
	R2Look_Put32(out, bVertexShader ? VCS_VS_HEADER_WORD : 1u);
	R2Look_Put32(out, 1);
	R2Look_Put32(out, 0);
	R2Look_Put32(out, 0);
	R2Look_Put32(out, nCount + 1);
	R2Look_Put32(out, 0);

	const uint32 nTableEnd = VCS_HEADER_BYTES + (nCount + 1) * 8u + 4u;
	uint32 nOffset = nTableEnd;
	std::vector<uint32> offsets;
	for (const std::vector<uint8>& dxbc : combos)
	{
		offsets.push_back(nOffset);
		nOffset += 4u + 8u + static_cast<uint32>(dxbc.size()) + 4u; // tag + {id, size} + code + terminator
	}
	for (uint32 i = 0; i < nCount; ++i)
	{
		R2Look_Put32(out, i);
		R2Look_Put32(out, offsets[i]);
	}
	R2Look_Put32(out, VCS_CHUNK_END);
	R2Look_Put32(out, nOffset);
	R2Look_Put32(out, 0); // dynamic alias count

	for (const std::vector<uint8>& dxbc : combos)
	{
		R2Look_Put32(out, VCS_STORED_CHUNK | static_cast<uint32>(8 + dxbc.size()));
		R2Look_Put32(out, 0);
		R2Look_Put32(out, static_cast<uint32>(dxbc.size()));
		out.insert(out.end(), dxbc.begin(), dxbc.end());
		R2Look_Put32(out, VCS_CHUNK_END);
	}
	return out;
}

//-----------------------------------------------------------------------------
// Purpose: several dynamic records per static combo, split into chunks the
//          loader's buffer holds (records never split)
//-----------------------------------------------------------------------------
std::vector<uint8> R2Look_BuildPixelVcsDynamic(const std::vector<std::vector<std::vector<uint8>>>& staticCombos)
{
	const uint32 nStatics = static_cast<uint32>(staticCombos.size());
	std::vector<uint8> out;
	if (nStatics == 0 || staticCombos.front().empty())
		return out;

	const uint32 nDynamic = static_cast<uint32>(staticCombos.front().size());
	R2Look_Put32(out, VCS_VERSION);
	R2Look_Put32(out, nDynamic * nStatics);
	R2Look_Put32(out, nDynamic);
	R2Look_Put32(out, 0);
	R2Look_Put32(out, 0);
	R2Look_Put32(out, nStatics + 1);
	R2Look_Put32(out, 0);

	const uint32 nTableEnd = VCS_HEADER_BYTES + (nStatics + 1) * 8u + 4u;
	std::vector<std::vector<std::vector<uint32>>> groups; // per static: record indices per chunk
	uint32 nOffset = nTableEnd;
	std::vector<uint32> offsets;
	for (const std::vector<std::vector<uint8>>& records : staticCombos)
	{
		std::vector<std::vector<uint32>> chunks(1);
		uint32 nChunkBytes = 0;
		uint32 nTotal = 0;
		for (uint32 r = 0; r < records.size(); ++r)
		{
			const uint32 nBytes = 8u + static_cast<uint32>(records[r].size());
			if (nChunkBytes != 0 && nChunkBytes + nBytes > VCS_MAX_CHUNK_PAYLOAD)
			{
				chunks.emplace_back();
				nChunkBytes = 0;
			}
			chunks.back().push_back(r);
			nChunkBytes += nBytes;
			nTotal += nBytes;
		}
		nTotal += 4u * static_cast<uint32>(chunks.size()) + 4u; // one tag per chunk + terminator
		groups.push_back(std::move(chunks));
		offsets.push_back(nOffset);
		nOffset += nTotal;
	}
	for (uint32 i = 0; i < nStatics; ++i)
	{
		R2Look_Put32(out, i);
		R2Look_Put32(out, offsets[i]);
	}
	R2Look_Put32(out, VCS_CHUNK_END);
	R2Look_Put32(out, nOffset);
	R2Look_Put32(out, 0);

	for (uint32 i = 0; i < nStatics; ++i)
	{
		for (const std::vector<uint32>& chunk : groups[i])
		{
			uint32 nPayload = 0;
			for (const uint32 r : chunk)
				nPayload += 8u + static_cast<uint32>(staticCombos[i][r].size());
			R2Look_Put32(out, VCS_STORED_CHUNK | nPayload);
			for (const uint32 r : chunk)
			{
				R2Look_Put32(out, r);
				R2Look_Put32(out, static_cast<uint32>(staticCombos[i][r].size()));
				out.insert(out.end(), staticCombos[i][r].begin(), staticCombos[i][r].end());
			}
		}
		R2Look_Put32(out, VCS_CHUNK_END);
	}
	return out;
}

//-----------------------------------------------------------------------------
// Purpose: structural check of a built file
//-----------------------------------------------------------------------------
std::string R2Look_ValidateVcs(const std::vector<uint8>& vcs, const size_t nExpectedCombos, const size_t nExpectedRecords)
{
	if (vcs.size() < VCS_HEADER_BYTES + 8)
		return "too small";
	if (R2Look_Get32(vcs, 0) != VCS_VERSION)
		return "version is not 6";

	const uint32 nEntries = R2Look_Get32(vcs, 20);
	if (nEntries != nExpectedCombos + 1)
		return "static entry count mismatch";

	const size_t nTableEnd = VCS_HEADER_BYTES + static_cast<size_t>(nEntries) * 8 + 4;
	if (vcs.size() < nTableEnd)
		return "table truncated";
	if (R2Look_Get32(vcs, VCS_HEADER_BYTES + (nEntries - 1) * 8) != VCS_CHUNK_END)
		return "missing end sentinel";
	if (R2Look_Get32(vcs, VCS_HEADER_BYTES + (nEntries - 1) * 8 + 4) != vcs.size())
		return "sentinel size does not match file size";
	if (R2Look_Get32(vcs, VCS_HEADER_BYTES + nEntries * 8) != 0)
		return "dynamic combo count is not zero";

	for (uint32 i = 0; i < nEntries - 1; ++i)
	{
		if (R2Look_Get32(vcs, VCS_HEADER_BYTES + i * 8) != i)
			return "combo ids are not consecutive";

		const size_t nBegin = R2Look_Get32(vcs, VCS_HEADER_BYTES + i * 8 + 4);
		const size_t nEnd = R2Look_Get32(vcs, VCS_HEADER_BYTES + (i + 1) * 8 + 4);
		if (nBegin < nTableEnd || nEnd <= nBegin || nEnd > vcs.size() || nBegin + 4 > vcs.size())
			return "chunk bounds invalid";

		size_t nAt = nBegin;
		uint32 nRecords = 0;
		for (;;)
		{
			if (nAt + 4 > nEnd)
				return "chunk list runs past the static";

			const uint32 nTag = R2Look_Get32(vcs, nAt);
			if (nTag == VCS_CHUNK_END)
			{
				if (nAt + 4 != nEnd)
					return "chunk terminator is not at the end of the static";
				break;
			}
			if ((nTag & VCS_CHUNK_KIND_MASK) != VCS_STORED_CHUNK)
				return "chunk is not stored";

			const uint32 nPayload = nTag & VCS_CHUNK_SIZE_MASK;
			if (nPayload > VCS_LOADER_BUFFER_BYTES)
				return "chunk payload exceeds the loader buffer";
			if (nAt + 4 + nPayload + 4 > nEnd)
				return "chunk payload size does not fill the chunk";

			uint32 nCursor = 0;
			while (nCursor < nPayload)
			{
				if (nPayload - nCursor < 8)
					return "partial record header";
				const uint32 nId = R2Look_Get32(vcs, nAt + 4 + nCursor);
				const uint32 nRecordSize = R2Look_Get32(vcs, nAt + 4 + nCursor + 4);
				if (nId != nRecords || nRecordSize < DXBC_MIN_BYTES || nCursor + 8u + nRecordSize > nPayload)
					return "record size mismatch";
				if (memcmp(vcs.data() + nAt + 4 + nCursor + 8, "DXBC", 4) != 0)
					return "record is not DXBC";
				nCursor += 8u + nRecordSize;
				++nRecords;
			}
			nAt += 4 + nPayload;
		}
		if (nRecords != nExpectedRecords)
			return "dynamic record count mismatch";
	}
	return {};
}

struct R2LookSignatureParam
{
	std::string svSemantic;
	UINT nIndex;
	BYTE nMask;
};

static bool R2Look_ReadSignature(const std::vector<uint8>& dxbc, const bool bInputs, std::vector<R2LookSignatureParam>& params, std::string& svError)
{
	const R2LookReflect_t pfnReflect = R2Look_GetReflect();
	if (!pfnReflect)
	{
		svError = "D3DReflect is not available";
		return false;
	}

	ID3D11ShaderReflection* pReflection = nullptr;
	if (FAILED(pfnReflect(dxbc.data(), dxbc.size(), __uuidof(ID3D11ShaderReflection), reinterpret_cast<void**>(&pReflection))) || !pReflection)
	{
		svError = "D3DReflect failed";
		return false;
	}

	D3D11_SHADER_DESC desc{};
	pReflection->GetDesc(&desc);
	const UINT nCount = bInputs ? desc.InputParameters : desc.OutputParameters;
	bool bOk = true;
	for (UINT i = 0; i < nCount; ++i)
	{
		D3D11_SIGNATURE_PARAMETER_DESC param{};
		const HRESULT hr = bInputs ? pReflection->GetInputParameterDesc(i, &param) : pReflection->GetOutputParameterDesc(i, &param);
		if (FAILED(hr))
		{
			svError = "signature read failed";
			bOk = false;
			break;
		}
		params.push_back({ param.SemanticName ? param.SemanticName : "", param.SemanticIndex, param.Mask });
	}
	pReflection->Release();
	return bOk;
}

std::string R2Look_CheckVertexPixelLinkage(const std::vector<uint8>& vertexDxbc, const std::vector<uint8>& pixelDxbc)
{
	std::vector<R2LookSignatureParam> vsOut;
	std::vector<R2LookSignatureParam> psIn;
	std::string svError;
	if (!R2Look_ReadSignature(vertexDxbc, false, vsOut, svError) || !R2Look_ReadSignature(pixelDxbc, true, psIn, svError))
		return svError;

	for (const R2LookSignatureParam& in : psIn)
	{
		if (_stricmp(in.svSemantic.c_str(), "SV_POSITION") == 0)
			continue;

		bool bMatched = false;
		for (const R2LookSignatureParam& out : vsOut)
		{
			if (_stricmp(out.svSemantic.c_str(), in.svSemantic.c_str()) == 0 && out.nIndex == in.nIndex)
			{
				bMatched = (in.nMask & ~out.nMask) == 0;
				break;
			}
		}
		if (!bMatched)
		{
			char szText[160];
			snprintf(szText, sizeof(szText), "pixel input %s%u is not produced by the vertex shader", in.svSemantic.c_str(), in.nIndex);
			return szText;
		}
	}
	return {};
}

// A pixel-only source that replaces a stock static combo with several dynamic
// combos marks itself with `// R2_PS_DYNAMIC <dynamic count> <static count> [VLG]`:
// one ps_5_0 record per dynamic index with the macros of that index. VLG layout:
// shadow + 3 * (unshadowedScale + 2 * (instanceBuffer + 2 * fog)); default
// (lightmappedgeneric): lights + 2 * (shadow + 3 * fog).
static constexpr std::string_view R2_PS_DYNAMIC_MARKER = "// R2_PS_DYNAMIC ";

static R2LookBuiltShader R2Look_BuildDynamicPixelShader(std::string_view svName, std::string_view svSource,
	const R2LookIncludeResolver_t pfnIncludes, const void* const pIncludeContext, const size_t nMarker)
{
	R2LookBuiltShader built;

	// Static combo s defines R2_STATIC = s. Only the marker line is parsed.
	const size_t nSpecStart = nMarker + R2_PS_DYNAMIC_MARKER.size();
	const std::string svSpec(svSource.substr(nSpecStart, svSource.find('\n', nSpecStart) - nSpecStart));
	int nCount = 0;
	int nStatics = 1;
	char szLayout[8] = {};
	sscanf_s(svSpec.c_str(), "%d %d %7s", &nCount, &nStatics, szLayout, static_cast<unsigned>(sizeof(szLayout)));
	const bool bVlg = strcmp(szLayout, "VLG") == 0;
	if (nCount < 1 || nCount > MAX_DYNAMIC_COMBOS || nStatics < 1 || nStatics > MAX_STATIC_COMBOS
		|| (szLayout[0] && !bVlg) || (bVlg && nCount != VLG_DYNAMIC_COMBOS))
	{
		built.svError = "bad R2_PS_DYNAMIC line";
		return built;
	}

	std::vector<std::vector<R2LookCompileResult>> results(static_cast<size_t>(nStatics));
	std::vector<std::future<void>> jobs;
	for (int nStatic = 0; nStatic < nStatics; ++nStatic)
	{
		results[static_cast<size_t>(nStatic)].resize(static_cast<size_t>(nCount));
		for (int nDynamic = 0; nDynamic < nCount; ++nDynamic)
		{
			jobs.push_back(std::async(std::launch::async, [&, nStatic, nDynamic]()
			{
				R2LookCompileRequest request;
				request.svSourceName = std::string(svName) + ".hlsl";
				request.svSource = svSource;
				request.pszEntry = "PSMain";
				request.pszProfile = "ps_5_0";
				request.pfnIncludes = pfnIncludes;
				request.pIncludeContext = pIncludeContext;
				request.macros.push_back({ "R2_STATIC", std::to_string(nStatic) });
				if (bVlg)
				{
					request.macros.push_back({ "R2_SHADOW", std::to_string(nDynamic % 3) });
					request.macros.push_back({ "R2_UNSH", std::to_string((nDynamic / 3) % 2) });
					request.macros.push_back({ "R2_INST", std::to_string((nDynamic / 6) % 2) });
					request.macros.push_back({ "R2_FOGB", std::to_string(nDynamic / 12) });
				}
				else
				{
					request.macros.push_back({ "R2_LIGHTS", std::to_string(nDynamic % 2) });
					request.macros.push_back({ "R2_SHADOW", std::to_string((nDynamic / 2) % 3) });
					request.macros.push_back({ "R2_FOGB", std::to_string((nDynamic / 2) / 3) });
				}
				results[static_cast<size_t>(nStatic)][static_cast<size_t>(nDynamic)] = R2Look_CompileHlsl(request);
			}));
		}
	}
	for (std::future<void>& job : jobs)
		job.get();

	std::vector<std::vector<std::vector<uint8>>> combos(static_cast<size_t>(nStatics));
	for (int nStatic = 0; nStatic < nStatics; ++nStatic)
	{
		for (int nDynamic = 0; nDynamic < nCount; ++nDynamic)
		{
			R2LookCompileResult& result = results[static_cast<size_t>(nStatic)][static_cast<size_t>(nDynamic)];
			if (!result.bOk)
			{
				built.svError = "pixel shader (static " + std::to_string(nStatic) + " dynamic " + std::to_string(nDynamic) + "): " + result.svMessages;
				return built;
			}
			combos[static_cast<size_t>(nStatic)].push_back(std::move(result.dxbc));
		}
	}
	built.pixelVcs = R2Look_BuildPixelVcsDynamic(combos);
	built.bHasPixel = true;
	built.nPixelStatics = combos.size();
	built.nPixelRecords = combos.front().size();
	return built;
}

R2LookBuiltShader R2Look_BuildShader(std::string_view svName, std::string_view svSource,
	R2LookIncludeResolver_t pfnIncludes, const void* const pIncludeContext)
{
	R2LookBuiltShader built;
	const bool bWantsPixel = svSource.find("PSMain") != std::string_view::npos;
	const bool bWantsVertex = svSource.find("VSMain") != std::string_view::npos || svSource.find("R2_STANDARD_VS") != std::string_view::npos;
	if (!bWantsPixel && !bWantsVertex)
	{
		built.svError = "source defines neither PSMain nor VSMain";
		return built;
	}

	const size_t nMarker = svSource.find(R2_PS_DYNAMIC_MARKER);
	if (nMarker != std::string_view::npos && bWantsPixel && !bWantsVertex)
		return R2Look_BuildDynamicPixelShader(svName, svSource, pfnIncludes, pIncludeContext, nMarker);

	std::vector<uint8> pixelDxbc;
	if (bWantsPixel)
	{
		R2LookCompileRequest request;
		request.svSourceName = std::string(svName) + ".hlsl";
		request.svSource = svSource;
		request.pszEntry = "PSMain";
		request.pszProfile = "ps_4_0";
		request.pfnIncludes = pfnIncludes;
		request.pIncludeContext = pIncludeContext;
		R2LookCompileResult result = R2Look_CompileHlsl(request);
		if (!result.bOk)
		{
			built.svError = "pixel shader: " + result.svMessages;
			return built;
		}
		pixelDxbc = std::move(result.dxbc);
		built.pixelVcs = R2Look_BuildVcs({ pixelDxbc }, false);
		built.bHasPixel = true;
	}

	if (bWantsVertex)
	{
		// screenspace_general asks a custom $vertexshader for static combo 0
		// (TFO slot 9 0x7DB10 zeroes the vertex combo when a name is given), so
		// a custom vertex shader always runs transformed: combo 0 = R2_XFORM.
		// '<name>_vcol' adds the COLOR0 input.
		for (int nVariant = 0; nVariant < 2; ++nVariant)
		{
			R2LookCompileRequest request;
			request.svSourceName = std::string(svName) + ".hlsl";
			request.svSource = svSource;
			request.pszEntry = "VSMain";
			request.pszProfile = "vs_4_0";
			request.pfnIncludes = pfnIncludes;
			request.pIncludeContext = pIncludeContext;
			request.macros.push_back({ "R2_VCOLOR", nVariant ? "1" : "0" });
			request.macros.push_back({ "R2_XFORM", "1" });
			R2LookCompileResult result = R2Look_CompileHlsl(request);
			const char* const pszWhat = nVariant ? "vertex shader (vertex colour)" : "vertex shader";
			if (!result.bOk)
			{
				built.svError = std::string(pszWhat) + ": " + result.svMessages;
				return built;
			}
			if (bWantsPixel)
			{
				const std::string svLink = R2Look_CheckVertexPixelLinkage(result.dxbc, pixelDxbc);
				if (!svLink.empty())
				{
					built.svError = std::string(pszWhat) + " does not link to the pixel shader: " + svLink;
					return built;
				}
			}
			(nVariant ? built.vertexColorVcs : built.vertexVcs) = R2Look_BuildVcs({ result.dxbc }, true);
		}
		built.bHasVertex = true;
	}
	return built;
}
