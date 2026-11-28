//========== Copyright 2005, Valve Corporation, All rights reserved. ========
//
// Purpose:
//
//=============================================================================

#ifndef CMATERIALSYSTEM_H
#define CMATERIALSYSTEM_H

#include "igfxutil.h"
class CMatLightmaps;
class CMatPaintmaps;
class CMaterialDict;
class CCustomMaterialManager;
class CCompositeTextureGenerator;
struct AsyncTextureContext_t;
#include "tier1/delegates.h"
#include "tier1/convar.h"

#include "materialsystem/imaterialsystem.h"
#include "materialsystem/ishaderapi.h"
#include "imaterialinternal.h"
#include "imaterialsysteminternal.h"
#include "shaderapi/ishaderutil.h"
#include "materialsystem/deformations.h"
#include "filesystem/filebytes.h"
#include <string>
#include <string_view>
#include <vector>

#include "cmatrendercontext.h"
#include "cmatqueuedrendercontext.h"


#if defined( _WIN32 )
#pragma once
#endif

#ifdef _PS3
#include "tls_ps3.h"
inline IMatRenderContextInternal *& Ps3TlsMaterialSystemRenderContextFn() { void **ppv = &( GetTLSGlobals()->pMaterialSystemRenderContext ); return *( IMatRenderContextInternal ** ) ppv; }
#define Ps3TlsMaterialSystemRenderContext Ps3TlsMaterialSystemRenderContextFn()
#endif

//-----------------------------------------------------------------------------

class CJob;
struct DeferredUpdateLightmapInfo_t;

// typedefs to allow use of delegation macros
typedef int LightmapOffset_t[2];

//-----------------------------------------------------------------------------

extern CThreadFastMutex g_MatSysMutex;

enum AsyncTextureLoadError_t
{
	ASYNCTEXTURE_LOADERROR_NONE     = 0,
	ASYNCTEXTURE_LOADERROR_FILEOPEN = -1,
	ASYNCTEXTRUE_LOADERROR_READING  = -2,
};

struct AsyncTextureLoad_t
{
	AsyncTextureContext_t		*m_pContext;
	void						*m_pData;
	int							m_nNumReadBytes;
	AsyncTextureLoadError_t		m_LoadError;
};

//-----------------------------------------------------------------------------
// The material system implementation
//-----------------------------------------------------------------------------

class CMaterialSystem : public IMaterialSystemInternal, public IGfxUtil
{
	typedef IMaterialSystemInternal BaseClass;
public:
	// SDK-owned R2 byte conversion; no native fields or virtual slots.
	static FileBytes_t ReadR2File(std::string_view svPath);
	static void PrefetchR2Map(std::string_view svMapName, const FileBytes_t& pBsp, bool bFromSource);
	static void PrefetchR2Materials(const std::vector<std::string>& vecNames);
	static void AddR2UiTexture(const std::string& svPath);
	static void ReleaseR2MapState();
	static void LogR2Stats();
	static void LogR2LowResSummary();
	static bool GetR2FadeMask(const std::string& svMaterial, float& flRamp, std::vector<uint8>& vecMask, uint32& nWidth, uint32& nHeight);
	static bool GetR2Failure(std::string& svText);



	//---------------------------------------------------------
	// Initialization and shutdown
	//---------------------------------------------------------

	//
	// IAppSystem
	//
	bool Connect(CreateInterfaceFn factory) override;
	void Disconnect() override;
	void* QueryInterface(const char* name) override;
	InitReturnVal_t Init() override;
	void Shutdown() override;
	const AppSystemInfo_t* GetDependencies() override;
	AppSystemTier_t GetTier() const override;
	void Reconnect(CreateInterfaceFn factory, const char* name) override;


	// Call this to set an explicit shader version to use 
	// Must be called before Init().
	void									SetShaderAPI( const char *pShaderAPIDLL );

	// Must be called before Init(), if you're going to call it at all...
	void				SetAdapter( int nAdapter, int nFlags ) override;

	void				ModInit() override;
	void				ModShutdown() override;

private:
	// Used to dynamically load and unload the shader api
	CreateInterfaceFn						CreateShaderAPI( const char* pShaderDLL );
	void									DestroyShaderAPI();
	
	// Method to get at interfaces supported by the SHADDERAPI
	void *									QueryShaderAPI( const char *pInterfaceName );

	// Initializes the color correction terms
	void									InitColorCorrection();

	// force the thread mode to single threaded, synchronizes with render thread if running
	void ForceSingleThreaded() override;

	void									ThreadRelease( void );	// Tell QMS to release GL
	void									ThreadAcquire( void );	// Tell QMS to acquire GL

public:
	void							SetThreadMode( MaterialThreadMode_t nextThreadMode, int nServiceThread );
	MaterialThreadMode_t			GetThreadMode();
	bool							IsRenderThreadSafe( );
	bool				AllowThreading( bool bAllow, int nServiceThread ) override;
	void							ExecuteQueued();
	void OnDebugEvent( const char *pEvent = "" ) override;

