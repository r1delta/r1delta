//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $NoKeywords: $
//
//===========================================================================//

#ifndef IMATERIALSYSTEM_H
#define IMATERIALSYSTEM_H

#ifdef _WIN32
#pragma once
#endif

#define OVERBRIGHT 2.0f
#define OO_OVERBRIGHT ( 1.0f / 2.0f )
#define GAMMA 2.2f
#define TEXGAMMA 2.2f

#include "tier0/platform.h"
#include "tier0/icommandline.h"
#include "mathlib/vector.h"
#include "mathlib/vector4d.h"
#include "mathlib/vmatrix.h"
#include "tier1/interface.h"
#include "tier1/refcount.h"
#include "appframework/IAppSystem.h"
#include "bitmap/imageformat.h"
#include "texture_group_names.h"
#include "vtf/vtf.h"
#include "materialsystem/deformations.h"
#include "materialsystem/IColorCorrection.h"
#include <memory>
#include <windef.h>
#include <cstdarg>


//-----------------------------------------------------------------------------
// forward declarations
//-----------------------------------------------------------------------------
class IMaterial;
class IMesh;
class IVertexBuffer;
class IIndexBuffer;
struct MaterialSystem_Config_t;
class VMatrix;
struct matrix3x4_t;
class ITexture;
class ITextureCompositor;
struct MaterialSystemHardwareIdentifier_t;
class KeyValues;
class IShader;
class IVertexTexture;
class IMorph;
class IMatRenderContext;
class ICallQueue;
struct MorphWeight_t;
class IFileList;
struct VertexStreamSpec_t;
struct GPUMemoryStats;
class IClientMaterialSystem;
class CPaintMaterial;
class IPaintmapDataManager;
class IPaintmapTextureManager;
class ICustomMaterialManager;
class ICompositeTextureGenerator;
class IMaterialInternal;
struct RTAPI;
struct AspectRatioInfo_t;
struct MaterialSystemDebugState_t;
struct MapMetrics_s;
struct PostFXPhaseShift_t;
struct LCDScreenEffect;
struct UIGTViewSet_t;
struct _RTL_CRITICAL_SECTION;
struct MaterialDynamicLight;
struct MaterialLightingState_t;
struct MaterialFogDesc_t;
struct dworldlight_t;
struct VertexBufferRef_t;
struct IndexBufferRef_t;
// Native dynamic vertex range passed to MapDynamicVertices and DrawDynamic*.
struct DynVtxRange_s
{
	uint64 m_nFormat;
	uint32 m_nStride;
	uint32 m_nReserved;
	uint32 m_nFirstVert;
	uint32 m_nNumVerts;
};
static_assert(sizeof(DynVtxRange_s) == 24);
struct DynIdxRange_s;
struct VisQueryRect;
struct CascadedShadowMappingState_t;
struct FrameTimings_t;
struct MaterialBoneMatrixArrayHeader;
struct ShaderStencilState_t;
struct MeshInstanceData_t;
struct MeshBatchInstance;
struct MeshBatchRenderSetup;
namespace Coherent::UIGT { class View; }
enum MaterialSystemRenderApi : int;
enum MaterialSystem_AA_Mode_t : int;
enum VertexStreamIndex_t : int;
enum TextureGroup_t : int;
// Pools of the per-frame dynamic vertex and index buffers.
enum DynGeoPool : int
{
	DYN_GEO_POOL_DEFAULT = 0,
	DYN_GEO_POOL_RESERVED, // stays free however much the scene draws
};
enum StandardTextureId_t : int;


//-----------------------------------------------------------------------------
// The vertex format type
//-----------------------------------------------------------------------------
typedef uint64 VertexFormat_t;

//-----------------------------------------------------------------------------
// important enumeration
//-----------------------------------------------------------------------------

// NOTE NOTE NOTE!!!!  If you up this, grep for "NEW_INTERFACE" to see if there is anything
// waiting to be enabled during an interface revision.

// V081 - 10/25/2016 - Added new Suspend/Resume texture streaming interfaces. Might also have added more calls here due
//                     to the streaming work that didn't get bumped, but we're not guarding versions on the TF branch
//                     very judiciously since we need to audit them when merging to SDK branch either way.
//
// misyl: unfrogged this interface to be compatible, added MATERIAL_SYSTEM_INTERFACE_VERSION_OLD for sdk 2013 compat.
#define MATERIAL_SYSTEM_INTERFACE_VERSION "VMaterialSystem083"
#define MATERIAL_SYSTEM_INTERFACE_VERSION_OLD "VMaterialSystem080"

#ifdef POSIX
#define ABSOLUTE_MINIMUM_DXLEVEL 90
#else
#define ABSOLUTE_MINIMUM_DXLEVEL 80
#endif

// HDRFIXME NOTE: must match common_ps_fxc.h
enum HDRType_t
{
	HDR_TYPE_NONE,
	HDR_TYPE_INTEGER,
	HDR_TYPE_FLOAT,
};

enum ShaderParamType_t 
{ 
	SHADER_PARAM_TYPE_TEXTURE, 
	SHADER_PARAM_TYPE_INTEGER,
	SHADER_PARAM_TYPE_COLOR,
	SHADER_PARAM_TYPE_VEC2,
	SHADER_PARAM_TYPE_VEC3,
	SHADER_PARAM_TYPE_VEC4,
	SHADER_PARAM_TYPE_ENVMAP,	// obsolete
	SHADER_PARAM_TYPE_FLOAT,
	SHADER_PARAM_TYPE_BOOL,
	SHADER_PARAM_TYPE_FOURCC,
	SHADER_PARAM_TYPE_MATRIX,
	SHADER_PARAM_TYPE_MATERIAL,
	SHADER_PARAM_TYPE_STRING,
	SHADER_PARAM_TYPE_MATRIX4X2
};

enum MaterialMatrixMode_t
{
	MATERIAL_VIEW = 0,
	MATERIAL_PROJECTION,

	// Texture matrices
	MATERIAL_TEXTURE0,
	MATERIAL_TEXTURE1,
	MATERIAL_TEXTURE2,
	MATERIAL_TEXTURE3,
	MATERIAL_TEXTURE4,
	MATERIAL_TEXTURE5,
	MATERIAL_TEXTURE6,
	MATERIAL_TEXTURE7,

	MATERIAL_MODEL,

	// Total number of matrices
	NUM_MATRIX_MODES = MATERIAL_MODEL+1,

	// Number of texture transforms
	NUM_TEXTURE_TRANSFORMS = MATERIAL_TEXTURE7 - MATERIAL_TEXTURE0 + 1
};

// FIXME: How do I specify the actual number of matrix modes?
const int NUM_MODEL_TRANSFORMS = 53;
const int MATERIAL_MODEL_MAX = MATERIAL_MODEL + NUM_MODEL_TRANSFORMS;

enum MaterialPrimitiveType_t 
{ 
	MATERIAL_POINTS			= 0x0,
	MATERIAL_LINES,
	MATERIAL_TRIANGLES,
	MATERIAL_TRIANGLE_STRIP,
	MATERIAL_LINE_STRIP,
	MATERIAL_LINE_LOOP,	// a single line loop
	MATERIAL_POLYGON,	// this is a *single* polygon
	MATERIAL_QUADS,
	MATERIAL_INSTANCED_QUADS, // (X360) like MATERIAL_QUADS, but uses vertex instancing

	// This is used for static meshes that contain multiple types of
	// primitive types.	When calling draw, you'll need to specify
	// a primitive type.
	MATERIAL_HETEROGENOUS
};

enum TessellationMode_t : int
{
	TESSELLATION_MODE_DISABLED = 0,
	TESSELLATION_MODE_ACC_PATCHES_EXTRA,
	TESSELLATION_MODE_ACC_PATCHES_REG
};

enum MaterialPropertyTypes_t
{
	MATERIAL_PROPERTY_NEEDS_LIGHTMAP = 0,					// bool
	MATERIAL_PROPERTY_OPACITY,								// int (enum MaterialPropertyOpacityTypes_t)
	MATERIAL_PROPERTY_REFLECTIVITY,							// vec3_t
	MATERIAL_PROPERTY_NEEDS_BUMPED_LIGHTMAPS				// bool
};

// acceptable property values for MATERIAL_PROPERTY_OPACITY
enum MaterialPropertyOpacityTypes_t
{
	MATERIAL_ALPHATEST = 0,
	MATERIAL_OPAQUE,
	MATERIAL_TRANSLUCENT
};

enum MaterialBufferTypes_t
{
	MATERIAL_FRONT = 0,
	MATERIAL_BACK
};

enum MaterialCullMode_t
{
	MATERIAL_CULLMODE_CCW,	// this culls polygons with counterclockwise winding
	MATERIAL_CULLMODE_CW	// this culls polygons with clockwise winding
};

enum MaterialIndexFormat_t
{
	MATERIAL_INDEX_FORMAT_UNKNOWN = -1,
	MATERIAL_INDEX_FORMAT_16BIT = 0,
	MATERIAL_INDEX_FORMAT_32BIT,
};

