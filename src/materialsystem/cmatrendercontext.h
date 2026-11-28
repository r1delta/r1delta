//========== Copyright (c) 2005, Valve Corporation, All rights reserved. ========
//
// Purpose:
//
//=============================================================================

#ifndef CMATERIALRENDERSTATE_H
#define CMATERIALRENDERSTATE_H

#if defined( _WIN32 )
#pragma once
#endif

#include "cmatrendercontextbase.h"
#include "materialsystem/imorph.h"
#include "tier1/delegates.h"
#include "tier1/utlstack.h"
#include "bitvec.h"
#include "materialsystem/imaterialsystem.h"
#include "materialsystem/ishaderapi.h"
#include "imaterialinternal.h"
#include "imatrendercontextinternal.h"
#include "materialsystem/MaterialSystemUtil.h"
#include "tier1/memstack.h"



//-----------------------------------------------------------------------------
// Forward declarations
//-----------------------------------------------------------------------------
class ITextureInternal;
class CMaterialSystem;
class CMatLightmaps;
class CMatPaintmaps;
class IMorphMgrRenderContext;
class CMatCallQueue;


//-----------------------------------------------------------------------------
// Render targets
//-----------------------------------------------------------------------------
#if !defined( _X360 ) && !defined( _PS3 )
#define MAX_RENDER_TARGETS 4
#else
#define MAX_RENDER_TARGETS 1
#endif


//-----------------------------------------------------------------------------
//
//-----------------------------------------------------------------------------

//-----------------------------------------------------------------------------
//
//-----------------------------------------------------------------------------
#if defined( _PS3 ) || defined( _OSX )
#define g_pShaderAPI ShaderAPI()
#endif

class CMatRenderContext : public CMatRenderContextBase
{
	typedef CMatRenderContextBase BaseClass;

public:

	InitReturnVal_t							Init( CMaterialSystem *pMaterialSystem );
	void									Shutdown();

	void BeginRender() override;
	void EndRender() override;

	void Flush(bool flushHardware) override;

	void SwapBuffers() override;

	void									OnReleaseShaderObjects();

	void EvictManagedResources() override;

	// Set the current texture that is a copy of the framebuffer.
	void SetFrameBufferCopyTexture(ITexture* texture, int textureIndex) override;

	IMesh *									CreateStaticMesh( VertexFormat_t vertexFormat, const char *pTextureBudgetGroup, IMaterial * pMaterial = NULL, VertexStreamSpec_t *pStreamSpec = NULL );
	void DestroyStaticMesh( IMesh * );
	IMesh *									GetDynamicMesh( bool buffered, IMesh* pVertexOverride = 0, IMesh* pIndexOverride = 0, IMaterial *pAutoBind = 0 );
	IMesh*							GetDynamicMeshEx( VertexFormat_t vertexFormat, bool bBuffered = true, IMesh* pVertexOverride = 0, IMesh* pIndexOverride = 0, IMaterial *pAutoBind = 0 );
	IMesh * GetFlexMesh(  );

// ------------ New Vertex/Index Buffer interface ----------------------------
	bool CreateStaticVertexBuffer(VertexStreamIndex_t stream, unsigned int count, unsigned int vertexSize, uint64 format, const void* data, TextureGroup_t group, VertexBufferRef_t* buffer) override;

	bool CreateStaticIndexBuffer(unsigned int count, const unsigned short* data, TextureGroup_t group, IndexBufferRef_t* buffer) override;

	void DestroyVertexBuffer( IVertexBuffer * );
	void DestroyIndexBuffer( IIndexBuffer * );
	IVertexBuffer * GetDynamicVertexBuffer( int, VertexFormat_t, bool );
	IIndexBuffer * GetDynamicIndexBuffer(  );
	void BindVertexBuffer( int, IVertexBuffer *, int, int, int, VertexFormat_t, int );
	void BindIndexBuffer( IIndexBuffer *, int );
	void Draw( MaterialPrimitiveType_t, int, int );
// ------------ End ----------------------------