	//---------------------------------------------------------
	// Component accessors
	//---------------------------------------------------------
	const CMatLightmaps *					GetLightmaps() const;
	CMatLightmaps *							GetLightmaps();

	const CMatPaintmaps *							GetPaintmaps( void ) const;
	CMatPaintmaps *							GetPaintmaps( void );

	IMatRenderContext* GetRenderContext() override;
	static IMatRenderContext* GetRenderContext(CMaterialSystem* thisptr);
	IMatRenderContext *						CreateRenderContext( MaterialContextType_t type );
	IMatRenderContext *						SetRenderContext( IMatRenderContext * );

#ifdef _PS3
	const IMatRenderContextInternal *		GetRenderContextInternal() const;
	IMatRenderContextInternal *				GetRenderContextInternal();
#elif defined(_X360)
	const IMatRenderContextInternal *		GetRenderContextInternal() const;
	IMatRenderContextInternal *				GetRenderContextInternal();
#else
	const IMatRenderContextInternal *		GetRenderContextInternal() const;
	IMatRenderContextInternal *				GetRenderContextInternal();
#endif

	const CMaterialDict *					GetMaterialDict() const;
	CMaterialDict *							GetMaterialDict();

	void ReloadFilesInList( IFileList *pFilesToReload ) override;

public:
	//---------------------------------------------------------
	// Config management
	//---------------------------------------------------------

	// IMaterialSystem
	IMaterialSystemHardwareConfig *GetHardwareConfig( const char *pVersion, int *returnCode ) override;

	// Get the current config for this video card (as last set by control panel or the default if not)
	bool				UpdateConfig( bool bForceUpdate ) override;
	bool				OverrideConfig( const MaterialSystem_Config_t &config, bool bForceUpdate ) override;
	const MaterialSystem_Config_t &GetCurrentConfigForVideoCard() const override;

	// Gets *recommended* configuration information associated with the display card and dxsupport.
	bool GetRecommendedVideoConfig(KeyValues* keyValues) override;
	bool				GetRecommendedConfigurationInfo( int nDXLevel, KeyValues * pKeyValues ) override;

	// IShaderUtil
	MaterialSystem_Config_t &				GetConfig();

private:
	//---------------------------------

	// This is called when the config changes
	void									GenerateConfigFromConfigKeyValues( MaterialSystem_Config_t *pConfig, bool bOverwriteCommandLineValues );

	// Read/write config into convars
	void									ReadConfigFromConVars( MaterialSystem_Config_t *pConfig );
	void									WriteConfigIntoConVars( const MaterialSystem_Config_t &config );

public:
	// -----------------------------------------------------------
	// Device methods
	// -----------------------------------------------------------
	int					GetDisplayAdapterCount() const override;
	int					GetCurrentAdapter() const override;
	void				GetDisplayAdapterInfo( int adapter, MaterialAdapterInfo_t& info ) const override;
	int					GetModeCount( int adapter ) const override;
	void				GetModeInfo( int adapter, int mode, MaterialVideoMode_t& info ) const override;
	void				AddModeChangeCallBack( ModeChangeCallbackFunc_t func ) override;
	void				RemoveModeChangeCallBack( ModeChangeCallbackFunc_t func ) override;

	// Returns the mode info for the current display device
	void				GetDisplayMode( MaterialVideoMode_t& mode ) const override;
	bool				SetMode( void* hwnd, const MaterialSystem_Config_t &config ) override;

	// Reports support for a given MSAA mode
	bool									SupportsMSAAMode( int nMSAAMode );

	// Reports support for a given CSAA mode
	bool				SupportsCSAAMode( int nNumSamples, int nQualityLevel ) override;

	bool				SupportsHDRMode( HDRType_t nHDRModede ) override;

	bool									UsesSRGBCorrectBlending() const;

	// Shadow depth bias factors
	void									SetShadowDepthBiasFactors( float fShadowSlopeScaleDepthBias, float fShadowDepthBias );

	void									FlipCulling( bool bFlipCulling );

	const MaterialSystemHardwareIdentifier_t &GetVideoCardIdentifier() const;

	// Use this to spew information about the 3D layer 
	void				SpewDriverInfo() const override;

	void				GetBackBufferDimensions( int &width, int &height) const override;
	ImageFormat			GetBackBufferFormat() const override;
	const AspectRatioInfo_t& GetAspectRatioInfo() const override;


	void PushDeformation( DeformationBase_t const * );

	void PopDeformation(  );

	int GetNumActiveDeformations(  ) const;

	// -----------------------------------------------------------
	// Window methods
	// -----------------------------------------------------------
	// Creates/ destroys a child window
	bool				AddView( void* hwnd ) override;
	void				RemoveView( void* hwnd ) override;

	// Sets the view
	void				SetView( void* hwnd ) override;

	// -----------------------------------------------------------
	// Control flow
	// -----------------------------------------------------------
	void				BeginFrame( float frameTime ) override;
	void EndFrame() override;
	static int64 EndFrame(CMaterialSystem* thisptr);
	bool IsInFrame() const override;
	void				Flush( bool flushHardware = false ) override;
	void				SwapBuffers( ) override;
	unsigned int GetCurrentFrameCount() override;