enum MaterialFogMode_t
{
	MATERIAL_FOG_NONE,
	MATERIAL_FOG_LINEAR,
	MATERIAL_FOG_LINEAR_BELOW_FOG_Z,
};

enum MaterialHeightClipMode_t
{
	MATERIAL_HEIGHTCLIPMODE_DISABLE,
	MATERIAL_HEIGHTCLIPMODE_RENDER_ABOVE_HEIGHT,
	MATERIAL_HEIGHTCLIPMODE_RENDER_BELOW_HEIGHT
};

enum MaterialNonInteractiveMode_t
{
	MATERIAL_NON_INTERACTIVE_MODE_NONE = -1,
	MATERIAL_NON_INTERACTIVE_MODE_STARTUP = 0,
	MATERIAL_NON_INTERACTIVE_MODE_LEVEL_LOAD,

	MATERIAL_NON_INTERACTIVE_MODE_COUNT,
};


//-----------------------------------------------------------------------------
// Special morph used in decalling pass
//-----------------------------------------------------------------------------
#define MATERIAL_MORPH_DECAL ( (IMorph*)1 )


//-----------------------------------------------------------------------------
//
//-----------------------------------------------------------------------------

enum MaterialThreadMode_t
{
	MATERIAL_SINGLE_THREADED,
	MATERIAL_QUEUED_SINGLE_THREADED,
	MATERIAL_QUEUED_THREADED
};

//-----------------------------------------------------------------------------
//
//-----------------------------------------------------------------------------

enum MaterialContextType_t
{
	MATERIAL_HARDWARE_CONTEXT,
	MATERIAL_QUEUED_CONTEXT,
	MATERIAL_NULL_CONTEXT
};

//-----------------------------------------------------------------------------
//
//-----------------------------------------------------------------------------

enum MaterialFindContext_t
{
	MATERIAL_FINDCONTEXT_NONE,
	MATERIAL_FINDCONTEXT_ISONAMODEL,
};

//-----------------------------------------------------------------------------
// Light structure
//-----------------------------------------------------------------------------
#include "mathlib/lightdesc.h"

#if 0
enum LightType_t
{
	MATERIAL_LIGHT_DISABLE = 0,
	MATERIAL_LIGHT_POINT,
	MATERIAL_LIGHT_DIRECTIONAL,
	MATERIAL_LIGHT_SPOT,
};

enum LightType_OptimizationFlags_t
{
	LIGHTTYPE_OPTIMIZATIONFLAGS_HAS_ATTENUATION0 = 1,
	LIGHTTYPE_OPTIMIZATIONFLAGS_HAS_ATTENUATION1 = 2,
	LIGHTTYPE_OPTIMIZATIONFLAGS_HAS_ATTENUATION2 = 4,
};


struct LightDesc_t 
{
	LightType_t		m_Type;
	Vector			m_Color;
	Vector	m_Position;
	Vector  m_Direction;
	float   m_Range;
	float   m_Falloff;
	float   m_Attenuation0;
	float   m_Attenuation1;
	float   m_Attenuation2;
	float   m_Theta;
	float   m_Phi;
	// These aren't used by DX8. . used for software lighting.
	float	m_ThetaDot;
	float	m_PhiDot;
	unsigned int	m_Flags;


	LightDesc_t() {}

private:
	// No copy constructors allowed
	LightDesc_t(const LightDesc_t& vOther);
};
#endif

#define CREATERENDERTARGETFLAGS_HDR				0x00000001
#define CREATERENDERTARGETFLAGS_AUTOMIPMAP		0x00000002
#define CREATERENDERTARGETFLAGS_UNFILTERABLE_OK 0x00000004
// XBOX ONLY:
#define CREATERENDERTARGETFLAGS_NOEDRAM			0x00000008 // inhibit allocation in 360 EDRAM
#define CREATERENDERTARGETFLAGS_TEMP			0x00000010 // only allocates memory upon first resolve, destroyed at level end

//-----------------------------------------------------------------------------
// allowed stencil operations. These match the d3d operations
//-----------------------------------------------------------------------------
enum StencilOperation_t 
{
#if !defined( _X360 )
	STENCILOPERATION_KEEP = 1,
	STENCILOPERATION_ZERO = 2,
	STENCILOPERATION_REPLACE = 3,
	STENCILOPERATION_INCRSAT = 4,
	STENCILOPERATION_DECRSAT = 5,
	STENCILOPERATION_INVERT = 6,
	STENCILOPERATION_INCR = 7,
	STENCILOPERATION_DECR = 8,
#else
	STENCILOPERATION_KEEP = D3DSTENCILOP_KEEP,
	STENCILOPERATION_ZERO = D3DSTENCILOP_ZERO,
	STENCILOPERATION_REPLACE = D3DSTENCILOP_REPLACE,
	STENCILOPERATION_INCRSAT = D3DSTENCILOP_INCRSAT,
	STENCILOPERATION_DECRSAT = D3DSTENCILOP_DECRSAT,
	STENCILOPERATION_INVERT = D3DSTENCILOP_INVERT,
	STENCILOPERATION_INCR = D3DSTENCILOP_INCR,
	STENCILOPERATION_DECR = D3DSTENCILOP_DECR,
#endif
	STENCILOPERATION_FORCE_DWORD = 0x7fffffff
};

enum StencilComparisonFunction_t 
{
#if !defined( _X360 )
	STENCILCOMPARISONFUNCTION_NEVER = 1,
	STENCILCOMPARISONFUNCTION_LESS = 2,
	STENCILCOMPARISONFUNCTION_EQUAL = 3,
	STENCILCOMPARISONFUNCTION_LESSEQUAL = 4,
	STENCILCOMPARISONFUNCTION_GREATER = 5,
	STENCILCOMPARISONFUNCTION_NOTEQUAL = 6,
	STENCILCOMPARISONFUNCTION_GREATEREQUAL = 7,
	STENCILCOMPARISONFUNCTION_ALWAYS = 8,
#else
	STENCILCOMPARISONFUNCTION_NEVER = D3DCMP_NEVER,
	STENCILCOMPARISONFUNCTION_LESS = D3DCMP_LESS,
	STENCILCOMPARISONFUNCTION_EQUAL = D3DCMP_EQUAL,
	STENCILCOMPARISONFUNCTION_LESSEQUAL = D3DCMP_LESSEQUAL,
	STENCILCOMPARISONFUNCTION_GREATER = D3DCMP_GREATER,
	STENCILCOMPARISONFUNCTION_NOTEQUAL = D3DCMP_NOTEQUAL,
	STENCILCOMPARISONFUNCTION_GREATEREQUAL = D3DCMP_GREATEREQUAL,
	STENCILCOMPARISONFUNCTION_ALWAYS = D3DCMP_ALWAYS,
#endif

	STENCILCOMPARISONFUNCTION_FORCE_DWORD = 0x7fffffff
};


//-----------------------------------------------------------------------------
// Enumeration for the various fields capable of being morphed
//-----------------------------------------------------------------------------
enum MorphFormatFlags_t
{
	MORPH_POSITION	= 0x0001,	// 3D
	MORPH_NORMAL	= 0x0002,	// 3D
	MORPH_WRINKLE	= 0x0004,	// 1D
	MORPH_SPEED		= 0x0008,	// 1D
	MORPH_SIDE		= 0x0010,	// 1D
};


//-----------------------------------------------------------------------------
// The morph format type
//-----------------------------------------------------------------------------
typedef unsigned int MorphFormat_t;


//-----------------------------------------------------------------------------
// Standard lightmaps
//-----------------------------------------------------------------------------
enum StandardLightmap_t
{
	MATERIAL_SYSTEM_LIGHTMAP_PAGE_WHITE = -1,
	MATERIAL_SYSTEM_LIGHTMAP_PAGE_WHITE_BUMP = -2,
	MATERIAL_SYSTEM_LIGHTMAP_PAGE_USER_DEFINED = -3
};


struct MaterialSystem_SortInfo_t
{
	IMaterial	*material;
	int			lightmapPageID;
};


#define MAX_FB_TEXTURES 4

//-----------------------------------------------------------------------------
// Information about each adapter
//-----------------------------------------------------------------------------
enum
{
	MATERIAL_ADAPTER_NAME_LENGTH = 512
};

struct MaterialAdapterInfo_t
{
	char m_pDriverName[MATERIAL_ADAPTER_NAME_LENGTH];
	unsigned int m_VendorID;
	unsigned int m_DeviceID;
	unsigned int m_SubSysID;
	unsigned int m_Revision;
	int m_nDXSupportLevel;			// This is the *preferred* dx support level
	int m_nMaxDXSupportLevel;
	unsigned int m_nDriverVersionHigh;
	unsigned int m_nDriverVersionLow;
};


//-----------------------------------------------------------------------------
// Video mode info..
//-----------------------------------------------------------------------------
struct MaterialVideoMode_t
{
	int m_Width;			// if width and height are 0 and you select 
	int m_Height;			// windowed mode, it'll use the window size
	ImageFormat m_Format;	// use ImageFormats (ignored for windowed mode)
	int m_RefreshRate;		// 0 == default (ignored for windowed mode)
};

