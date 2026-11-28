//=============================================================================//
//
// Purpose: HLSL to VCS v6 shader files for the Titanfall 2 look features
//          (docs/re/r2look.md, "Shader track").
//
// TFO's materialsystem_dx11.dll loads every shader from shaders\fxc\<name>.vcs
// (ShaderCombo_Load 0x703D0, chunk loader 0x700A0): a VCS v6 container of
// {combo id, size, DXBC} records in stored chunks. This file compiles HLSL
// with D3DCompile (the system's d3dcompiler_47.dll, bound at first use) and
// writes those files. No engine dependency.
//
// Origin: R1Delta engine/r2port/shaders/r2_shader_compiler.cpp. Ficool2's
// sdk_screenspace_shaders documented the register convention (t0..t3/s0..s3,
// c0..c3) screenspace_general follows; no code of it is used.
//
//=============================================================================//
#ifndef MATERIALSYSTEM_R2LOOK_SHADERCOMPILER_H
#define MATERIALSYSTEM_R2LOOK_SHADERCOMPILER_H

#include "tier0/platform.h"
#include <string>
#include <string_view>
#include <vector>

struct R2LookShaderMacro
{
	std::string svName;
	std::string svValue;
};

// Resolves #include "<name>" for the compiler. Returns false when the name is unknown.
typedef bool (*R2LookIncludeResolver_t)(const void* pContext, std::string_view svName, std::string& svText);

struct R2LookCompileRequest
{
	std::string svSourceName;          // used in diagnostics
	std::string_view svSource;
	const char* pszEntry = nullptr;    // "PSMain" / "VSMain" / "CSMain"
	const char* pszProfile = nullptr;  // "ps_4_0" / "ps_5_0" / "vs_4_0" / "cs_5_0"
	std::vector<R2LookShaderMacro> macros;
	R2LookIncludeResolver_t pfnIncludes = nullptr;
	const void* pIncludeContext = nullptr; // Immutable owner retained for the complete compile, including combo jobs.
};

struct R2LookCompileResult
{
	bool bOk = false;
	std::vector<uint8> dxbc;
	std::string svMessages;            // compiler errors and warnings (never empty when !bOk)
};

// D3DCompile with D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3.
// Thread safe. Fails (bOk false, svMessages set) when d3dcompiler_47.dll is missing.
R2LookCompileResult R2Look_CompileHlsl(const R2LookCompileRequest& request);

// D3DReflect from the same compiler DLL (nullptr when it is missing).
typedef HRESULT (WINAPI* R2LookReflect_t)(LPCVOID pSrcData, SIZE_T nSrcDataSize, REFIID riid, void** ppReflector);

// Wraps one DXBC blob per static combo into a VCS v6 file. combos[i] is the code
// of static combo id i (combo 0 must exist), one dynamic record each.
std::vector<uint8> R2Look_BuildVcs(const std::vector<std::vector<uint8>>& combos, const bool bVertexShader);

// Wraps the dynamic variants of one or more static combos (ids 0..n-1) of a
// pixel shader into a VCS v6 file: per static combo one or more stored chunks
// with one {dynamic id, size, DXBC} record per variant (ids 0..m-1). A
// requested combo id is static index * dynamic count.
std::vector<uint8> R2Look_BuildPixelVcsDynamic(const std::vector<std::vector<std::vector<uint8>>>& staticCombos);

// Structural check of a file written by the two builders. Empty when valid.
std::string R2Look_ValidateVcs(const std::vector<uint8>& vcs, const size_t nExpectedCombos, const size_t nExpectedRecords = 1);

// Every pixel shader input is produced by the vertex shader (same semantic and
// index, mask subset). Empty when the pair links.
std::string R2Look_CheckVertexPixelLinkage(const std::vector<uint8>& vertexDxbc, const std::vector<uint8>& pixelDxbc);

struct R2LookBuiltShader
{
	bool bHasPixel = false;
	size_t nPixelStatics = 1;              // static combos in the pixel file
	size_t nPixelRecords = 1;              // dynamic records in each static combo of the pixel file
	bool bHasVertex = false;
	std::vector<uint8> pixelVcs;         // <name>_ps40.vcs
	std::vector<uint8> vertexVcs;        // <name>_vs40.vcs: static combo 0 (R2_XFORM=1, R2_VCOLOR=0)
	std::vector<uint8> vertexColorVcs;   // <name>_vcol_vs40.vcs: the same with R2_VCOLOR=1
	std::string svError;                   // empty on success, compiler text otherwise
};

// Compiles `svSource` (PSMain and, when present, VSMain or the R2_STANDARD_VS
// macro) and wraps the result as VCS files. A pixel-only source with the line
// `// R2_PS_DYNAMIC <dynamic count> <static count> [VLG]` is built as ps_5_0
// with one record per dynamic combo (lightmappedgeneric / vertexlit layouts).
R2LookBuiltShader R2Look_BuildShader(std::string_view svName, std::string_view svSource,
	R2LookIncludeResolver_t pfnIncludes, const void* pIncludeContext = nullptr);

// FNV-1a 64.
uint64 R2Look_HashBytes(std::string_view svData, const uint64 nSeed = 14695981039346656037ull);

#endif // MATERIALSYSTEM_R2LOOK_SHADERCOMPILER_H