	// Flushes managed textures from the texture cacher
	void				EvictManagedResources() override;

	void ReleaseResources() override;
	void ReacquireResources() override;

	// Recomputes a state snapshot
	void RecomputeAllStateSnapshots() override;

	void									NoteAnisotropicLevel( int currentLevel );

	// -----------------------------------------------------------
	// Device loss/restore
	// -----------------------------------------------------------
	// Installs a function to be called when we need to release vertex buffers
	void				AddReleaseFunc( MaterialBufferReleaseFunc_t func ) override;
	void				RemoveReleaseFunc( MaterialBufferReleaseFunc_t func ) override;

	// Installs a function to be called when we need to restore vertex buffers
	void				AddRestoreFunc( MaterialBufferRestoreFunc_t func ) override;
	void				RemoveRestoreFunc( MaterialBufferRestoreFunc_t func ) override;

	// Called by the shader API when it's just about to lose video memory
	void									ReleaseShaderObjects( int nChangeFlags );
	void									RestoreShaderObjects( CreateInterfaceFn shaderFactory, int nChangeFlags = 0 );

	// Installs a function to be called when we need to delete objects at the end of the render frame
	void							AddEndFrameCleanupFunc( EndFrameCleanupFunc_t func );
	void							RemoveEndFrameCleanupFunc( EndFrameCleanupFunc_t func );

	// Gets called when the level is shuts down, will call the registered callback
	void OnLevelShutdown() override;
	static int64 OnLevelShutdown(CMaterialSystem* thisptr);
	// Installs a function to be called when the level is shuts down
	bool AddOnLevelShutdownFunc(void (*callback)(void*), void* userData) override;
	bool RemoveOnLevelShutdownFunc(void (*callback)(void*), void* userData) override;

	// Installs a function to be called when we need to perform operation before next rendering context is started
	void							AddEndFramePriorToNextContextFunc( EndFramePriorToNextContextFunc_t func );
	void							RemoveEndFramePriorToNextContextFunc( EndFramePriorToNextContextFunc_t func );

	void OnLevelLoadingComplete() override;

	// Release temporary HW memory...
	void				ResetTempHWMemory( bool bExitingLevel = false ) override;

	// For dealing with device lost in cases where SwapBuffers isn't called all the time (Hammer)
	void				HandleDeviceLost() override;


	// -----------------------------------------------------------
	// Shaders
	// -----------------------------------------------------------
	int					ShaderCount() const override;
	int					GetShaders( int nFirstShader, int nMaxCount, IShader **ppShaderList ) const override;
	int										ShaderFlagCount() const;
	const char *		ShaderFlagName( int nIndex ) const override;
	void				GetShaderFallback( const char *pShaderName, char *pFallbackShader, int nFallbackLength ) override;

	// -----------------------------------------------------------
	// Material proxies
	// -----------------------------------------------------------
	IMaterialProxyFactory *GetMaterialProxyFactory() override;
	void				SetMaterialProxyFactory( IMaterialProxyFactory* pFactory ) override;

	IClientMaterialSystem*					GetClientMaterialSystemInterface();

	// -----------------------------------------------------------
	// Refresh the spinner on load screens
	// -----------------------------------------------------------
	void RefreshFrontBufferNonInteractive() override;
	uint32 GetFrameTimestamps( ApplicationPerformanceCountersInfo_t &apci, ApplicationInstantCountersInfo_t & aici );

	bool CanDownloadTextures() const override;

	// -----------------------------------------------------------
	// Editor mode
	// -----------------------------------------------------------
	bool									InEditorMode() const;

	// Used to enable editor materials. Must be called before Init.
	void				EnableEditorMaterials() override;
	void EnableGBuffers() override;


	// Can we use editor materials?
	bool                        CanUseEditorMaterials( void ) const;

	int                         GetConfigurationFlags( void ) const;


	// -----------------------------------------------------------
	// Stub mode mode
	// -----------------------------------------------------------
	void				SetInStubMode( bool bInStubMode ) override;
	bool									IsInStubMode();


	//---------------------------------------------------------
	// Image formats
	//---------------------------------------------------------
	ImageFormatInfo_t const&				ImageFormatInfo( ImageFormat fmt) const;
	
	int										GetMemRequired( int width, int height, int depth, ImageFormat format, bool mipmap );

	bool									ConvertImageFormat( unsigned char *src, enum ImageFormat srcImageFormat,
																unsigned char *dst, enum ImageFormat dstImageFormat, 
																int width, int height, int srcStride = 0, int dstStride = 0 );


	//---------------------------------------------------------
	// Debug support
	//---------------------------------------------------------
	void									CreateDebugMaterials();
	void									CleanUpDebugMaterials();
	void									CleanUpErrorMaterial();

	void				DebugPrintUsedMaterials( const char *pSearchSubString, bool bVerbose ) override;
	void				DebugPrintUsedTextures( void ) override;

	void				ToggleSuppressMaterial( char const* pMaterialName ) override;
	void				ToggleDebugMaterial( char const* pMaterialName ) override;