// fixme: should move this into something else.
struct FlashlightState_t
{
	FlashlightState_t()
	{
		m_bEnableShadows = false;						// Provide reasonable defaults for shadow depth mapping parameters
		m_bDrawShadowFrustum = false;
		m_flShadowMapResolution = 1024.0f;
		m_flShadowFilterSize = 3.0f;
		m_flShadowSlopeScaleDepthBias = 16.0f;
		m_flShadowDepthBias = 0.0005f;
		m_flShadowJitterSeed = 0.0f;
		m_flShadowAtten = 0.0f;
		m_bScissor = false; 
		m_nLeft = -1;
		m_nTop = -1;
		m_nRight = -1;
		m_nBottom = -1;
		m_nShadowQuality = 0;
	}

	Vector m_vecLightOrigin;
	Quaternion m_quatOrientation;
	float m_NearZ;
	float m_FarZ;
	float m_fHorizontalFOVDegrees;
	float m_fVerticalFOVDegrees;
	float m_fQuadraticAtten;
	float m_fLinearAtten;
	float m_fConstantAtten;
	float m_Color[4];
	ITexture *m_pSpotlightTexture;
	int m_nSpotlightTextureFrame;

	// Shadow depth mapping parameters
	bool  m_bEnableShadows;
	bool  m_bDrawShadowFrustum;
	float m_flShadowMapResolution;
	float m_flShadowFilterSize;
	float m_flShadowSlopeScaleDepthBias;
	float m_flShadowDepthBias;
	float m_flShadowJitterSeed;
	float m_flShadowAtten;
	int   m_nShadowQuality;

	// Getters for scissor members
	bool DoScissor() { return m_bScissor; }
	int GetLeft()	 { return m_nLeft; }
	int GetTop()	 { return m_nTop; }
	int GetRight()	 { return m_nRight; }
	int GetBottom()	 { return m_nBottom; }

private:

	friend class CShadowMgr;

	bool m_bScissor; 
	int m_nLeft;
	int m_nTop;
	int m_nRight;
	int m_nBottom;
};

// Passed as the callback object to Async functions in the material system
// so that callers don't have to worry about memory going out of scope before the 
// results return.
abstract_class IAsyncTextureOperationReceiver : public IRefCounted
{
public:
	virtual void OnAsyncCreateComplete( ITexture* pTex, void* pExtraArgs ) = 0;
	virtual void OnAsyncFindComplete( ITexture* pTex, void* pExtraArgs ) = 0;
	virtual void OnAsyncMapComplete( ITexture* pTex, void* pExtraArgs, void* pMemory, int nPitch ) = 0;
	virtual void OnAsyncReadbackBegin( ITexture* pDst, ITexture* pSrc, void* pExtraArgs ) = 0;

	virtual int GetRefCount() const = 0;
};


//-----------------------------------------------------------------------------
// Flags to be used with the Init call
//-----------------------------------------------------------------------------
enum MaterialInitFlags_t
{
	MATERIAL_INIT_ALLOCATE_FULLSCREEN_TEXTURE = 0x2,
	MATERIAL_INIT_REFERENCE_RASTERIZER	= 0x4,
};

//-----------------------------------------------------------------------------
// Flags to specify type of depth buffer used with RT
//-----------------------------------------------------------------------------

// GR - this is to add RT with no depth buffer bound

enum MaterialRenderTargetDepth_t
{
	MATERIAL_RT_DEPTH_SHARED   = 0x0,
	MATERIAL_RT_DEPTH_SEPARATE = 0x1,
	MATERIAL_RT_DEPTH_NONE     = 0x2,
	MATERIAL_RT_DEPTH_ONLY	   = 0x3,
};

//-----------------------------------------------------------------------------
// A function to be called when we need to release all vertex buffers
// NOTE: The restore function will tell the caller if all the vertex formats
// changed so that it can flush caches, etc. if it needs to (for dxlevel support)
//-----------------------------------------------------------------------------
enum RestoreChangeFlags_t
{
	MATERIAL_RESTORE_VERTEX_FORMAT_CHANGED = 0x1,
};


// NOTE: All size modes will force the render target to be smaller than or equal to
// the size of the framebuffer.
enum RenderTargetSizeMode_t
{
	RT_SIZE_NO_CHANGE=0,			// Only allowed for render targets that don't want a depth buffer
	// (because if they have a depth buffer, the render target must be less than or equal to the size of the framebuffer).
	RT_SIZE_DEFAULT=1,				// Don't play with the specified width and height other than making sure it fits in the framebuffer.
	RT_SIZE_PICMIP=2,				// Apply picmip to the render target's width and height.
	RT_SIZE_HDR=3,					// frame_buffer_width / 4
	RT_SIZE_FULL_FRAME_BUFFER=4,	// Same size as frame buffer, or next lower power of 2 if we can't do that.
	RT_SIZE_OFFSCREEN=5,			// Target of specified size, don't mess with dimensions
	RT_SIZE_FULL_FRAME_BUFFER_ROUNDED_UP=6, // Same size as the frame buffer, rounded up if necessary for systems that can't do non-power of two textures.
	RT_SIZE_REPLAY_SCREENSHOT = 7,	// Rounded down to power of 2, essentially...
	RT_SIZE_LITERAL = 8,			// Use the size passed in. Don't clamp it to the frame buffer size. Really.
	RT_SIZE_LITERAL_PICMIP = 9		// Use the size passed in, don't clamp to the frame buffer size, but do apply picmip restrictions.

};

typedef void (*MaterialBufferReleaseFunc_t)( int nChangeFlags );
typedef void (*MaterialBufferRestoreFunc_t)( int nChangeFlags );	// see RestoreChangeFlags_t
typedef void (*ModeChangeCallbackFunc_t)( void );
typedef void (*EndFrameCleanupFunc_t)( void );
typedef void (*OnLevelShutdownFunc_t)( void * pUserData );
typedef bool (*EndFramePriorToNextContextFunc_t)( void );

typedef int VertexBufferHandle_t;
typedef unsigned short MaterialHandle_t;

DECLARE_POINTER_HANDLE( OcclusionQueryObjectHandle_t );
#define INVALID_OCCLUSION_QUERY_OBJECT_HANDLE ( (OcclusionQueryObjectHandle_t)0 )

class IMaterialProxyFactory;
class ITexture;
class IMaterialSystemHardwareConfig;
class CShadowMgr;

typedef void *MaterialLock_t;

//-----------------------------------------------------------------------------
// Information about a material texture
//-----------------------------------------------------------------------------

struct MaterialTextureInfo_t
{
	// Exclude information:
	//		-1	texture is not subject to exclude-handling
	//		 0	texture is completely excluded
	//		>0	texture is clamped according to exclude-instruction
	int iExcludeInformation;
};

struct ApplicationPerformanceCountersInfo_t
{
	float msMain;
	float msMST;
	float msGPU;
	float msFlip;
	float msTotal;
};

struct ApplicationInstantCountersInfo_t
{
	uint m_nCpuActivityMask;
	uint m_nDeferredWordsAllocated;
};


enum RenderBackend_t
{
	RENDER_BACKEND_UNKNOWN,
	RENDER_BACKEND_D3D9,
	RENDER_BACKEND_TOGL,
	RENDER_BACKEND_VULKAN,
	RENDER_BACKEND_NULL,
};

FORCEINLINE const char* GetRenderBackendName( RenderBackend_t eBackend )
{
	switch ( eBackend )
	{
		default:
#ifdef ALLOW_NOSHADERAPI
		case RENDER_BACKEND_UNKNOWN: return "Unknown";
		case RENDER_BACKEND_NULL:    return "Null";
#endif
		case RENDER_BACKEND_D3D9:    return "Direct3D 9";
		case RENDER_BACKEND_TOGL:    return "OpenGL";
		case RENDER_BACKEND_VULKAN:  return "Vulkan";
	}
}

FORCEINLINE const char* GetRenderBackendShaderAPI( RenderBackend_t eBackend )
{
	switch ( eBackend )
	{
		default:
#ifdef ALLOW_NOSHADERAPI
		case RENDER_BACKEND_UNKNOWN:
		case RENDER_BACKEND_NULL:   return "shaderapiempty";
#endif
		case RENDER_BACKEND_D3D9:   return "shaderapidx9";
		case RENDER_BACKEND_TOGL:   return "shaderapidx9";
		case RENDER_BACKEND_VULKAN: return "shaderapivk";
	}
}

FORCEINLINE RenderBackend_t DetermineRenderBackend()
{
#ifdef ALLOW_NOSHADERAPI
	if ( CommandLine()->FindParm( "-noshaderapi" ) )
		return RENDER_BACKEND_NULL;
#endif

	if ( CommandLine()->FindParm( "-vulkan" ) )
		return RENDER_BACKEND_VULKAN;

	if ( CommandLine()->FindParm( "-gl" ) )
		return RENDER_BACKEND_TOGL;

	if ( CommandLine()->FindParm( "-dx9" ) )
		return RENDER_BACKEND_D3D9;

#if defined( PLATFORM_WINDOWS_PC )
	return RENDER_BACKEND_D3D9;
#else
	return RENDER_BACKEND_VULKAN;
#endif
}