	void BindLocalCubemap(ITexture* texture) override;
	ITexture *								GetLocalCubemap( void );
	void SetRenderTargetEx(int renderTargetID, ITexture* texture, bool resetViewport, unsigned int slice) override;
	void GetRenderTargetDimensions(int& width, int& height) const override;

	// matrix api
	void									MatrixMode( MaterialMatrixMode_t);
	void									PushMatrix();
	void PopMatrix(MaterialMatrixMode_t mode) override;
	void									LoadMatrix( const VMatrix& matrix );
	void									LoadMatrix( const matrix3x4_t& matrix );
	void									MultMatrix( const VMatrix& matrix );
	void									MultMatrixLocal( const VMatrix& matrix );
	void									MultMatrix( const matrix3x4_t& matrix );
	void									MultMatrixLocal( const matrix3x4_t& matrix );
	void									GetMatrix( MaterialMatrixMode_t matrixMode, VMatrix *pMatrix );
	void									GetMatrix( MaterialMatrixMode_t matrixMode, matrix3x4_t *pMatrix );
	void LoadIdentity(MaterialMatrixMode_t mode) override;
	void									Ortho( double, double, double, double, double, double);
	void									PerspectiveX( double, double, double, double);
	void									PerspectiveOffCenterX( double, double, double, double, double, double, double, double );
	void									PickMatrix( int, int, int, int);
	void									Rotate( float, float, float, float);
	void									Translate( float, float, float);
	void									Scale( float, float, float);
	// end matrix api

	void									SyncMatrices();
	void									SyncMatrix( MaterialMatrixMode_t );
	bool									TestMatrixSync( MaterialMatrixMode_t );
	void									ForceSyncMatrix( MaterialMatrixMode_t );
	unsigned short GetLightmapTexture(int page, int layer) override;
	unsigned short GetPaintmapTexture(int page) override;

	// Allows us to override the depth buffer setting of a material
	void OverrideDepthEnable(bool enable, bool depthWriteEnable, bool depthTestEnable) override;
	void OverrideAlphaWriteEnable(bool overrideEnable, bool alphaWriteEnable) override;
	void OverrideColorWriteEnable(bool overrideEnable, bool colorWriteEnable) override;

	// FIXME: This is a hack required for NVidia/XBox, can they fix in drivers?
	void DrawScreenSpaceQuad(IMaterial* material) override;

	int										CompareMaterialCombos( IMaterial *pMaterial1, IMaterial *pMaterial2, int lightMapID1, int lightMapID2 );

	void Bind(IMaterial* material, void* proxyData) override;
	void BindLightmapPage(int lightmapPageID) override;
	void									BindPaintTexture( ITexture *pTexture );

	void SetLights( int, const LightDesc_t * );
	void SetLightingOrigin(Vector origin) override;

	void SetAmbientLightCube( LightCube_t );
	void DisableAllLocalLights() override;
	void SetLightingState(const MaterialLightingState_t& state) override;

	void CopyRenderTargetToTexture(ITexture* texture) override;

	void ClearBuffers(bool clearColor, bool clearDepth, bool clearStencil) override;
	void ClearColor3ub(unsigned char red, unsigned char green, unsigned char blue) override;
	void ClearColor4ub(unsigned char red, unsigned char green, unsigned char blue, unsigned char alpha) override;
	void ClearBuffersObeyStencil( bool, bool );
	void ClearBuffersObeyStencilEx(bool clearColor, bool clearAlpha, bool clearDepth) override;
	void PerformFullScreenStencilOperation() override;