	//---------------------------------------------------------
	// Misc features
	//---------------------------------------------------------

	//returns whether fast clipping is being used or not - needed to be exposed for better per-object clip behavior
	bool				UsingFastClipping( void ) override;

	int										StencilBufferBits();


	//---------------------------------------------------------
	// Standard material and textures
	//---------------------------------------------------------
	void									AllocateStandardTextures();
	void									ReleaseStandardTextures();

	IMaterialInternal *						GetDrawFlatMaterial();
	IMaterialInternal *						GetBufferClearObeyStencil( int i );
	IMaterialInternal *						GetReloadZcullMaterial();
	IMaterialInternal *						GetRenderTargetBlitMaterial();

	ShaderAPITextureHandle_t				GetFullbrightLightmapTextureHandle() const;
	ShaderAPITextureHandle_t				GetFullbrightBumpedLightmapTextureHandle() const;
	ShaderAPITextureHandle_t				GetBlackTextureHandle() const;
	ShaderAPITextureHandle_t				GetBlackAlphaZeroTextureHandle() const;
	ShaderAPITextureHandle_t				GetFlatNormalTextureHandle() const;
	ShaderAPITextureHandle_t				GetFlatSSBumpTextureHandle() const;
	ShaderAPITextureHandle_t				GetGreyTextureHandle() const;
	ShaderAPITextureHandle_t				GetGreyAlphaZeroTextureHandle() const;
	ShaderAPITextureHandle_t				GetWhiteTextureHandle() const;
	ShaderAPITextureHandle_t				GetLinearToGammaTableTextureHandle() const;
	ShaderAPITextureHandle_t				GetLinearToGammaIdentityTableTextureHandle() const;
	ShaderAPITextureHandle_t				GetMaxDepthTextureHandle() const;

	//---------------------------------------------------------
	// Material and texture management
	//---------------------------------------------------------
	void UncacheAllMaterials() override;
	static void UncacheAllMaterials(CMaterialSystem* thisptr);
	void UncacheUnusedMaterials(bool recomputeStateSnapshots = false) override;
	void				CacheUsedMaterials( ) override;
	void ReloadTextures(bool restoreVPKErroredTexturesOnly, void (*progress)()) override;
	void				ReloadMaterials( const char *pSubString = NULL ) override;

	// Create new materials
	IMaterial* CreateMaterial(const char* name, const char* textureGroup, KeyValues* keyValues) override;
	IMaterial* FindMaterial(const char* name, const char* textureGroup, int context, bool complain = true, const char* prefix = nullptr) override;
	IMaterial* FindProceduralMaterial(const char* name, const char* textureGroup, int context, KeyValues* keyValues = nullptr) override;
	const char *GetForcedTextureLoadPathID() override;

	bool									LoadKeyValuesFromVMTFile( KeyValues &vmtKeyValues, const char *pMaterialName, bool bUsesUNCFilename  );

	//---------------------------------

	MaterialHandle_t	FirstMaterial() const override;
	MaterialHandle_t	NextMaterial( MaterialHandle_t h ) const override;
	MaterialHandle_t	InvalidMaterial() const override;
	IMaterial*			GetMaterial( MaterialHandle_t h ) const override;
	IMaterialInternal * GetMaterialInternal( MaterialHandle_t ) const;
	int					GetNumMaterials( ) const override;
	void AddMaterialToMaterialList( IMaterialInternal *pMaterial ) override;
	void RemoveMaterial( IMaterialInternal *pMaterial ) override;
	void RemoveMaterialSubRect( IMaterialInternal *pMaterial ) override;

	//---------------------------------

	ITexture *			FindTexture( char const* pTextureName, const char *pTextureGroupName, bool complain = true, int nAdditionalCreationFlags = 0  ) override;

	bool				IsTextureLoaded( char const* pTextureName ) const override;
	bool									GetTextureInformation( char const *szTextureName, MaterialTextureInfo_t &info ) const;

	void				AddTextureAlias( const char *pAlias, const char *pRealName ) override;
	void				RemoveTextureAlias( const char *pAlias ) override;

	void				SetExcludedTextures( const char *pScriptName ) override;
	void				UpdateExcludedTextures( void ) override;
	void									ClearForceExcludes( void );

	// Creates a procedural texture
	ITexture* CreateProceduralTexture(const char* name, int width, int height, ImageFormat format, int flags, TextureGroup_t textureGroup) override;

	ICustomMaterialManager			*GetCustomMaterialManager();
	ICompositeTextureGenerator		*GetCompositeTextureGenerator();

#if defined( _X360 )

	// Create a texture for displaying gamerpics.
	// This function allocates the texture in the correct gamerpic format, but it does not fill in the gamerpic data.
	ITexture *						CreateGamerpicTexture( const char *pTextureName,
																   const char *pTextureGroupName,
																   int nFlags );

	// Update the given texture with the player gamerpic for the local player at the given index.
	// Note: this texture must be the correct size and format. Use CreateGamerpicTexture.
	bool							UpdateLocalGamerpicTexture( ITexture *pTexture, DWORD userIndex );