//-----------------------------------------------------------------------------
// 
//-----------------------------------------------------------------------------

class IMaterialSystem : public IAppSystem
{
public:
	virtual void ResetMaterialLoadTime() = 0;

	virtual double GetMaterialLoadTime() const = 0;

	virtual void ResetTextureLoadTime() = 0;

	virtual void AddTextureLoadTime(double seconds) = 0;

	virtual double GetTextureLoadTime() const = 0;

	virtual void OnAppActivate() = 0;

	virtual void OnAppDeactivate() = 0;

	virtual _RTL_CRITICAL_SECTION** GetMaterialReloadMutex() = 0;

	virtual CreateInterfaceFn MaterialSystem_Init(MaterialSystemRenderApi renderAPI, IMaterialProxyFactory* proxyFactory, CreateInterfaceFn fileSystemFactory, CreateInterfaceFn cvarFactory) = 0;

	virtual void RegisterModelMaterials(uint64 modelKey, IMaterial** materials, unsigned int count) = 0;

	virtual void UnregisterModelMaterials(uint64 modelKey) = 0;

	virtual void InitRenderAPI(MaterialSystemRenderApi renderAPI) = 0;

	// Must be called before Init(), if you're going to call it at all...
	virtual void				SetAdapter( int nAdapter, int nFlags ) = 0;

	// Call this when the mod has been set up, which may occur after init
	// At this point, the game + gamebin paths have been set up
	virtual void				ModInit() = 0;

	virtual void				ModShutdown() = 0;

	virtual unsigned int GetRenderThreadId() const = 0;

	virtual bool IsSingleThreaded() const = 0;

	virtual void RT_ConnectAPI(RTAPI* api) = 0;

	virtual bool HasRenderThread() const = 0;

	virtual void WaitForMessagePump() = 0;

	//---------------------------------------------------------
	// Config management
	//---------------------------------------------------------
	virtual IMaterialSystemHardwareConfig *GetHardwareConfig( const char *pVersion, int *returnCode ) = 0;

	// Call this before rendering each frame with the current config
	// for the material system.
	// Will do whatever is necessary to get the material system into the correct state
	// upon configuration change. .doesn't much else otherwise.
	virtual bool				UpdateConfig( bool bForceUpdate ) = 0;

	// Force this to be the config; update all material system convars to match the state
	// return true if lightmaps need to be redownloaded
	virtual bool				OverrideConfig( const MaterialSystem_Config_t &config, bool bForceUpdate ) = 0;

	// Get the current config for this video card (as last set by UpdateConfig)
	virtual const MaterialSystem_Config_t &GetCurrentConfigForVideoCard() const = 0;

	// Gets *recommended* configuration information associated with the display card, 
	// given a particular dx level to run under. 
	// Use dxlevel 0 to use the recommended dx level.
	// The function returns false if an invalid dxlevel was specified

	// UNDONE: To find out all convars affected by configuration, we'll need to change
	// the dxsupport.pl program to output all column headers into a single keyvalue block
	// and then we would read that in, and send it back to the client
	virtual bool				GetRecommendedConfigurationInfo( int nDXLevel, KeyValues * pKeyValues ) = 0;

	// -----------------------------------------------------------
	// Device methods
	// -----------------------------------------------------------

	// Gets the number of adapters...
	virtual int					GetDisplayAdapterCount() const = 0;

	// Returns the current adapter in use
	virtual int					GetCurrentAdapter() const = 0;

	// Returns info about each adapter
	virtual void				GetDisplayAdapterInfo( int adapter, MaterialAdapterInfo_t& info ) const = 0;

	// Returns the number of modes
	virtual int					GetModeCount( int adapter ) const = 0;

	// Returns mode information..
	virtual void				GetModeInfo( int adapter, int mode, MaterialVideoMode_t& info ) const = 0;

	virtual void				AddModeChangeCallBack( ModeChangeCallbackFunc_t func ) = 0;

	// Returns the mode info for the current display device
	virtual void				GetDisplayMode( MaterialVideoMode_t& mode ) const = 0;

	// Sets the mode...
	virtual bool				SetMode( void* hwnd, const MaterialSystem_Config_t &config ) = 0;

	virtual void HandleResize(unsigned int width, unsigned int height, bool minimized) = 0;

	virtual void HandleAppActivate(bool active) = 0;

	virtual bool GetNextAvailableAAMode(int* nextMode, MaterialSystem_AA_Mode_t* mode, char* uiString, unsigned int length) = 0;

	virtual bool SupportsAAMode(MaterialSystem_AA_Mode_t mode) = 0;

	// Use this to spew information about the 3D layer 
	virtual void				SpewDriverInfo() const = 0;

	// Get the image format of the back buffer. . useful when creating render targets, etc.
	virtual void				GetBackBufferDimensions( int &width, int &height) const = 0;

	virtual ImageFormat			GetBackBufferFormat() const = 0;

	virtual const AspectRatioInfo_t& GetAspectRatioInfo() const = 0;

	virtual bool				SupportsHDRMode( HDRType_t nHDRModede ) = 0;

	// -----------------------------------------------------------
	// Stub mode mode
	// -----------------------------------------------------------

	// Force it to ignore Draw calls.
	virtual void				SetInStubMode( bool bInStubMode ) = 0;

	// -----------------------------------------------------------
	// Window methods
	// -----------------------------------------------------------

	// Creates/ destroys a child window
	virtual bool				AddView( void* hwnd ) = 0;

	virtual void				RemoveView( void* hwnd ) = 0;

	// Sets the view
	virtual void				SetView( void* hwnd ) = 0;

	// -----------------------------------------------------------
	// Control flow
	// -----------------------------------------------------------
	virtual void				BeginFrame( float frameTime ) = 0;

	virtual void				EndFrame( ) = 0;

	virtual void				Flush( bool flushHardware = false ) = 0;

	virtual unsigned int GetCurrentFrameCount() = 0;

	virtual void SetUIEnabled(bool enabled) = 0;

	virtual void SetViewRenderingEnabled(bool enabled) = 0;

	virtual void SetOverlayViewsEnabled(bool enabled) = 0;

	virtual void SetInputEnabled(bool enabled) = 0;

	virtual void SetInputSuppressed(bool suppressed) = 0;

	virtual void SetOverlayInputEnabled(bool enabled) = 0;

	virtual void SetPreShutdownCallback(void (*callback)()) = 0;

	virtual void SetPostShutdownCallback(void (*callback)()) = 0;

	virtual void SetUpdateCallback(void (*callback)()) = 0;

	virtual void SetFocusedView(int viewId) = 0;

	virtual int GetFocusedViewId() const = 0;

	virtual std::shared_ptr<UIGTViewSet_t> GetFocusedView() = 0;

	virtual std::shared_ptr<UIGTViewSet_t> GetView(int viewId) = 0;

	virtual void QueueView(std::shared_ptr<UIGTViewSet_t> view) = 0;

	virtual void DestroyView(int viewId) = 0;

	virtual void QueueGroupedView(std::shared_ptr<UIGTViewSet_t> view) = 0;

	virtual void RemoveGroupedView(std::shared_ptr<UIGTViewSet_t> view) = 0;

	virtual void OnViewSizeChanged(Coherent::UIGT::View* view) = 0;

	virtual void UpdateUIGT() = 0;

