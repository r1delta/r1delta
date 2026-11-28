//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $NoKeywords: $
//
//=============================================================================//

#ifndef ISHADER_H
#define ISHADER_H

#ifdef _WIN32
#pragma once
#endif

//==================================================================================================
// **this goes into both platforms which run the translator, either the real Mac client or
// the Windows client running with r_emulategl mode **
//
// size of the VS register bank in ARB / GLSL we expose
// it's not 256, because you can't use all 256 slots in 10.5.x.
// use this constant everywhere you might normally use "256" in reference to a parameter array size.
// The highest shader constant is c218, plus we allocate c219 and c220 for two clip planes
#define DXABSTRACT_VS_PARAM_SLOTS   228
#define DXABSTRACT_VS_FIRST_BONE_SLOT VERTEX_SHADER_MODEL
#define DXABSTRACT_VS_LAST_BONE_SLOT (VERTEX_SHADER_SHADER_SPECIFIC_CONST_13-1)

// user clip plane 0 goes in DXABSTRACT_VS_CLIP_PLANE_BASE... plane 1 goes in the slot after that
// dxabstract uses these constants to check plane index limit and to deliver planes to shader for DP4 -> oCLP[n]
#define	DXABSTRACT_VS_CLIP_PLANE_BASE (DXABSTRACT_VS_PARAM_SLOTS-2)

//==================================================================================================


#include "materialsystem/imaterialsystem.h"
#include "materialsystem/ishaderapi.h"
#include "materialsystem/ishadersystem_declarations.h"
#include "tier0/platform.h"


//-----------------------------------------------------------------------------
// forward declarations
//-----------------------------------------------------------------------------
class IMaterialVar;
class IShaderShadow;
class IShaderDynamicAPI;
class IShaderInit;
class CBasePerMaterialContextData;

//-----------------------------------------------------------------------------
// Information about each shader parameter
//-----------------------------------------------------------------------------
struct ShaderParamInfo_t
{
	const char *m_pName;
	const char *m_pHelp;
	ShaderParamType_t m_Type;
	const char *m_pDefaultValue;
	int m_nFlags;
};



#define VERTEX_SHADER_BONE_TRANSFORM( k )	( VERTEX_SHADER_MODEL + 3 * (k) )


// The public methods exposed by each shader
//-----------------------------------------------------------------------------
class IShader
{
public:
	IShader() = delete;
	// Returns the shader name
	virtual char const* GetName( ) const = 0;

	// Shader parameters
	virtual int GetNumParams( ) const = 0;

	virtual const ShaderParamInfo_t* GetParamInfo(int paramIndex) const = 0;

	virtual int GetFlags() const = 0;

	virtual const char* GetHelp() const = 0;

	// These functions must be implemented by the shader
	virtual void InitShaderParams(void* params, void* definedParams, const char* materialName) = 0;

	virtual void InitShaderInstance(void* params, const char* textureGroupName) = 0;

	virtual unsigned int GetMaterialContextSize(void* params, void* materialState) const = 0;

	virtual unsigned int GetShaderContextSize() const = 0;

	virtual int SelectStaticCombos(void* params, void* shadowState, void* comboOut) = 0;

	virtual unsigned int SelectDynamicCombos(void* params, void* dynamicState, void* comboOut) = 0;

	virtual void SetMaterialShaderState(void* params, void* materialState) = 0;

protected:
	~IShader() = default;
};

class CBaseShader : public IShader
{
public:
	CBaseShader() = delete;
protected:
	~CBaseShader() = default;
};

namespace LightmappedGeneric
{
class CShader : public CBaseShader
{
public:
	CShader() = delete;
	virtual const char* GetFallbackShader() const; // 12: conditional VertexLitGeneric
	inline static int64 (*SelectStaticCombosOriginal)(CShader*, void*, void*, void*);
	static int64 SelectStaticCombos(CShader* shader, void* params, void* shadowState, void* comboOut);
	static int64 SetMaterialShaderState(CShader* shader, void* params, void* materialState);
protected:
	~CShader() = default;
};
}

namespace UnlitGeneric
{
class CShader : public CBaseShader
{
public:
	CShader() = delete;
	inline static int64 (*SelectStaticCombosOriginal)(CShader*, void*, void*, void*);
	static int64 SelectStaticCombos(CShader* shader, void* params, void* shadowState, void* comboOut);
	static int64 SetMaterialShaderState(CShader* shader, void* params, void* materialState);
protected:
	~CShader() = default;
};
}

namespace UnlitTwoTexture
{
class CShader : public CBaseShader
{
public:
	CShader() = delete;
	inline static int64 (*SelectStaticCombosOriginal)(CShader*, void*, void*, void*);
	static int64 SelectStaticCombos(CShader* shader, void* params, void* shadowState, void* comboOut);
protected:
	~CShader() = default;
};
}

namespace VertexLitGeneric
{
class CShader : public CBaseShader
{
public:
	CShader() = delete;
	inline static int64 (*SelectStaticCombosOriginal)(CShader*, void*, void*, void*);
	static int64 SelectStaticCombos(CShader* shader, void* params, void* shadowState, void* comboOut);
	static int64 SetMaterialShaderState(CShader* shader, void* params, void* materialState);
protected:
	~CShader() = default;
};
}
#endif // ISHADER_H