	// Update the given texture with a remote player's gamerpic.
	// Note: this texture must be the correct size and format. Use CreateGamerpicTexture.
	bool							UpdateRemoteGamerpicTexture( ITexture *pTexture, XUID xuid );

#endif // _X360

	//
	// Render targets
	//
	void									BeginRenderTargetAllocation();
	void				EndRenderTargetAllocation() override;

	void FinishRenderTargetAllocation( void );
	
	void ReEnableRenderTargetAllocation_IRealizeIfICallThisAllTexturesWillBeUnloadedAndLoadTimeWillSufferHorribly( void );


	// Creates a texture for use as a render target
	ITexture *								CreateRenderTargetTexture( int w, 
																		int h, 
																		RenderTargetSizeMode_t sizeMode,	// Controls how size is generated (and regenerated on video mode change).
																		ImageFormat	format,
																		MaterialRenderTargetDepth_t depth = MATERIAL_RT_DEPTH_SHARED );

	ITexture* CreateNamedRenderTargetTextureEx(const char* name, int width, int height, RenderTargetSizeMode_t sizeMode, ImageFormat format, MaterialRenderTargetDepth_t depth, unsigned int textureFlags, unsigned int renderTargetFlags) override;

	ITexture *								CreateNamedRenderTargetTexture( const char *pRTName, 
																			int w, 
																			int h, 
																			RenderTargetSizeMode_t sizeMode,	// Controls how size is generated (and regenerated on video mode change).
																			ImageFormat format, 
																			MaterialRenderTargetDepth_t depth = MATERIAL_RT_DEPTH_SHARED, 
																			bool bClampTexCoords = true, 
																			bool bAutoMipMap = false );

	ITexture *								CreateNamedRenderTargetTextureEx2( const char *pRTName,				// Pass in NULL here for an unnamed render target.
																				int w, 
																				int h, 
																				RenderTargetSizeMode_t sizeMode,	// Controls how size is generated (and regenerated on video mode change).
																				ImageFormat format, 
																				MaterialRenderTargetDepth_t depth = MATERIAL_RT_DEPTH_SHARED, 
																				unsigned int textureFlags = TEXTUREFLAGS_CLAMPS | TEXTUREFLAGS_CLAMPT,
																				unsigned int renderTargetFlags = 0 );

	ITexture *								CreateNamedMultiRenderTargetTexture( const char *pRTName,				// Pass in NULL here for an unnamed render target.
																					int w, 
																					int h, 
																					RenderTargetSizeMode_t sizeMode,	// Controls how size is generated (and regenerated on video mode change).
																					ImageFormat format, 
																					MaterialRenderTargetDepth_t depth = MATERIAL_RT_DEPTH_SHARED, 
																					unsigned int textureFlags = TEXTUREFLAGS_CLAMPS | TEXTUREFLAGS_CLAMPT,
																					unsigned int renderTargetFlags = 0 );


	// -----------------------------------------------------------
	
	bool									OnDrawMesh( IMesh *pMesh, int firstIndex, int numIndices );
	bool									OnDrawMesh( IMesh *pMesh, CPrimList *pLists, int nLists );
	bool									OnDrawMeshModulated( IMesh *pMesh, const Vector4D &diffuseModulation, int firstIndex, int numIndices );
	bool OnSetFlexMesh( IMesh *, IMesh *, int );
	bool OnSetColorMesh( IMesh *, IMesh *, int );
	bool OnSetPrimitiveType( IMesh *, MaterialPrimitiveType_t );
	void SyncMatrices(  );
	void SyncMatrix( MaterialMatrixMode_t );
	void									OnThreadEvent( uint32 threadEvent );
	ShaderAPITextureHandle_t GetLightmapTexture( ShaderAPITextureHandle_t );
	ShaderAPITextureHandle_t GetPaintmapTexture( ShaderAPITextureHandle_t );


	// -----------------------------------------------------------
	// Lightmaps delegates
	// -----------------------------------------------------------
	void				BeginLightmapAllocation( ) override;

	void EndLightmapAllocation(const unsigned char* initialData, const unsigned char* initialRealTimeLightData) override;

	void CleanupLightmaps() override;

	int AllocateLightmap( int, int, LightmapOffset_t, IMaterial * );
	int AllocateWhiteLightmap( IMaterial * );
	int AllocateDynamicLightmap( LightmapOffset_t, int *, int );
	void									UpdateLightmap( int, LightmapOffset_t, LightmapOffset_t, float *, float *, float *, float * );
	int GetNumSortIDs(  );
	void GetSortInfo( MaterialSystem_SortInfo_t * );
	void				GetLightmapPageSize( int lightmap, int *width, int *height ) const override;
	void ResetMaterialLightmapPageInfo(  );
	int GetNumLightmapPages() const override;
	int GetLightmapWidth( int lightmap ) const override;
	int GetLightmapHeight( int lightmap ) const override;
	void				BeginUpdateLightmaps( void ) override;
	void				EndUpdateLightmaps( void ) override;