	virtual LRESULT UIGTWndProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) = 0;

	virtual void ShutdownUIGT() = 0;

	/// FIXME: This stuff needs to be cleaned up and abstracted.
	// Stuff that gets exported to the launcher through the engine
	virtual void				SwapBuffers( ) = 0;

	// Flushes managed textures from the texture cacher
	virtual void				EvictManagedResources() = 0;

	virtual void ReleaseResources() = 0;

	virtual void ReacquireResources() = 0;

	virtual ITexture* FindTextureFromBuffer(const char* name, const char* textureGroup, bool complain, int flags, CUtlBuffer* buffer, bool replaceFailed) = 0;

	// -----------------------------------------------------------
	// Device loss/restore
	// -----------------------------------------------------------

	// Installs a function to be called when we need to release vertex buffers + textures
	virtual void				AddReleaseFunc( MaterialBufferReleaseFunc_t func ) = 0;

	virtual void				RemoveReleaseFunc( MaterialBufferReleaseFunc_t func ) = 0;

	// Installs a function to be called when we need to restore vertex buffers
	virtual void				AddRestoreFunc( MaterialBufferRestoreFunc_t func ) = 0;

	virtual void				RemoveRestoreFunc( MaterialBufferRestoreFunc_t func ) = 0;

	virtual void ResetForNewLevel() = 0;

	virtual void OnLevelShutdown() = 0;

	virtual bool AddOnLevelShutdownFunc(void (*callback)(void*), void* userData) = 0;

	virtual bool RemoveOnLevelShutdownFunc(void (*callback)(void*), void* userData) = 0;

	virtual void UnloadUnusedMaterials(bool recomputeStateSnapshots = false) = 0;

	virtual void OnLevelLoadingComplete() = 0;

	// Release temporary HW memory...
	virtual void				ResetTempHWMemory( bool bExitingLevel = false ) = 0;

	// For dealing with device lost in cases where SwapBuffers isn't called all the time (Hammer)
	virtual void				HandleDeviceLost() = 0;

	// -----------------------------------------------------------
	// Shaders
	// -----------------------------------------------------------

	// Used to iterate over all shaders for editing purposes
	// GetShaders returns the number of shaders it actually found
	virtual int					ShaderCount() const = 0;

	virtual int					GetShaders( int nFirstShader, int nMaxCount, IShader **ppShaderList ) const = 0;

	virtual const char *		ShaderFlagName( int nIndex ) const = 0;

	// Gets the actual shader fallback for a particular shader
	virtual void				GetShaderFallback( const char *pShaderName, char *pFallbackShader, int nFallbackLength ) = 0;

	// -----------------------------------------------------------
	// Material proxies
	// -----------------------------------------------------------
	virtual IMaterialProxyFactory *GetMaterialProxyFactory() = 0;

	// Sets the material proxy factory. Calling this causes all materials to be uncached.
	virtual void				SetMaterialProxyFactory( IMaterialProxyFactory* pFactory ) = 0;

	// -----------------------------------------------------------
	// Editor mode
	// -----------------------------------------------------------

	// Used to enable editor materials. Must be called before Init.
	virtual void				EnableEditorMaterials() = 0;

	virtual void EnableGBuffers() = 0;

	//---------------------------------------------------------
	// Debug support
	//---------------------------------------------------------
	virtual void				DebugPrintUsedMaterials( const char *pSearchSubString, bool bVerbose ) = 0;

	virtual void				DebugPrintUsedTextures( void ) = 0;

	virtual void				ToggleSuppressMaterial( char const* pMaterialName ) = 0;

	virtual void				ToggleDebugMaterial( char const* pMaterialName ) = 0;

	//---------------------------------------------------------
	// Misc features
	//---------------------------------------------------------
	//returns whether fast clipping is being used or not - needed to be exposed for better per-object clip behavior
	virtual bool				UsingFastClipping( void ) = 0;

	virtual void RecomputeAllStateSnapshots() = 0;

	//---------------------------------------------------------
	// Material and texture management
	//---------------------------------------------------------

	// uncache all materials. .  good for forcing reload of materials.
	virtual void				UncacheAllMaterials( ) = 0;

	// Remove any materials from memory that aren't in use as determined
	// by the IMaterial's reference count.
	virtual void				UncacheUnusedMaterials( bool bRecomputeStateSnapshots = false ) = 0;

	// Load any materials into memory that are to be used as determined
	// by the IMaterial's reference count.
	virtual void				CacheUsedMaterials( ) = 0;

	// Force all textures to be reloaded from disk.
	virtual void ReloadTextures(bool restoreVPKErroredTexturesOnly, void (*progress)()) = 0;

	// Reloads materials
	virtual void				ReloadMaterials( const char *pSubString = NULL ) = 0;

	// Create a procedural material. The keyvalues looks like a VMT file
	virtual IMaterial* CreateMaterial(const char* name, const char* textureGroup, KeyValues* keyValues) = 0;

	virtual void SuppressTextureLoading(bool suppress) = 0;

	virtual IMaterial* FindMaterialWithPathID(const char* name, const char* pathID, const char* textureGroup, int context, bool complain = true, const char* prefix = nullptr) = 0;

	// Find a material by name.
	// The name of a material is a full path to 
	// the vmt file starting from "hl2/materials" (or equivalent) without
	// a file extension.
	// eg. "dev/dev_bumptest" refers to somethign similar to:
	// "d:/hl2/hl2/materials/dev/dev_bumptest.vmt"
	//
	// Most of the texture groups for pTextureGroupName are listed in texture_group_names.h.
	// 
	// Note: if the material can't be found, this returns a checkerboard material. You can 
	// find out if you have that material by calling IMaterial::IsErrorMaterial().
	// (Or use the global IsErrorMaterial function, which checks if it's null too).
	virtual IMaterial* FindMaterial(const char* name, const char* textureGroup, int context, bool complain = true, const char* prefix = nullptr) = 0;

	// Query whether a material is loaded (eg, whether FindMaterial will be nonblocking)
	virtual bool				IsMaterialLoaded( char const* pMaterialName ) = 0;

	//---------------------------------
	// This is the interface for knowing what materials are available
	// is to use the following functions to get a list of materials.  The
	// material names will have the full path to the material, and that is the 
	// only way that the directory structure of the materials will be seen through this
	// interface.
	// NOTE:  This is mostly for worldcraft to get a list of materials to put
	// in the "texture" browser.in Worldcraft
	virtual MaterialHandle_t	FirstMaterial() const = 0;

	// returns InvalidMaterial if there isn't another material.
	// WARNING: you must call GetNextMaterial until it returns NULL, 
	// otherwise there will be a memory leak.
	virtual MaterialHandle_t	NextMaterial( MaterialHandle_t h ) const = 0;

	// This is the invalid material
	virtual MaterialHandle_t	InvalidMaterial() const = 0;

	// Returns a particular material
	virtual IMaterial*			GetMaterial( MaterialHandle_t h ) const = 0;

	// Get the total number of materials in the system.  These aren't just the used
	// materials, but the complete collection.
	virtual int					GetNumMaterials( ) const = 0;

	virtual ITexture *			FindTexture( char const* pTextureName, const char *pTextureGroupName, bool complain = true, int nAdditionalCreationFlags = 0  ) = 0;

	virtual ITexture* FindLoadedTexture(const char* name) = 0;

	// Checks to see if a particular texture is loaded
	virtual bool				IsTextureLoaded( char const* pTextureName ) const = 0;

	// Creates a procedural texture
	virtual ITexture* CreateProceduralTexture(const char* name, int width, int height, ImageFormat format, int flags, TextureGroup_t textureGroup) = 0;

	virtual ITexture* CreateProceduralTextureArray(const char* name, int width, int height, int depth, ImageFormat format, int flags, TextureGroup_t textureGroup) = 0;

	virtual ITexture* CreateNamedRenderTargetTextureEx(const char* name, int width, int height, RenderTargetSizeMode_t sizeMode, ImageFormat format, MaterialRenderTargetDepth_t depth, unsigned int textureFlags, unsigned int renderTargetFlags) = 0;

	virtual ITexture* CreateNamedRenderTargetTextureArray(const char* name, int width, int height, int count, RenderTargetSizeMode_t sizeMode, ImageFormat format, MaterialRenderTargetDepth_t depth, unsigned int textureFlags, unsigned int renderTargetFlags) = 0;

	virtual void				EndRenderTargetAllocation() = 0;

	virtual unsigned short* GetWorldDynamicIndices() = 0;

	virtual void ToggleWorldDynamicIndices() = 0;

	// -----------------------------------------------------------
	// Lightmaps
	// -----------------------------------------------------------

	// To allocate lightmaps, sort the whole world by material twice.
	// The first time through, call AllocateLightmap for every surface.
	// that has a lightmap.
	// The second time through, call AllocateWhiteLightmap for every 
	// surface that expects to use shaders that expect lightmaps.
	virtual void				BeginLightmapAllocation( ) = 0;

	virtual void EndLightmapAllocation(const unsigned char* initialData, const unsigned char* initialRealTimeLightData) = 0;

	virtual void CreateLightmapPages(unsigned int count, const unsigned short (*sizes)[2], const unsigned char* types, bool fromVPK) = 0;

	virtual void CleanupLightmaps() = 0;

	// Read the page size of an existing lightmap by sort id (returned from AllocateLightmap())
	virtual void				GetLightmapPageSize( int lightmap, int *width, int *height ) const = 0;

	virtual bool IsStereoSupported() = 0;

	virtual bool IsStereoActiveThisFrame() const = 0;

	virtual void NVStereoUpdate() = 0;

	virtual void				ClearBuffers( bool bClearColor, bool bClearDepth, bool bClearStencil = false ) = 0;

	virtual void RenderBlankFrames(unsigned int count) = 0;

	// -----------------------------------------------------------
	// Access the render contexts
	// -----------------------------------------------------------
	virtual IMatRenderContext *	GetRenderContext() = 0;

	// -----------------------------------------------------------
	// Methods to force the material system into non-threaded, non-queued mode
	// -----------------------------------------------------------
	virtual MaterialLock_t		Lock() = 0;

	virtual void Unlock(MaterialLock_t lock) = 0;

	virtual void				RemoveModeChangeCallBack( ModeChangeCallbackFunc_t func ) = 0;

	// Finds or create a procedural material.
	virtual IMaterial* FindProceduralMaterial(const char* name, const char* textureGroup, int context, KeyValues* keyValues = nullptr) = 0;

	virtual MaterialSystemDebugState_t& GetMaterialDebugState() = 0;

	virtual void				AddTextureAlias( const char *pAlias, const char *pRealName ) = 0;

	virtual void				RemoveTextureAlias( const char *pAlias ) = 0;

	virtual void				SetExcludedTextures( const char *pScriptName ) = 0;

	virtual void				UpdateExcludedTextures( void ) = 0;

	virtual bool				IsInFrame( ) const = 0;

	virtual void				CompactMemory() = 0;

	virtual bool				SupportsShadowDepthTextures( void ) = 0;

	virtual void				BeginUpdateLightmaps( void ) = 0;

	// Vendor-dependent shadow depth texture format
	virtual ImageFormat			GetShadowDepthTextureFormat() = 0;

	virtual bool				SupportsFetch4( void ) = 0;

	virtual bool				SupportsCSAAMode( int nNumSamples, int nQualityLevel ) = 0;

	virtual unsigned int CalculateTextureMemorySize(unsigned int width, unsigned int height, unsigned int depth, ImageFormat format, unsigned int mipLevels, unsigned int copies, bool cubemap) = 0;

	virtual void				EndUpdateLightmaps( void ) = 0;

	// For sv_pure mode. The filesystem figures out which files the client needs to reload to be "pure" ala the server's preferences.
	virtual void ReloadFilesInList( IFileList *pFilesToReload ) = 0;

	virtual void SetCloudMaskTextureName(const char* textureName) = 0;

	virtual void SetCloudMaskMatrix(const VMatrix& matrix) = 0;

	virtual void ClearStandardWorldTextures() = 0;

	virtual bool GetTextureStreamingPolicy(const char* textureName, int* policy) = 0;

	virtual void RecreateStandardRenderTargets() = 0;

	virtual	bool				AllowThreading( bool bAllow, int nServiceThread ) = 0;

	virtual void ForceSingleThreaded() = 0;

	virtual bool GetRecommendedVideoConfig(KeyValues* keyValues) = 0;

	virtual bool CanDownloadTextures() const = 0;

	virtual int GetNumLightmapPages() const = 0;

	virtual bool CanDirectBindFramebuffer() const = 0;

	virtual void RefreshFrontBufferNonInteractive() = 0;

	virtual bool IsAsyncTextureLoadSupported() const = 0;

	virtual void QueueAsyncTextureLoad(const void* data, int size, int flags, void* context) = 0;

	virtual unsigned char GetVertexFormatSignature(uint64 vertexFormat) = 0;

	virtual void ApplyCursorTransform(int& x, int& y) = 0;

	virtual void UpdateNetworkStats(float bandwidthUp, float bandwidthDown) = 0;

	virtual void UpdateSnapshotStats(int serverSnapshots, int clientSnapshots, unsigned int flags) = 0;

	virtual void PushMapMetricsToBeDisplayed(unsigned int drawCalls, unsigned int drawCallsBudget, unsigned int triangles, unsigned int trianglesBudget, unsigned int pvs, unsigned int pvsBudget, unsigned int pvsAll, unsigned int pvsAllBudget, unsigned int visibleProps, unsigned int visiblePropsBudget, unsigned int ringBuffer, unsigned int ringBufferBudget, float alphaDrawing, float alphaDrawingBudget, float particleSim, float particleSimBudget, float csmRender, float csmRenderBudget) = 0;

	virtual void GetMapMetrics(MapMetrics_s* metrics) = 0;

	virtual void SetPhaseShiftPostFX(const PostFXPhaseShift_t* settings) = 0;

	virtual void SetLCDPostFX(const LCDScreenEffect* settings) = 0;