	// read to a unsigned char rgb image.
	void ReadPixels(int x, int y, int width, int height, unsigned char* data, ImageFormat format) override;
	void ReadPixelsAsync( int, int, int, int, unsigned char *, ImageFormat );
	void ReadPixelsAsync( int, int, int, int, unsigned char *, ImageFormat, ITexture * );
	void ReadPixelsAsync( int, int, int, int, unsigned char *, ImageFormat, ITexture *, CThreadEvent * );
	void ReadPixelsAsyncGetResult( int, int, int, int, unsigned char *, ImageFormat );
	void ReadPixelsAsyncGetResult( int, int, int, int, unsigned char *, ImageFormat, CThreadEvent * );
	void ReadPixelsAndStretch(Rect_t* source, Rect_t* destination, unsigned char* buffer, ImageFormat format, int destinationStride) override;

	// Gets/sets viewport
	void Viewport(int x, int y, int width, int height) override;
	void GetViewport(int& x, int& y, int& width, int& height) const override;
	void DepthRange(float zNear, float zFar) override;

	// Selection mode methods
	int SelectionMode(bool selectionMode) override;
	void SelectionBuffer(unsigned int* buffer, int size) override;
	void ClearSelectionNames() override;
	void LoadSelectionName(int name) override;
	void PushSelectionName(int name) override;
	void PopSelectionName() override;

	// Sets the cull mode
	void CullMode(MaterialCullMode_t mode) override;
	void FlipCullMode() override;

	void BeginGeneratingCSMs(  );
	void EndGeneratingCSMs(  );
	void PerpareForCascadeDraw( int, float, float );

	// Sets the number of bones for skinning
	void SetNumBoneWeights(int weights) override;

	void									LoadBoneMatrix( int boneIndex, const matrix3x4_t& matrix );
	void SetFlexWeights( int, int, const MorphWeight_t* );

	// Fog-related methods
	void									FogMode( MaterialFogMode_t fogMode );
	void FogStart( float );
	void FogEnd( float );
	void SetFogZ( float );
	void									FogColor3f( float r, float g, float b );
	void									FogColor3fv( const float* rgb );
	void									FogColor3ub( unsigned char r, unsigned char g, unsigned char b );
	void									FogColor3ubv( unsigned char const* rgb );
	void									FogMaxDensity( float flMaxDensity );

	MaterialFogMode_t						GetFogMode( void );
	void									GetFogColor( unsigned char *rgb );
	void GetFogDistances( float *, float *, float * );
	int GetCurrentNumBones() const override;

	// Bind standard textures
	void									BindStandardTexture( Sampler_t sampler, TextureBindFlags_t nBindFlags, StandardTextureId_t id );
	ShaderAPITextureHandle_t				GetStandardTexture( StandardTextureId_t id );

	void							BindStandardVertexTexture( VertexTextureSampler_t sampler, StandardTextureId_t id );
	virtual void GetStandardTextureDimensions(int* width, int* height, StandardTextureId_t texture);

	virtual float GetSubDHeight();

	// By default, the material system applies the VIEW and PROJECTION matrices	to the user clip
	// planes (which are specified in world space) to generate projection-space user clip planes
	// Occasionally (for the particle system in hl2, for example), we want to override that
	// behavior and explictly specify a ViewProj transform for user clip planes
	void EnableUserClipTransformOverride(bool enable) override;
	void UserClipTransform( const VMatrix & );

	// Gets the window size
	void GetWindowSize(int& width, int& height) const override;

	// Methods related to occlusion query
	OcclusionQueryObjectHandle_t__* CreateOcclusionQueryObject() override;
	void DestroyOcclusionQueryObject(OcclusionQueryObjectHandle_t__* query) override;
	void BeginOcclusionQueryDrawing(OcclusionQueryObjectHandle_t__* query) override;
	void EndOcclusionQueryDrawing(OcclusionQueryObjectHandle_t__* query) override;
	void ResetOcclusionQueryObject(OcclusionQueryObjectHandle_t__* query) override;
	int OcclusionQuery_GetNumPixelsRendered(OcclusionQueryObjectHandle_t__* query) override;

	bool									InFlashlightMode() const;
	bool									IsRenderingPaint() const;
	void							SetFlashlightMode( bool bEnable );
	void							SetRenderingPaint( bool bEnable );
	bool									GetFlashlightMode( ) const;