	// -----------------------------------------------------------
	// Paint map delegates
	// -----------------------------------------------------------
	void RegisterPaintmapDataManager( IPaintmapDataManager * );
	void BeginUpdatePaintmaps(  );
	void EndUpdatePaintmaps(  );
	void UpdatePaintmap( int paintmap, BYTE* pPaintData, int numRects, Rect_t* pRects );

	// -----------------------------------------------------------
	// Stereo
	// -----------------------------------------------------------
	bool IsStereoSupported() override;
	bool IsStereoActiveThisFrame() const override;
	void NVStereoUpdate() override;


	// -----------------------------------------------------------
	// Render context delegates
	// -----------------------------------------------------------

	// IMaterialSystem
	void				ClearBuffers( bool bClearColor, bool bClearDepth, bool bClearStencil = false ) override;

	// IMaterialSystemInternal
	IMaterial* GetCurrentMaterial() override;
	int GetLightmapPage( void ) override;
	ITexture *GetLocalCubemap( void ) override;
	void ForceDepthFuncEquals( bool );
	MaterialHeightClipMode_t GetHeightClipMode(  );
	bool InFlashlightMode(  ) const;
	bool IsRenderingPaint(  ) const;
	bool IsCascadedShadowMapping() const override;

	// IShaderUtil
	void BindStandardTexture( Sampler_t, TextureBindFlags_t, StandardTextureId_t );

	ShaderAPITextureHandle_t GetStandardTexture( StandardTextureId_t );

	void BindStandardVertexTexture( VertexTextureSampler_t, StandardTextureId_t );
	void GetLightmapDimensions( int *, int * );
	void GetStandardTextureDimensions( int *, int *, StandardTextureId_t );
	float GetSubDHeight(  );

	MorphFormat_t GetBoundMorphFormat(  );
	ITexture * GetRenderTargetEx( int );
	void DrawClearBufferQuad( unsigned char, unsigned char, unsigned char, unsigned char, bool, bool, bool );
#if defined( _PS3 )
	void DrawReloadZcullQuad(  );
#endif // _PS3
	int MaxHWMorphBatchCount(  ) const;
	void GetCurrentColorCorrection( ShaderColorCorrectionInfo_t* );
	ShaderAPITextureHandle_t		GetShaderAPITextureBindHandle( ITexture *pTexture, int nFrameVar, int nTextureChannel = 0 );

#if defined( _X360 )
	void									ListUsedMaterials();
	HXUIFONT								OpenTrueTypeFont( const char *pFontname, int tall, int style );
	void									CloseTrueTypeFont( HXUIFONT hFont );
	bool									GetTrueTypeFontMetrics( HXUIFONT hFont, wchar_t wchFirst, wchar_t wchLast, XUIFontMetrics *pFontMetrics, XUICharMetrics *pCharMetrics );
	// Render a sequence of characters and extract the data into a buffer
	// For each character, provide the width+height of the font texture subrect,
	// an offset to apply when rendering the glyph, and an offset into a buffer to receive the RGBA data
	bool									GetTrueTypeGlyphs( HXUIFONT hFont, int numChars, wchar_t *pWch, int *pOffsetX, int *pOffsetY, int *pWidth, int *pHeight, unsigned char *pRGBA, int *pOffset );
	void									ReadBackBuffer( Rect_t *pSrcRect, Rect_t *pDstRect, unsigned char *pData, ImageFormat dstFormat, int nDstStride );
	void									PersistDisplay();
	void									*GetD3DDevice();
	bool									OwnGPUResources( bool bEnable );
#elif defined( _PS3 )
	void									ListUsedMaterials();
	HPS3FONT						OpenTrueTypeFont( const char *pFontname, int tall, int style );
	void							CloseTrueTypeFont( HPS3FONT hFont );
	bool							GetTrueTypeFontMetrics( HPS3FONT hFont, int nFallbackTall, wchar_t wchFirst, wchar_t wchLast, CPS3FontMetrics *pFontMetrics, CPS3CharMetrics *pCharMetrics );
	// Render a sequence of characters and extract the data into a buffer
	// For each character, provide the width+height of the font texture subrect,
	// an offset to apply when rendering the glyph, and an offset into a buffer to receive the RGBA data
	bool							GetTrueTypeGlyphs( HPS3FONT hFont, int nFallbackTall, int numChars, wchar_t *pWch, int *pOffsetX, int *pOffsetY, int *pWidth, int *pHeight, unsigned char *pRGBA, int *pRGBAOffset );
	void TransmitScreenshotToVX();
	void CompactRsxLocalMemory( char const *szReason );
	void SetFlipPresentFrequency( int nNumVBlanks );

	static  void RunQMS(void* cmat, void* ptr);

#endif
	void SpinPresent( uint nFrames );

	MaterialLock_t		Lock() override;
	void Unlock(MaterialLock_t lock) override;
	CMatCallQueue *							GetRenderCallQueue();
	unsigned int GetRenderThreadId() const override;
	void UnbindMaterial( IMaterial *pMaterial ) override;

	void				CompactMemory() override;