protected:
	IMaterialSystem() = default;
	IMaterialSystem(const IMaterialSystem&) = delete;
	IMaterialSystem& operator=(const IMaterialSystem&) = delete;
	~IMaterialSystem() = default;
};

extern IMaterialSystem *materials;
extern IMaterialSystem *g_pMaterialSystem;


//-----------------------------------------------------------------------------
// 
//-----------------------------------------------------------------------------
class IMatRenderContext : public IRefCounted
{
public:
	virtual void				BeginRender() = 0;

	virtual void				EndRender() = 0;

	virtual void				Flush( bool flushHardware = false ) = 0;

	virtual void				BindLocalCubemap( ITexture *pTexture ) = 0;

	virtual void PushLocalCubemap(ITexture* texture) = 0;

	virtual void PopLocalCubemap() = 0;

	virtual void SetDefaultRenderTarget() = 0;

	virtual void SetRenderTargetAndViewport(ITexture* texture) = 0;

	virtual void SetRenderTargetAndViewportWithDepthTexture(ITexture* texture, ITexture* depthTexture, const Rect_t& viewport, unsigned int slice) = 0;

	virtual void SetRenderTargetAndViewportWithDepthSurface(ITexture* texture, ITexture* depthTexture, const Rect_t& viewport, unsigned int slice) = 0;

	virtual void SetRenderTargetWithDepth(ITexture* texture) = 0;

	// pass in an ITexture (that is build with "rendertarget" "1") or
	// pass in NULL for the regular backbuffer.
	virtual void				SetRenderTarget( ITexture *pTexture ) = 0;

	virtual ITexture *			GetRenderTarget( void ) = 0;

	virtual void				GetRenderTargetDimensions( int &width, int &height) const = 0;

	// Bind a material is current for rendering.
	virtual void				Bind( IMaterial *material, void *proxyData = 0 ) = 0;

	// Bind a lightmap page current for rendering.  You only have to 
	// do this for materials that require lightmaps.
	virtual void				BindLightmapPage( int lightmapPageID ) = 0;

	virtual void SetDLightArray(unsigned int count, MaterialDynamicLight* lights) = 0;

	virtual void SetDLightBits(unsigned int lightBits) = 0;

	// inputs are between 0 and 1
	virtual void				DepthRange( float zNear, float zFar ) = 0;

	virtual void				ClearBuffers( bool bClearColor, bool bClearDepth, bool bClearStencil = false ) = 0;

	// read to a unsigned char rgb image.
	virtual void				ReadPixels( int x, int y, int width, int height, unsigned char *data, ImageFormat dstFormat ) = 0;

	virtual void SetLightingState(const MaterialLightingState_t& state) = 0;

	virtual void SetShadowDepthParams(float scale) = 0;

	virtual void SetWorldGlobalLights(dworldlight_t* lights, unsigned int count) = 0;

	virtual unsigned short AllocateGlobalLight() = 0;

	virtual void ReleaseGlobalLight(unsigned short light) = 0;

	virtual void UpdateWorldLightOriginNormal(unsigned short light, const dworldlight_t* data) = 0;

	virtual void AddGlobalLightRecreateCallback(void (*callback)(void*), void* context) = 0;

	virtual void RemoveGlobalLightRecreateCallback(void (*callback)(void*), void* context) = 0;

	virtual void SetGlobalLightShadowMap(ITexture* texture) = 0;

	virtual void SetGlobalLightShadowInfo(unsigned short light, const matrix3x4_t* matrix, int shadowIndex) = 0;

	virtual void DoZPostProcess() = 0;

	virtual void DisplayLightcullOverlay() = 0;

	// Blit the backbuffer to the framebuffer texture
	virtual void				CopyRenderTargetToTexture( ITexture *pTexture ) = 0;

	// Set the current texture that is a copy of the framebuffer.
	virtual void				SetFrameBufferCopyTexture( ITexture *pTexture, int textureIndex = 0 ) = 0;

	virtual ITexture		   *GetFrameBufferCopyTexture( int textureIndex ) = 0;

	virtual void PushIdentity(MaterialMatrixMode_t mode) = 0;

	virtual void PushCopy(MaterialMatrixMode_t mode) = 0;

	virtual void PushMatrix3x4(MaterialMatrixMode_t mode, const matrix3x4_t& matrix) = 0;

	virtual void PushMatrix4x4(MaterialMatrixMode_t mode, const VMatrix& matrix) = 0;

	virtual void PushMatrixMult(MaterialMatrixMode_t mode, const VMatrix& matrix) = 0;

	virtual void PopMatrix(MaterialMatrixMode_t mode) = 0;

	virtual void LoadIdentity(MaterialMatrixMode_t mode) = 0;

	virtual void LoadMatrix3x4(MaterialMatrixMode_t mode, const matrix3x4_t& matrix) = 0;

	virtual void LoadMatrix4x4(MaterialMatrixMode_t mode, const VMatrix& matrix) = 0;

	// end matrix api

	// Sets/gets the viewport
	virtual void				Viewport( int x, int y, int width, int height ) = 0;

	virtual void				GetViewport( int& x, int& y, int& width, int& height ) const = 0;

	// The cull mode
	virtual void				CullMode( MaterialCullMode_t cullMode ) = 0;

	virtual void FlipCullMode() = 0;

	virtual void SetFog(const MaterialFogDesc_t* fog) = 0;

	virtual void PushFog(const MaterialFogDesc_t* fog) = 0;

	virtual void PopFog() = 0;

	virtual void PushCSMEnabled(bool enabled) = 0;

	virtual void PopCSMEnabled() = 0;

	virtual void AllowMSAARendering(bool enabled) = 0;

	virtual void BindCommonLightingTextures() = 0;

	virtual void UnbindCommonLightingTextures() = 0;

	virtual void SetCloudMaskUseWhite(bool enabled) = 0;

