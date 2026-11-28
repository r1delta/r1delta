//=============================================================================//
// Purpose: Map-scoped shader packs: built-in R2/R5 pack for converted maps
//          (CModelLoader::IsConvertedMap) and optional external addon overrides.
//=============================================================================//
#ifndef MATERIALSYSTEM_SHADERPACKS_H
#define MATERIALSYSTEM_SHADERPACKS_H

#include "tier0/platform.h"
#include "materialsystem/r2look_shadercompiler.h"
#include <string>

struct ShaderPackSettings_t
{
	std::string svId, svTag, svWorldDefines, svModelDefines;
	bool bWorld = false;
	bool bModels = false;
	bool bPackedMaterials = false;
	bool bSso = false;
	bool bBicubic = false;
	float flDisplayCurve = 0.0f;
	float flSharpenAmount = 0.0f;
	float flSharpenDenoise = 0.5f;
	float flSharpenWidth = 1.0f;
};

// Active pack for the current level, or nullptr on menu / stock R1 maps without
// an explicit addon override. Converted R2/R5 maps select the built-in pack
// automatically unless overridden by an enabled addon or disabled.
// Published immutable snapshots live forever.
const ShaderPackSettings_t* ShaderPacks_GetActive();
// Predicts whether a map's selected pack requests packed world material carriers
// (used by async R2 map material prefetch without mutating active state).
bool ShaderPacks_ExpectsPackedMaterials(const char* map);
// Changes whenever native retained materials are rebuilt, including a fast
// shutdown/reload that reselects the same immutable pack.
uint64 ShaderPacks_GetMaterialGeneration();
bool ShaderPacks_HasRole(const char* role);
R2LookCompileResult ShaderPacks_Compile(const char* role, const R2LookCompileRequest& request);
bool ShaderPacks_EnsureVariant(const char* role, const char* variant, const char* macros, std::string& runtimePixelName);
// Requires a pixel program; the optional vertex output stays null for pixel-only sources.
bool ShaderPacks_GetShader(const char* role, const char** pixelName, const char** vertexName = nullptr);

// Resolves only names previously built by this process, including retained
// names belonging to inactive native material snapshots. No compilation or I/O.
bool ShaderPacks_ResolveFile(const char* relative, char* absolute, size_t size);
void ShaderPacks_GetPatchCapabilities(bool& sso, bool& bicubic);

// Called after the native material-system level-shutdown callbacks finish.
// Clears map selection and reloads retained materials through the native API.
void ShaderPacks_OnLevelShutdown();

#endif // MATERIALSYSTEM_SHADERPACKS_H