	// Get stats on GPU memory usage
	void							GetGPUMemoryStats( GPUMemoryStats &stats );

	bool									IsLevelLoadingComplete() const;

	void									OnAsyncTextureDataComplete( AsyncTextureContext_t *pContext, void *pData, int nNumReadBytes, AsyncTextureLoadError_t loadError );

	// -----------------------------------------------------------
private:
	void DebugPrintUsedMaterials( const CCommand &args );
	void DebugPrintUsedMaterialsVerbose( const CCommand &args );
	void DebugPrintUsedTextures( const CCommand &args );
	void ReloadAllMaterials( const CCommand &args );
	void ReloadMaterials( const CCommand &args );
	void ReloadTextures( const CCommand &args );
	void DebugPrintAspectRatioInfo( const CCommand &args );

#if defined( _X360 ) || defined(_PS3)
	void ListUsedMaterials( const CCommand &args );
#endif

	friend void* InstantiateMaterialSystemV76Interface();

	void ThreadExecuteQueuedContext( CMatQueuedRenderContext *pContext );

	IThreadPool * CreateMatQueueThreadPool();
	void DestroyMatQueueThreadPool();

#if defined( DX_TO_GL_ABSTRACTION ) && !defined( _GAMECONSOLE )
	void									DoStartupShaderPreloading( void );
#endif
	
	void									ServiceAsyncTextureLoads();
	void									ServiceEndFramePriorToNextContext();

	//---------------------------------
	// Callback methods for releasing + restoring video memory
	class COnLevelShutdownFunc
	{
	public:
		COnLevelShutdownFunc( OnLevelShutdownFunc_t func, void * pUserData )
			:
			m_Func(func),
			m_pUserData(pUserData)
		{
			// Do nothing... Is there a CUtlPair class or something like that? 
		}
		bool operator==(const COnLevelShutdownFunc & other) const
		{
			return ( (m_Func == other.m_Func) && (m_pUserData == other.m_pUserData) );
		}
		OnLevelShutdownFunc_t	m_Func;
		void *					m_pUserData;
	};

	//---------------------------------
	// Shared materials used for debugging....
	//---------------------------------

	enum BufferClearType_t //bClearColor + ( bClearAlpha << 1 ) + ( bClearDepth << 2 )
	{
		BUFFER_CLEAR_NONE,
		BUFFER_CLEAR_COLOR,
		BUFFER_CLEAR_ALPHA,
		BUFFER_CLEAR_COLOR_AND_ALPHA,
		BUFFER_CLEAR_DEPTH,
		BUFFER_CLEAR_COLOR_AND_DEPTH,
		BUFFER_CLEAR_ALPHA_AND_DEPTH,
		BUFFER_CLEAR_COLOR_AND_ALPHA_AND_DEPTH,