	bool IsCascadedShadowMapping() const override;
	void SetCascadedShadowMapping(bool enable) override;
	void SetCascadedShadowMappingState(const CascadedShadowMappingState_t& state) override;
	
	bool							IsCullingEnabledForSinglePassFlashlight() const;
	void							EnableCullingForSinglePassFlashlight( bool bEnable );

	void									SetFlashlightState( const FlashlightState_t &state, const VMatrix &worldToTexture );
	void									SetFlashlightStateEx( const FlashlightState_t &state, const VMatrix &worldToTexture, ITexture *pFlashlightDepthTexture );

	void PushScissorRect(int left, int top, int right, int bottom) override;
	void PopScissorRect() override;
	
#if defined( _GAMECONSOLE )
	void BeginConsoleZPass( const WorldListIndicesInfo_t &indicesInfo );
#endif

	// Creates/destroys morph data associated w/ a particular material
	IMorph *								CreateMorph( MorphFormat_t format, const char *pDebugName );
	void									DestroyMorph( IMorph *pMorph );
	void									BindMorph( IMorph *pMorph );
	// Gets the bound morph's vertex format; returns 0 if no morph is bound
	MorphFormat_t							GetBoundMorphFormat();

	void DrawScreenSpaceRectangle(IMaterial* material, int destx, int desty, int width, int height, float sourceX0, float sourceY0, float sourceX1, float sourceY1, int sourceWidth, int sourceHeight, void* clientRenderable, int xDice, int yDice) override;

	// custom clip planes, beware that only the most recently pushed plane will actually be used in some hardware configurations
	void PushCustomClipPlane(const float* plane) override;
	void PopCustomClipPlane() override;
	void ApplyCustomClipPlanes() override;
	
	// Force writes only when z matches. . . useful for stenciling things out
	// by rendering the desired Z values ahead of time.
	void ForceDepthFuncEquals( bool );

	// Two methods of building lightmap bits from floating point src data

	// What are the lightmap dimensions?
	void GetLightmapDimensions(int* width, int* height) override;

	void DrawClearBufferQuad(unsigned char red, unsigned char green, unsigned char blue, unsigned char alpha, bool clearColor, bool clearAlpha, bool clearDepth) override;
#ifdef _PS3
	void									DrawReloadZcullQuad();
#endif // _PS3

	void									UpdateHeightClipUserClipPlane( void );

	// Private routine called by render target stack push and pop routines to commit new top of stack to the device
	void CommitRenderTargetAndViewport() override;

	void SyncToken(const char* token) override;

	void									BindLightmapTexture( ITexture *pLightmapTexture );
	void CopyRenderTargetToTextureEx(ITexture* texture, int renderTargetID, Rect_t* source, Rect_t* destination) override;
	void									CopyTextureToRenderTargetEx( int nRenderTargetID, ITexture *pTexture, Rect_t *pSrcRect, Rect_t *pDstRect = NULL );
	
	void SetFloatRenderingParameter(int parameter, float value) override;
	void SetIntRenderingParameter(int parameter, int value) override;
	void SetTextureRenderingParameter( int, ITexture * );
	void SetVectorRenderingParameter(int parameter, const Vector& value) override;
	float GetFloatRenderingParameter(int parameter) const override;
	int GetIntRenderingParameter(int parameter) const override;
	ITexture * GetTextureRenderingParameter( int ) const;
	Vector GetVectorRenderingParameter(int parameter) const override;

	void GetMaxToRender( IMesh *, bool, int *, int * );
	int GetMaxVerticesToRender(IMaterial* material) override;
	int GetMaxIndicesToRender() override;
	void SetStencilState(const ShaderStencilState_t& state) override;
	void ClearStencilBufferRectangle(int xmin, int ymin, int xmax, int ymax, int value) override;