	// By default, the material system applies the VIEW and PROJECTION matrices	to the user clip
	// planes (which are specified in world space) to generate projection-space user clip planes
	// Occasionally (for the particle system in hl2, for example), we want to override that
	// behavior and explictly specify a ViewProj transform for user clip planes
	virtual void	EnableUserClipTransformOverride( bool bEnable ) = 0;

	// Sets the number of bones for skinning
	virtual void				SetNumBoneWeights( int numBones ) = 0;

	// ------------ New Vertex/Index Buffer interface ----------------------------
	// Do we need support for bForceTempMesh and bSoftwareVertexShader?
	// I don't think we use bSoftwareVertexShader anymore. .need to look into bForceTempMesh.
	virtual bool CreateStaticVertexBuffer(VertexStreamIndex_t stream, unsigned int count, unsigned int vertexSize, uint64 format, const void* data, TextureGroup_t group, VertexBufferRef_t* buffer) = 0;

	virtual void DestroyStaticVertexBuffer(VertexBufferRef_t* buffer) = 0;

	virtual void UpdateStaticVertexBuffer(VertexBufferRef_t* buffer, unsigned int offset, unsigned int size, const void* data) = 0;

	virtual bool CreateStaticIndexBuffer(unsigned int count, const unsigned short* data, TextureGroup_t group, IndexBufferRef_t* buffer) = 0;

	virtual void DestroyStaticIndexBuffer(IndexBufferRef_t* buffer) = 0;

	virtual void PushDynamicGeoPool(DynGeoPool pool) = 0;

	virtual void PopDynamicGeoPool() = 0;

	virtual void* MapDynamicVertices(unsigned int count, DynVtxRange_s* range) = 0;

	virtual void* MapAllDynamicVertices(DynVtxRange_s* range) = 0;

	virtual void UnmapDynamicVertices(unsigned int count) = 0;

	virtual unsigned short* MapDynamicIndices(unsigned int count, DynIdxRange_s* range) = 0;

	virtual unsigned short* MapAllDynamicIndices(DynIdxRange_s* range) = 0;

	virtual void UnmapDynamicIndices(unsigned int count) = 0;

	virtual void DrawDynamic(DynVtxRange_s* vertices, DynIdxRange_s* indices) = 0;

	virtual void DrawDynamicEx(DynVtxRange_s* vertices, DynIdxRange_s* indices, Vector4D* modulation, MaterialPrimitiveType_t primitive) = 0;

	virtual void DrawDynamicUsingIB(DynVtxRange_s* vertices, IndexBufferRef_t* indices, unsigned int firstIndex, unsigned int indexCount, Vector4D* modulation) = 0;

	virtual void DrawDynamicUsingVB(VertexBufferRef_t* vertices, unsigned int vertexOffset, DynIdxRange_s* indices, Vector4D* modulation) = 0;

	virtual void DrawDynamicWorld(VertexBufferRef_t* vertices, unsigned int vertexOffset, DynIdxRange_s* indices) = 0;

	virtual void DrawDynamicPoly(DynVtxRange_s* vertices, Vector4D* modulation) = 0;

	virtual void DrawDynamicQuads(DynVtxRange_s* vertices, Vector4D* modulation) = 0;

	virtual void DrawDynamicTris(DynVtxRange_s* vertices, Vector4D* modulation) = 0;

	virtual void DrawDynamicTriStrip(DynVtxRange_s* vertices, Vector4D* modulation) = 0;

	virtual void DrawDynamicLines(DynVtxRange_s* vertices, Vector4D* modulation) = 0;

	virtual void DrawDynamicPoints(DynVtxRange_s* vertices, Vector4D* modulation) = 0;

	virtual void DrawStatic(VertexBufferRef_t* vertices, unsigned int vertexOffset, IndexBufferRef_t* indices, unsigned int firstIndex, unsigned int indexCount, Vector4D* modulation) = 0;

	// ------------ End ----------------------------

	// Selection mode methods
	virtual int  SelectionMode( bool selectionMode ) = 0;

	virtual void SelectionBuffer( unsigned int* pBuffer, int size ) = 0;

	virtual void ClearSelectionNames( ) = 0;

	virtual void LoadSelectionName( int name ) = 0;

	virtual void PushSelectionName( int name ) = 0;

	virtual void PopSelectionName() = 0;

	// Sets the Clear Color for ClearBuffer....
	virtual void		ClearColor3ub( unsigned char r, unsigned char g, unsigned char b ) = 0;

	virtual void		ClearColor4ub( unsigned char r, unsigned char g, unsigned char b, unsigned char a ) = 0;

	virtual void ClearColor(float red, float green, float blue, float alpha) = 0;

	virtual void SetClearColorToFogColor() = 0;

	// Allows us to override the depth buffer setting of a material
	virtual void OverrideDepthEnable(bool enable, bool depthWriteEnable, bool depthTestEnable = true) = 0;

	// FIXME: This is a hack required for NVidia/XBox, can they fix in drivers?
	virtual void	DrawScreenSpaceQuad( IMaterial* pMaterial ) = 0;

	// For debugging and building recording files. This will stuff a token into the recording file,
	// then someone doing a playback can watch for the token.
	virtual void	SyncToken( const char *pToken ) = 0;

	//
	// Occlusion query support
	//

	// Allocate and delete query objects.
	virtual OcclusionQueryObjectHandle_t__* CreateOcclusionQueryObject() = 0;

	virtual void DestroyOcclusionQueryObject(OcclusionQueryObjectHandle_t__* query) = 0;

	// Bracket drawing with begin and end so that we can get counts next frame.
	virtual void BeginOcclusionQueryDrawing(OcclusionQueryObjectHandle_t__* query) = 0;

	virtual void EndOcclusionQueryDrawing(OcclusionQueryObjectHandle_t__* query) = 0;

	// Get the number of pixels rendered between begin and end on an earlier frame.
	// Calling this in the same frame is a huge perf hit!
	virtual int OcclusionQuery_GetNumPixelsRendered(OcclusionQueryObjectHandle_t__* query) = 0;

	virtual void IssueVisibilityQueries(VisQueryRect* rectangles, unsigned int count, void (*callback)(const float*, unsigned int, void*), void* context) = 0;

	virtual bool IsCascadedShadowMapping() const = 0;

	virtual void SetCascadedShadowMapping(bool enable) = 0;

	virtual void SetCascadedShadowMappingTexture(ITexture* texture) = 0;

	virtual void SetCascadedShadowMappingState(const CascadedShadowMappingState_t& state) = 0;

	virtual void SetViewmodelSelfshadow(int cascade) = 0;

	// Used to make the handle think it's never had a successful query before
	virtual void ResetOcclusionQueryObject(OcclusionQueryObjectHandle_t__* query) = 0;

	// Read w/ stretch to a host-memory buffer
	virtual void ReadPixelsAndStretch( Rect_t *pSrcRect, Rect_t *pDstRect, unsigned char *pBuffer, ImageFormat dstFormat, int nDstStride ) = 0;

	virtual void ReadPixelsToTempTexture(Rect_t* source, bool frontBuffer) = 0;

	virtual void StretchTempTextureToBuffer(Rect_t* source, Rect_t* destination, unsigned char* data) = 0;

	virtual void StretchTempTextureToBuffer_Finish() = 0;

	// Gets the window size
	virtual void GetWindowSize( int &width, int &height ) const = 0;

	virtual int GetLetterboxOffset() = 0;

	virtual void GetFrameTimings(FrameTimings_t* timings) = 0;

	virtual void RecordInputStartTiming(double time) = 0;

	// This function performs a texture map from one texture map to the render destination, doing
	// all the necessary pixel/texel coordinate fix ups. fractional values can be used for the
	// src_texture coordinates to get linear sampling - integer values should produce 1:1 mappings
	// for non-scaled operations.
	virtual void DrawScreenSpaceRectangle( 
		IMaterial *pMaterial,
		int destx, int desty,
		int width, int height,
		float src_texture_x0, float src_texture_y0,			// which texel you want to appear at
		// destx/y
		float src_texture_x1, float src_texture_y1,			// which texel you want to appear at
		// destx+width-1, desty+height-1
		int src_texture_width, int src_texture_height,		// needed for fixup
		void *pClientRenderable = NULL,
		int nXDice = 1,
		int nYDice = 1 )=0;

	virtual void LoadBoneMatrixArray(MaterialBoneMatrixArrayHeader* header, matrix3x4_t* matrices) = 0;

	// This version will push the current rendertarget + current viewport onto the stack
	virtual void PushRenderTargetAndViewport( ) = 0;

	// This will pop a rendertarget + viewport
	virtual void PopRenderTargetAndViewport( void ) = 0;

	virtual void CopyTexture(ITexture* destination, ITexture* source, int frameID) = 0;

	// Blit a subrect of the current render target to another texture
	virtual void CopyRenderTargetToTextureEx( ITexture *pTexture, int nRenderTargetID, Rect_t *pSrcRect, Rect_t *pDstRect = NULL ) = 0;

	virtual void ResetResolveFlag(unsigned int framebuffer) = 0;

	// Rendering parameters control special drawing modes withing the material system, shader
	// system, shaders, and engine. renderparm.h has their definitions.
	virtual void SetFloatRenderingParameter(int parm_number, float value) = 0;