		BUFFER_CLEAR_TYPE_COUNT
	};


#if defined(_PS3)	// some PS3-specific font info (hey, it was either do this or have a pointer to a pimpl struct)
	void InitializePS3Fonts();
	enum { kPS3_DEFAULT_MAX_USER_FONTS = 256 };
public:
	bool PS3InitFontLibrary( unsigned fontFileCacheSizeInBytes, unsigned maxNumFonts );
	void PS3DumpFontLibrary();
	void *PS3GetFontLibPtr();

protected:
#else
	inline void InitializePS3Fonts(){};
#endif
	public:
	void ResetMaterialLoadTime() override;
	double GetMaterialLoadTime() const override;
	void ResetTextureLoadTime() override;
	void AddTextureLoadTime(double seconds) override;
	double GetTextureLoadTime() const override;
	void OnAppActivate() override;
	void OnAppDeactivate() override;
	_RTL_CRITICAL_SECTION** GetMaterialReloadMutex() override;
	CreateInterfaceFn MaterialSystem_Init(MaterialSystemRenderApi renderAPI, IMaterialProxyFactory* proxyFactory, CreateInterfaceFn fileSystemFactory, CreateInterfaceFn cvarFactory) override;
	void RegisterModelMaterials(uint64 modelKey, IMaterial** materials, unsigned int count) override;
	void UnregisterModelMaterials(uint64 modelKey) override;
	void InitRenderAPI(MaterialSystemRenderApi renderAPI) override;
	bool IsSingleThreaded() const override;
	void RT_ConnectAPI(RTAPI* api) override;
	bool HasRenderThread() const override;
	void WaitForMessagePump() override;
	void HandleResize(unsigned int width, unsigned int height, bool minimized) override;
	void HandleAppActivate(bool active) override;
	bool GetNextAvailableAAMode(int* nextMode, MaterialSystem_AA_Mode_t* mode, char* uiString, unsigned int length) override;
	bool SupportsAAMode(MaterialSystem_AA_Mode_t mode) override;
	void SetUIEnabled(bool enabled) override;
	void SetViewRenderingEnabled(bool enabled) override;
	void SetOverlayViewsEnabled(bool enabled) override;
	void SetInputEnabled(bool enabled) override;
	void SetInputSuppressed(bool suppressed) override;
	void SetOverlayInputEnabled(bool enabled) override;
	void SetPreShutdownCallback(void (*callback)()) override;
	void SetPostShutdownCallback(void (*callback)()) override;
	void SetUpdateCallback(void (*callback)()) override;
	void SetFocusedView(int viewId) override;
	int GetFocusedViewId() const override;
	std::shared_ptr<UIGTViewSet_t> GetFocusedView() override;
	std::shared_ptr<UIGTViewSet_t> GetView(int viewId) override;
	void QueueView(std::shared_ptr<UIGTViewSet_t> view) override;
	void DestroyView(int viewId) override;
	void QueueGroupedView(std::shared_ptr<UIGTViewSet_t> view) override;
	void RemoveGroupedView(std::shared_ptr<UIGTViewSet_t> view) override;
	void OnViewSizeChanged(Coherent::UIGT::View* view) override;
	void UpdateUIGT() override;
	LRESULT UIGTWndProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) override;
	void ShutdownUIGT() override;
	ITexture* FindTextureFromBuffer(const char* name, const char* textureGroup, bool complain, int flags, CUtlBuffer* buffer, bool replaceFailed) override;
	void ResetForNewLevel() override;
	void UnloadUnusedMaterials(bool recomputeStateSnapshots = false) override;
	void SuppressTextureLoading(bool suppress) override;
	IMaterial* FindMaterialWithPathID(const char* name, const char* pathID, const char* textureGroup, int context, bool complain = true, const char* prefix = nullptr) override;
	bool				IsMaterialLoaded( char const* pMaterialName ) override;
	ITexture* FindLoadedTexture(const char* name) override;
	ITexture* CreateProceduralTextureArray(const char* name, int width, int height, int depth, ImageFormat format, int flags, TextureGroup_t textureGroup) override;
	ITexture* CreateNamedRenderTargetTextureArray(const char* name, int width, int height, int count, RenderTargetSizeMode_t sizeMode, ImageFormat format, MaterialRenderTargetDepth_t depth, unsigned int textureFlags, unsigned int renderTargetFlags) override;
	unsigned short* GetWorldDynamicIndices() override;
	void ToggleWorldDynamicIndices() override;
	void CreateLightmapPages(unsigned int count, const unsigned short (*sizes)[2], const unsigned char* types, bool fromVPK) override;
	void RenderBlankFrames(unsigned int count) override;
	MaterialSystemDebugState_t& GetMaterialDebugState() override;
	bool				SupportsShadowDepthTextures( void ) override;
	ImageFormat			GetShadowDepthTextureFormat() override;
	bool				SupportsFetch4( void ) override;
	unsigned int CalculateTextureMemorySize(unsigned int width, unsigned int height, unsigned int depth, ImageFormat format, unsigned int mipLevels, unsigned int copies, bool cubemap) override;
	void SetCloudMaskTextureName(const char* textureName) override;
	void SetCloudMaskMatrix(const VMatrix& matrix) override;
	void ClearStandardWorldTextures() override;
	bool GetTextureStreamingPolicy(const char* textureName, int* policy) override;
	void RecreateStandardRenderTargets() override;
	bool CanDirectBindFramebuffer() const override;
	bool IsAsyncTextureLoadSupported() const override;
	void QueueAsyncTextureLoad(const void* data, int size, int flags, void* context) override;
	unsigned char GetVertexFormatSignature(uint64 vertexFormat) override;
	void ApplyCursorTransform(int& x, int& y) override;
	void UpdateNetworkStats(float bandwidthUp, float bandwidthDown) override;
	void UpdateSnapshotStats(int serverSnapshots, int clientSnapshots, unsigned int flags) override;
	void PushMapMetricsToBeDisplayed(unsigned int drawCalls, unsigned int drawCallsBudget, unsigned int triangles, unsigned int trianglesBudget, unsigned int pvs, unsigned int pvsBudget, unsigned int pvsAll, unsigned int pvsAllBudget, unsigned int visibleProps, unsigned int visiblePropsBudget, unsigned int ringBuffer, unsigned int ringBufferBudget, float alphaDrawing, float alphaDrawingBudget, float particleSim, float particleSimBudget, float csmRender, float csmRenderBudget) override;
	void GetMapMetrics(MapMetrics_s* metrics) override;
	void SetPhaseShiftPostFX(const PostFXPhaseShift_t* settings) override;
	void SetLCDPostFX(const LCDScreenEffect* settings) override;
	void SetRenderThreadId( unsigned int nThreadId ) override;
	protected:
	CMaterialSystem() = delete;
	CMaterialSystem(const CMaterialSystem&) = delete;
	CMaterialSystem& operator=(const CMaterialSystem&) = delete;
	~CMaterialSystem();
};
static_assert(sizeof(IMaterialSystem) == 8);
static_assert(sizeof(IMaterialSystemInternal) == 8);
static_assert(sizeof(IGfxUtil) == 8);


//-----------------------------------------------------------------------------



//-----------------------------------------------------------------------------

inline CMemory g_pRenderThreadWorkerCheck;
#endif // CMATERIALSYSTEM_H