	// PIX support
	void BeginPIXEvent(unsigned long color, const char* name) override;
	static void BeginPIXEvent(CMatRenderContext* pThis, unsigned long nColor, const char* pszName);
	void EndPIXEvent() override;
	void SetPIXMarker(unsigned long color, const char* name) override;

	void SetShadowDepthBiasFactors( float, float );

	void									BeginBatch( IMesh* pIndices );
	void									BindBatch( IMesh* pVertices, IMaterial *pAutoBind = NULL );
	void DrawBatch(MaterialPrimitiveType_t primitive, int firstIndex, int indexCount) override;
	void									EndBatch();

	void									SetToneMappingScaleLinear( const Vector &scale );

	bool									OnDrawMesh( IMesh *pMesh, int firstIndex, int numIndices );
	bool									OnDrawMesh( IMesh *pMesh, CPrimList *pLists, int nLists );
	bool									OnDrawMeshModulated( IMesh *pMesh, const Vector4D &diffuseModulation, int firstIndex, int numIndices );
	bool									OnSetFlexMesh( IMesh *pStaticMesh, IMesh *pMesh, int nVertexOffsetInBytes );
	bool									OnSetColorMesh( IMesh *pStaticMesh, IMesh *pMesh, int nVertexOffsetInBytes );
	bool									OnSetPrimitiveType( IMesh *pMesh, MaterialPrimitiveType_t type );

	CMaterialSystem							*GetMaterialSystem() const;

	void ForceHardwareSync() override;
	void BeginFrame() override;
	void EndFrame() override;

	void							BeginMorphAccumulation();
	void							EndMorphAccumulation();
	void							AccumulateMorph( IMorph* pMorph, int nMorphCount, const MorphWeight_t* pWeights );
	bool							GetMorphAccumulatorTexCoord( Vector2D *pTexCoord, IMorph *pMorph, int nVertex );

	// Subdivision surface interface
	int GetSubDBufferWidth() override;
	float* LockSubDBuffer(int rows) override;
	void UnlockSubDBuffer() override;

	void PushDeformation( const DeformationBase_t * );
	void PopDeformation(  );
	int GetNumActiveDeformations(  ) const;

	// Color correction related methods..
	void EnableColorCorrection(bool enable) override;
	ColorCorrectionHandle_t AddLookup(const char* name) override;
	bool RemoveLookup(ColorCorrectionHandle_t handle) override;
	void LockLookup(ColorCorrectionHandle_t handle) override;
	void LoadLookup(ColorCorrectionHandle_t handle, const char* name) override;
	void UnlockLookup(ColorCorrectionHandle_t handle) override;
	void SetLookupWeight(ColorCorrectionHandle_t handle, float weight) override;
	void ResetLookupWeights() override;
	void SetResetable(ColorCorrectionHandle_t handle, bool resetable) override;

	void SetFullScreenDepthTextureValidityFlag(bool valid) override;

#if defined( _X360 )
	void PushVertexShaderGPRAllocation( int );
	void PopVertexShaderGPRAllocation(  );
	void FlushHiStencil(  );
#endif

#if defined( _GAMECONSOLE )
	void BeginConsoleZPass2( int );
	void EndConsoleZPass(  );
#endif

#if defined( _PS3 )
	void FlushTextureCache(  );
#endif
	void AntiAliasingHint( int );

	// A special path used to tick the front buffer while loading on the 360
	void SetNonInteractiveLogoTexture(ITexture* texture, float x, float y, float width, float height) override;
	void SetNonInteractivePacifierTexture(ITexture* texture, float x, float y, float size) override;
	void SetNonInteractiveTempFullscreenBuffer(ITexture* texture, MaterialNonInteractiveMode_t mode) override;
	void EnableNonInteractiveMode(MaterialNonInteractiveMode_t mode) override;
	void RefreshFrontBufferNonInteractive() override;