	virtual void SetIntRenderingParameter(int parm_number, int value) = 0;

	virtual void SetVectorRenderingParameter(int parm_number, Vector const &value) = 0;

	virtual void SetStencilState(const ShaderStencilState_t& state) = 0;

	virtual void ClearStencilBufferRectangle(int xmin, int ymin, int xmax, int ymax,int value) =0;

	virtual void SetRenderTargetEx(int renderTargetID, ITexture* texture, bool resetViewport, unsigned int slice) = 0;

	// rendering clip planes, beware that only the most recently pushed plane will actually be used in a sizeable chunk of hardware configurations
	// and that changes to the clip planes mid-frame while UsingFastClipping() is true will result unresolvable depth inconsistencies
	virtual void PushCustomClipPlane( const float *pPlane ) = 0;

	virtual void PopCustomClipPlane( void ) = 0;

	// Returns the max possible vertices + indices to render in a single draw call
	virtual int GetMaxVerticesToRender( IMaterial *pMaterial ) = 0;

	virtual int GetMaxIndicesToRender( ) = 0;

	virtual int VertexFormatSize(uint64 format) = 0;

	virtual void DisableAllLocalLights() = 0;

	//enables/disables all entered clipping planes, returns the input from the last time it was called.
	virtual bool EnableClipping( bool bEnable ) = 0;

	// Hooks for firing PIX events from outside the Material System...
	virtual void BeginPIXEvent( unsigned long color, const char *szName ) = 0;

	virtual void EndPIXEvent() = 0;

	virtual void SetPIXMarker( unsigned long color, const char *szName ) = 0;

	// Tone mapping
	virtual void ResetToneMappingScale(int slot, float scale) = 0;

	virtual void DisableExposure() = 0;

	virtual void SetToneMappingScale(int slot, float scale) = 0;

	virtual void EnableExposure(int textureIndex) = 0;

	virtual bool IsExposureEnabled() = 0;

	virtual void UpdateToneMappingScale(int slot, float minimum, float maximum) = 0;

	virtual void UpdateToneMappingGoal(int slot) = 0;

	virtual void DrawToneMappingHistogram(int slot) = 0;

	virtual void SetToneMappingUseStencil(int slot, bool enabled) = 0;

	// Apply stencil operations to every pixel on the screen without disturbing depth or color buffers
	virtual void				PerformFullScreenStencilOperation( void ) = 0;

	virtual void PushScissorRect(int left, int top, int right, int bottom) = 0;

	virtual void PopScissorRect() = 0;

	// Sets lighting origin for the current model (needed to convert directional lights to points)
	virtual void				SetLightingOrigin( Vector vLightingOrigin ) = 0;

	virtual IMaterial *GetCurrentMaterial() = 0;

	virtual int  GetCurrentNumBones() const = 0;

	virtual void *GetCurrentProxy() = 0;

	// Color correction related methods..
	// Client cannot call IColorCorrectionSystem directly because it is not thread-safe
	// FIXME: Make IColorCorrectionSystem threadsafe?
	virtual void EnableColorCorrection( bool bEnable ) = 0;

	virtual ColorCorrectionHandle_t AddLookup( const char *pName ) = 0;

	virtual bool RemoveLookup( ColorCorrectionHandle_t handle ) = 0;

	virtual void LockLookup( ColorCorrectionHandle_t handle ) = 0;

	virtual void LoadLookup( ColorCorrectionHandle_t handle, const char *pLookupName ) = 0;

	virtual void UnlockLookup( ColorCorrectionHandle_t handle ) = 0;

	virtual void SetLookupWeight( ColorCorrectionHandle_t handle, float flWeight ) = 0;

	virtual void ResetLookupWeights( ) = 0;

	virtual void SetResetable( ColorCorrectionHandle_t handle, bool bResetable ) = 0;

	//There are some cases where it's simply not reasonable to update the full screen depth texture (mostly on PC).
	//Use this to mark it as invalid and use a dummy texture for depth reads.
	virtual void SetFullScreenDepthTextureValidityFlag( bool bIsValid ) = 0;

	virtual void SetNonInteractiveLogoTexture(ITexture* texture, float x, float y, float width, float height) = 0;

	// A special path used to tick the front buffer while loading on the 360
	virtual void SetNonInteractivePacifierTexture( ITexture *pTexture, float flNormalizedX, float flNormalizedY, float flNormalizedSize ) = 0;

	virtual void SetNonInteractiveTempFullscreenBuffer( ITexture *pTexture, MaterialNonInteractiveMode_t mode ) = 0;

	virtual void EnableNonInteractiveMode( MaterialNonInteractiveMode_t mode ) = 0;

	virtual void RefreshFrontBufferNonInteractive() = 0;

	virtual void FlipCulling(bool flip) = 0;

	virtual void DrawInstances(int count, const MeshInstanceData_t* instances) = 0;

	virtual void DrawMultiple(int count, const MeshInstanceData_t* instances) = 0;

	virtual void DrawInstancesUsingMeshes(unsigned int count, MeshBatchInstance* instances, unsigned int meshCount, MeshBatchRenderSetup* meshes) = 0;

	// Allows us to override the alpha write setting of a material
	virtual void OverrideAlphaWriteEnable( bool bEnable, bool bAlphaWriteEnable ) = 0;

	virtual void OverrideColorWriteEnable( bool bOverrideEnable, bool bColorWriteEnable ) = 0;

	virtual void ClearBuffersObeyStencilEx( bool bClearColor, bool bClearAlpha, bool bClearDepth ) = 0;

	virtual int GetSubDBufferWidth() = 0;

	virtual float* LockSubDBuffer(int rows) = 0;

	virtual void UnlockSubDBuffer() = 0;

	virtual void UpdateGameTime(float time) = 0;

	virtual void UpdateSunAndSky(const Vector& sunDirection, const Vector& sunColor, const Vector& skyColor) = 0;

	virtual void			PrintfVA( char *fmt, va_list vargs ) = 0;

	virtual void Printf(const char* format, ...) = 0;

	virtual float			Knob( char *knobname, float *setvalue = NULL ) = 0;

	virtual void DrawBatch(MaterialPrimitiveType_t primitive, int firstIndex, int indexCount) = 0;

protected:
	~IMatRenderContext() = default;
};



//-----------------------------------------------------------------------------

class CMatRenderContextPtr : public CRefPtr<IMatRenderContext>
{
	typedef CRefPtr<IMatRenderContext> BaseClass;
public:
	CMatRenderContextPtr()																					{}
	CMatRenderContextPtr( IMatRenderContext *pInit )			: BaseClass( pInit )						{ if ( BaseClass::m_pObject ) BaseClass::m_pObject->BeginRender(); }
	CMatRenderContextPtr( IMaterialSystem *pFrom )				: BaseClass( pFrom->GetRenderContext() )	{ if ( BaseClass::m_pObject ) BaseClass::m_pObject->BeginRender(); }
	~CMatRenderContextPtr()																					{ if ( BaseClass::m_pObject ) BaseClass::m_pObject->EndRender(); }

	IMatRenderContext *operator=( IMatRenderContext *p )		{ if ( p ) p->BeginRender(); return BaseClass::operator=( p ); }

	void SafeRelease()											{ if ( BaseClass::m_pObject ) BaseClass::m_pObject->EndRender(); BaseClass::SafeRelease(); }
	void AssignAddRef( IMatRenderContext *pFrom )				{ if ( BaseClass::m_pObject ) BaseClass::m_pObject->EndRender(); BaseClass::AssignAddRef( pFrom ); BaseClass::m_pObject->BeginRender(); }

	void GetFrom( IMaterialSystem *pFrom )						{ AssignAddRef( pFrom->GetRenderContext() ); }


private:
	CMatRenderContextPtr( const CMatRenderContextPtr &from );
	void operator=( const CMatRenderContextPtr &from );

};

//-----------------------------------------------------------------------------
// Helper class for begin/end of pix event via constructor/destructor 
//-----------------------------------------------------------------------------
#define PIX_VALVE_ORANGE	0xFFF5940F

class PIXEvent
{
public:
	PIXEvent( IMatRenderContext *pRenderContext, const char *szName, unsigned long color = PIX_VALVE_ORANGE )
	{
		m_pRenderContext = pRenderContext;
		Assert( m_pRenderContext );
		Assert( szName );
		m_pRenderContext->BeginPIXEvent( color, szName );
	}
	~PIXEvent()
	{
		m_pRenderContext->EndPIXEvent();
	}
private:
	IMatRenderContext *m_pRenderContext;
};


// Also be sure to enable PIX_INSTRUMENTATION in shaderdevicedx8.h
//#define PIX_ENABLE 1		// set this to 1 and build engine/studiorender to enable pix events in the engine

#if PIX_ENABLE
#	define PIXEVENT PIXEvent _pixEvent
#else
#	define PIXEVENT 
#endif

//-----------------------------------------------------------------------------


//-----------------------------------------------------------------------------

#include "materialsystem/imaterialsystemhardwareconfig.h"

#endif // IMATERIALSYSTEM_H