	void FlipCulling(bool flip) override;

//	DELEGATE_TO_OBJECT_1V(					EnableSinglePassFlashlightMode, bool, g_pShaderAPI );
	void							EnableSinglePassFlashlightMode( bool bEnable );
	bool							SinglePassFlashlightModeEnabled() const;

	void DrawInstances(int count, const MeshInstanceData_t* instances) override;

	void UpdateGameTime(float time) override;

	//--------------------------------------------------------
	// debug logging - no-op in queued context
	//--------------------------------------------------------
	void Printf(const char* format, ...) override;
	void PrintfVA(char* format, va_list args) override;
	float Knob(char* name, float* value) override;

#if defined( DX_TO_GL_ABSTRACTION ) && !defined( _GAMECONSOLE )
	void									DoStartupShaderPreloading( void );
#endif


	//---------------------------------------------------------

#if defined( INCLUDE_SCALEFORM )
	//--------------------------------------------------------
	// scaleform interaction
	//--------------------------------------------------------

	void									SetScaleformSlotViewport( int slot, int x, int y, int w, int h );
	void									RenderScaleformSlot( int slot );
	void									ForkRenderScaleformSlot( int slot );
	void									JoinRenderScaleformSlot( int slot );

	void									SetScaleformCursorViewport( int x, int y, int w, int h );
	void									RenderScaleformCursor( void );

	void									AdvanceAndRenderScaleformSlot( int slot );
	void									AdvanceAndRenderScaleformCursor();

#endif // INCLUDE_SCALEFORM

	ColorCorrectionHandle_t FindLookup( const char * );

	//---------------------------------------------------------
protected:
	
	IMaterialInternal *GetMaterialInternal( MaterialHandle_t ) const;
	IMaterialInternal *GetDrawFlatMaterial();
	IMaterialInternal *GetRenderTargetBlitMaterial();
	IMaterialInternal *GetBufferClearObeyStencil( int i );
	IMaterialInternal *GetReloadZcullMaterial();

	ShaderAPITextureHandle_t GetFullbrightLightmapTextureHandle() const;
	ShaderAPITextureHandle_t GetFullbrightBumpedLightmapTextureHandle() const;
	ShaderAPITextureHandle_t GetBlackTextureHandle() const;
	ShaderAPITextureHandle_t GetBlackAlphaZeroTextureHandle() const;
	ShaderAPITextureHandle_t GetFlatNormalTextureHandle() const;
	ShaderAPITextureHandle_t GetFlatSSBumpTextureHandle() const;
	ShaderAPITextureHandle_t GetGreyTextureHandle() const;
	ShaderAPITextureHandle_t GetGreyAlphaZeroTextureHandle() const;
	ShaderAPITextureHandle_t GetWhiteTextureHandle() const;
	ShaderAPITextureHandle_t GetFrameBufferTextureHandle() const;
	ShaderAPITextureHandle_t GetMaxDepthTextureHandle() const;

	// Helper methods
	void BindLightmap( Sampler_t stage, TextureBindFlags_t nBindFlags );
	void BindBumpLightmap( Sampler_t stage, TextureBindFlags_t nBindFlags );
	void BindFullbrightLightmap( Sampler_t stage, TextureBindFlags_t nBindFlags );
	void BindBumpedFullbrightLightmap( Sampler_t stage, TextureBindFlags_t nBindFlags );
	void BindPaintTexture( Sampler_t stage, TextureBindFlags_t nBindFlags );

	void OnRenderDataUnreferenced() override;

	const CMatLightmaps *GetLightmaps() const;
	CMatLightmaps *GetLightmaps();

	const CMatPaintmaps *GetPaintmaps() const;
	CMatPaintmaps *GetPaintmaps();






	public:
	void PushLocalCubemap(ITexture* texture) override;
	void PopLocalCubemap() override;
	void SetRenderTargetAndViewportWithDepthTexture(ITexture* texture, ITexture* depthTexture, const Rect_t& viewport, unsigned int slice) override;
	void SetRenderTargetAndViewportWithDepthSurface(ITexture* texture, ITexture* depthTexture, const Rect_t& viewport, unsigned int slice) override;
	void SetRenderTargetWithDepth(ITexture* texture) override;
	void SetDLightArray(unsigned int count, MaterialDynamicLight* lights) override;
	void SetDLightBits(unsigned int lightBits) override;
	void SetShadowDepthParams(float scale) override;
	void SetWorldGlobalLights(dworldlight_t* lights, unsigned int count) override;
	unsigned short AllocateGlobalLight() override;
	void ReleaseGlobalLight(unsigned short light) override;
	void UpdateWorldLightOriginNormal(unsigned short light, const dworldlight_t* data) override;
	void AddGlobalLightRecreateCallback(void (*callback)(void*), void* context) override;
	void RemoveGlobalLightRecreateCallback(void (*callback)(void*), void* context) override;
	void SetGlobalLightShadowMap(ITexture* texture) override;
	void SetGlobalLightShadowInfo(unsigned short light, const matrix3x4_t* matrix, int shadowIndex) override;
	void DoZPostProcess() override;
	void DisplayLightcullOverlay() override;
	void PushIdentity(MaterialMatrixMode_t mode) override;
	void PushCopy(MaterialMatrixMode_t mode) override;
	void PushMatrix3x4(MaterialMatrixMode_t mode, const matrix3x4_t& matrix) override;
	void PushMatrix4x4(MaterialMatrixMode_t mode, const VMatrix& matrix) override;
	void PushMatrixMult(MaterialMatrixMode_t mode, const VMatrix& matrix) override;
	void LoadMatrix3x4(MaterialMatrixMode_t mode, const matrix3x4_t& matrix) override;
	void LoadMatrix4x4(MaterialMatrixMode_t mode, const VMatrix& matrix) override;
	void SetFog(const MaterialFogDesc_t* fog) override;
	void PushFog(const MaterialFogDesc_t* fog) override;
	void PopFog() override;
	void PushCSMEnabled(bool enabled) override;
	void PopCSMEnabled() override;
	void AllowMSAARendering(bool enabled) override;
	void BindCommonLightingTextures() override;
	void UnbindCommonLightingTextures() override;
	void SetCloudMaskUseWhite(bool enabled) override;
	void DestroyStaticVertexBuffer(VertexBufferRef_t* buffer) override;
	void UpdateStaticVertexBuffer(VertexBufferRef_t* buffer, unsigned int offset, unsigned int size, const void* data) override;
	void DestroyStaticIndexBuffer(IndexBufferRef_t* buffer) override;
	void PushDynamicGeoPool(DynGeoPool pool) override;
	void PopDynamicGeoPool() override;
	void* MapDynamicVertices(unsigned int count, DynVtxRange_s* range) override;
	void* MapAllDynamicVertices(DynVtxRange_s* range) override;
	void UnmapDynamicVertices(unsigned int count) override;
	unsigned short* MapDynamicIndices(unsigned int count, DynIdxRange_s* range) override;
	unsigned short* MapAllDynamicIndices(DynIdxRange_s* range) override;
	void UnmapDynamicIndices(unsigned int count) override;
	void DrawDynamic(DynVtxRange_s* vertices, DynIdxRange_s* indices) override;
	void DrawDynamicEx(DynVtxRange_s* vertices, DynIdxRange_s* indices, Vector4D* modulation, MaterialPrimitiveType_t primitive) override;
	void DrawDynamicUsingIB(DynVtxRange_s* vertices, IndexBufferRef_t* indices, unsigned int firstIndex, unsigned int indexCount, Vector4D* modulation) override;
	void DrawDynamicUsingVB(VertexBufferRef_t* vertices, unsigned int vertexOffset, DynIdxRange_s* indices, Vector4D* modulation) override;
	void DrawDynamicWorld(VertexBufferRef_t* vertices, unsigned int vertexOffset, DynIdxRange_s* indices) override;
	void DrawDynamicPoly(DynVtxRange_s* vertices, Vector4D* modulation) override;
	void DrawDynamicQuads(DynVtxRange_s* vertices, Vector4D* modulation) override;
	void DrawDynamicTris(DynVtxRange_s* vertices, Vector4D* modulation) override;
	void DrawDynamicTriStrip(DynVtxRange_s* vertices, Vector4D* modulation) override;
	void DrawDynamicLines(DynVtxRange_s* vertices, Vector4D* modulation) override;
	void DrawDynamicPoints(DynVtxRange_s* vertices, Vector4D* modulation) override;
	void DrawStatic(VertexBufferRef_t* vertices, unsigned int vertexOffset, IndexBufferRef_t* indices, unsigned int firstIndex, unsigned int indexCount, Vector4D* modulation) override;
	void ClearColor(float red, float green, float blue, float alpha) override;
	void SetClearColorToFogColor() override;
	void IssueVisibilityQueries(VisQueryRect* rectangles, unsigned int count, void (*callback)(const float*, unsigned int, void*), void* context) override;
	void SetCascadedShadowMappingTexture(ITexture* texture) override;
	void SetViewmodelSelfshadow(int cascade) override;
	void ReadPixelsToTempTexture(Rect_t* source, bool frontBuffer) override;
	void StretchTempTextureToBuffer(Rect_t* source, Rect_t* destination, unsigned char* data) override;
	void StretchTempTextureToBuffer_Finish() override;
	int GetLetterboxOffset() override;
	void GetFrameTimings(FrameTimings_t* timings) override;
	void RecordInputStartTiming(double time) override;
	void LoadBoneMatrixArray(MaterialBoneMatrixArrayHeader* header, matrix3x4_t* matrices) override;
	void CopyTexture(ITexture* destination, ITexture* source, int frameID) override;
	void ResetResolveFlag(unsigned int framebuffer) override;
	int VertexFormatSize(uint64 format) override;
	void ResetToneMappingScale(int slot, float scale) override;
	void DisableExposure() override;
	void SetToneMappingScale(int slot, float scale) override;
	void EnableExposure(int textureIndex) override;
	void UpdateToneMappingScale(int slot, float minimum, float maximum) override;
	void UpdateToneMappingGoal(int slot) override;
	void DrawToneMappingHistogram(int slot) override;
	void SetToneMappingUseStencil(int slot, bool enabled) override;
	void DrawMultiple(int count, const MeshInstanceData_t* instances) override;
	void DrawInstancesUsingMeshes(unsigned int count, MeshBatchInstance* instances, unsigned int meshCount, MeshBatchRenderSetup* meshes) override;
	void UpdateSunAndSky(const Vector& sunDirection, const Vector& sunColor, const Vector& skyColor) override;
	protected:
	CMatRenderContext() = delete;
	CMatRenderContext(const CMatRenderContext&) = delete;
	CMatRenderContext& operator=(const CMatRenderContext&) = delete;
	~CMatRenderContext() override;
};


//-----------------------------------------------------------------------------


//-----------------------------------------------------------------------------




inline void CMatRenderContext::SetFlashlightState( const FlashlightState_t &state, const VMatrix &worldToTexture )
{
	SetFlashlightStateEx( state, worldToTexture, NULL );
}



inline float CMatRenderContextBase::ComputePixelWidthOfSphere( const Vector& vecOrigin, float flRadius )
{
	return ComputePixelDiameterOfSphere( vecOrigin, flRadius ) * 2.0f;
}





//-----------------------------------------------------------------------------
// Gets the bound morph's vertex format; returns 0 if no morph is bound
//-----------------------------------------------------------------------------

//-----------------------------------------------------------------------------
// Use this to create static vertex and index buffers 
//-----------------------------------------------------------------------------





#if defined( _PS3 ) || defined( _OSX )
#undef g_pShaderAPI
#endif

//-----------------------------------------------------------------------------

#endif // CMATERIALRENDERSTATE_H
