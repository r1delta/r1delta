//========== Copyright (c) 2005, Valve Corporation, All rights reserved. ========
//
// Purpose:
//
//=============================================================================

#ifndef CMATQUEUEDRENDERCONTEXT_H
#define CMATQUEUEDRENDERCONTEXT_H

#include "imatrendercontextinternal.h"
#include "cmatrendercontext.h"
#include "tier1/callqueue.h"
#include "tier1/utlenvelope.h"
#include "tier1/memstack.h"
#include "mathlib/mathlib.h"

#include "tier0/memdbgon.h"

#if defined( _WIN32 )
#pragma once
#endif


class CMaterialSystem;
class CMatQueuedMesh;
class CMatQueuedIndexBuffer;
class CPrimList;


//-----------------------------------------------------------------------------
//
//-----------------------------------------------------------------------------

class CMatQueuedRenderContext : public CMatRenderContextBase
{
	typedef CMatRenderContextBase BaseClass;
public:

	void									CycleDynamicBuffers( ); // For use in mat_queue_mode 1 only

	void									Init( CMaterialSystem *pMaterialSystem, CMatRenderContextBase *pHardwareContext );
	void									Shutdown();

	void									CompactMemory();

	bool									IsInitialized() const;

	void									BeginQueue( CMatRenderContextBase *pInitialState = NULL );
	void									EndQueue( bool bCallQueued = false );

	void BeginRender() override;
	void EndRender() override;

	void									CallQueued( bool bTermAfterCall = false );
	void									FlushQueued();

	ICallQueue *							GetCallQueue();
	CMatCallQueue *							GetCallQueueInternal();

	void EvictManagedResources() override;

	bool									OnDrawMesh( IMesh *pMesh, int firstIndex, int numIndices );
	bool									OnDrawMesh( IMesh *pMesh, CPrimList *pLists, int nLists );
	bool									OnDrawMeshModulated( IMesh *pMesh, const Vector4D &diffuseModulation, int firstIndex, int numIndices );
	bool									OnSetFlexMesh( IMesh *pStaticMesh, IMesh *pMesh, int nVertexOffsetInBytes );
	bool									OnSetColorMesh( IMesh *pStaticMesh, IMesh *pMesh, int nVertexOffsetInBytes );
	bool									OnSetPrimitiveType( IMesh *pMesh, MaterialPrimitiveType_t type );


	void Flush(bool flushHardware) override;

	void SwapBuffers() override;

	void SetRenderTargetEx(int renderTargetID, ITexture* texture, bool resetViewport, unsigned int slice) override;
	void GetRenderTargetDimensions(int& width, int& height) const override;
	void GetViewport(int& x, int& y, int& width, int& height) const override;

	void Bind(IMaterial* material, void* proxyData) override;
	void BindLocalCubemap(ITexture* texture) override;
	void BindLightmapPage(int lightmapPageID) override;
	void DepthRange(float zNear, float zFar) override;
	void ClearBuffers(bool clearColor, bool clearDepth, bool clearStencil) override;

	void ReadPixels(int x, int y, int width, int height, unsigned char* data, ImageFormat format) override;
	void									ReadPixelsAsync( int x, int y, int width, int height, unsigned char *data, ImageFormat dstFormat, ITexture *pRenderTargetTexture = NULL, CThreadEvent *pPixelsReadEvent = NULL );
	void									ReadPixelsAsyncGetResult( int x, int y, int width, int height, unsigned char *data, ImageFormat dstFormat, CThreadEvent *pGetResultEvent = NULL );

	void SetLightingState(const MaterialLightingState_t& state) override;
	void									SetLights( int nCount, const LightDesc_t *pLights );

	void SetLightingOrigin(Vector origin) override;

	void									SetAmbientLightCube( LightCube_t cube );

	void CopyRenderTargetToTexture(ITexture* texture) override;
	void SetFrameBufferCopyTexture(ITexture* texture, int textureIndex) override;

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
	void LoadIdentity(MaterialMatrixMode_t mode) override;
	void									Ortho( double, double, double, double, double, double);
	void									PerspectiveX( double, double, double, double);
	void									PerspectiveOffCenterX( double, double, double, double, double, double, double, double );
	void									PickMatrix( int, int, int, int);
	void									Rotate( float, float, float, float);
	void									Translate( float, float, float);
	void									Scale( float, float, float);
	// end matrix api

	void Viewport(int x, int y, int width, int height) override;

	void CullMode(MaterialCullMode_t mode) override;
	void FlipCullMode() override;

	void BeginGeneratingCSMs(  );
	void EndGeneratingCSMs(  );
	void PerpareForCascadeDraw( int, float, float );

	void									FogMode( MaterialFogMode_t fogMode );
	void									FogStart( float fStart );
	void									FogEnd( float fEnd );
	void									SetFogZ( float fogZ );
	MaterialFogMode_t						GetFogMode( void );
	void									GetFogDistances( float *fStart, float *fEnd, float *fFogZ );
	void									FogMaxDensity( float flMaxDensity );

	void									FogColor3f( float r, float g, float b );
	void									FogColor3fv( float const* rgb );
	void									FogColor3ub( unsigned char r, unsigned char g, unsigned char b );
	void									FogColor3ubv( unsigned char const* rgb );

	void									GetFogColor( unsigned char *rgb );

	int GetCurrentNumBones() const override;
	void SetNumBoneWeights(int weights) override;

	IMesh * CreateStaticMesh( VertexFormat_t, const char *, IMaterial *, VertexStreamSpec_t * );
	void DestroyStaticMesh( IMesh * );

	IMesh *									GetDynamicMesh(bool, IMesh *, IMesh *, IMaterial * );
	IMesh*									GetDynamicMeshEx( VertexFormat_t, bool, IMesh*, IMesh*, IMaterial* );

// ------------ New Vertex/Index Buffer interface ----------------------------
	bool CreateStaticVertexBuffer(VertexStreamIndex_t stream, unsigned int count, unsigned int vertexSize, uint64 format, const void* data, TextureGroup_t group, VertexBufferRef_t* buffer) override;
	bool CreateStaticIndexBuffer(unsigned int count, const unsigned short* data, TextureGroup_t group, IndexBufferRef_t* buffer) override;
	void DestroyVertexBuffer( IVertexBuffer * );
	void DestroyIndexBuffer( IIndexBuffer * );
	IVertexBuffer * GetDynamicVertexBuffer( int, VertexFormat_t, bool );
	IIndexBuffer * 							GetDynamicIndexBuffer( );
	void BindVertexBuffer( int, IVertexBuffer *, int, int, int, VertexFormat_t, int );
	void BindIndexBuffer( IIndexBuffer *, int );
	void Draw( MaterialPrimitiveType_t, int, int );
// ------------ End ----------------------------

	int SelectionMode(bool selectionMode) override;

	void SelectionBuffer(unsigned int* buffer, int size) override;

	void ClearSelectionNames() override;
	void LoadSelectionName(int name) override;
	void PushSelectionName(int name) override;
	void PopSelectionName() override;
	void ClearColor3ub(unsigned char red, unsigned char green, unsigned char blue) override;
	void ClearColor4ub(unsigned char red, unsigned char green, unsigned char blue, unsigned char alpha) override;
	void OverrideDepthEnable(bool enable, bool depthWriteEnable, bool depthTestEnable) override;
	void OverrideAlphaWriteEnable(bool overrideEnable, bool alphaWriteEnable) override;
	void OverrideColorWriteEnable(bool overrideEnable, bool colorWriteEnable) override;
	void DrawScreenSpaceQuad(IMaterial* material) override;

	void SyncToken(const char* token) override;

	// Allocate and delete query objects.
	OcclusionQueryObjectHandle_t__* CreateOcclusionQueryObject() override;
	void DestroyOcclusionQueryObject(OcclusionQueryObjectHandle_t__* query) override;
	void BeginOcclusionQueryDrawing(OcclusionQueryObjectHandle_t__* query) override;
	void EndOcclusionQueryDrawing(OcclusionQueryObjectHandle_t__* query) override;
	void ResetOcclusionQueryObject(OcclusionQueryObjectHandle_t__* query) override;
	int OcclusionQuery_GetNumPixelsRendered(OcclusionQueryObjectHandle_t__* query) override;

	void									SetFlashlightState( const FlashlightState_t &s, const VMatrix &m );

	void SetHeightClipMode( MaterialHeightClipMode_t );
	void SetHeightClipZ( float );

	bool EnableClipping(bool enable) override;

	void EnableUserClipTransformOverride(bool enable) override;

	void									UserClipTransform( const VMatrix &m );

	IMorph *CreateMorph( MorphFormat_t format, const char *pDebugName );

	void DestroyMorph( IMorph * );
	void BindMorph( IMorph * );

	void ReadPixelsAndStretch(Rect_t* source, Rect_t* destination, unsigned char* buffer, ImageFormat format, int destinationStride) override;

	void GetWindowSize(int& width, int& height) const override;

	void DrawScreenSpaceRectangle(IMaterial* material, int destx, int desty, int width, int height, float sourceX0, float sourceY0, float sourceX1, float sourceY1, int sourceWidth, int sourceHeight, void* clientRenderable, int xDice, int yDice) override;

	void									LoadBoneMatrix( int i, const matrix3x4_t &m );

	void PushRenderTargetAndViewport() override;
	void PopRenderTargetAndViewport() override;
	void BindLightmapTexture( ITexture * );

	void CopyRenderTargetToTextureEx(ITexture* texture, int renderTargetID, Rect_t* source, Rect_t* destination) override;
	void									CopyTextureToRenderTargetEx( int i, ITexture *pTexture, Rect_t *pSrc, Rect_t *pDst );

	void SetFloatRenderingParameter(int parameter, float value) override;
	void SetIntRenderingParameter(int parameter, int value) override;
	void SetTextureRenderingParameter( int, ITexture * );

	void SetVectorRenderingParameter(int parameter, const Vector& value) override;

	float GetFloatRenderingParameter(int parameter) const override;

	int GetIntRenderingParameter(int parameter) const override;

	ITexture *GetTextureRenderingParameter(int parm_number) const;

	Vector GetVectorRenderingParameter(int parameter) const override;

	void SetStencilState(const ShaderStencilState_t& state) override;

	void ClearStencilBufferRectangle(int xmin, int ymin, int xmax, int ymax, int value) override;

	void SetShadowDepthBiasFactors( float, float );

	void PushCustomClipPlane(const float* plane) override;

	void PopCustomClipPlane() override;

	void GetMaxToRender( IMesh *pMesh, bool bMaxUntilFlush, int *pMaxVerts, int *pMaxIndices );
	int GetMaxVerticesToRender(IMaterial* material) override;
	int GetMaxIndicesToRender() override;

	void DisableAllLocalLights() override;

	int CompareMaterialCombos( IMaterial *pMaterial1, IMaterial *pMaterial2, int lightmapID1, int lightmapID2 );

	IMesh *GetFlexMesh();

	void SetFlashlightStateEx( const FlashlightState_t &s, const VMatrix &m, ITexture *p );

	void PushScissorRect(int left, int top, int right, int bottom) override;

	void PopScissorRect() override;

	void DrawInstances(int count, const MeshInstanceData_t* instances) override;

	void PushDeformation( const DeformationBase_t *pDef );

	void PopDeformation( );

	int GetNumActiveDeformations( ) const;
	
	ITexture *GetLocalCubemap();

	void ClearBuffersObeyStencil( bool, bool );
	void ClearBuffersObeyStencilEx(bool clearColor, bool clearAlpha, bool clearDepth) override;
	void PerformFullScreenStencilOperation() override;
	void SetRenderingPaint( bool );

	bool GetUserClipTransform( VMatrix &worldToView );

	bool InFlashlightMode( void ) const;

	bool IsRenderingPaint() const;

	void SetFlashlightMode( bool bEnable );

	bool GetFlashlightMode( void ) const;

	bool IsCullingEnabledForSinglePassFlashlight( void ) const;

	void EnableCullingForSinglePassFlashlight( bool bEnable );

	bool IsCascadedShadowMapping() const override;

	void SetCascadedShadowMapping(bool enable) override;

	void SetCascadedShadowMappingState(const CascadedShadowMappingState_t& state) override;
	
	void BeginPIXEvent(unsigned long color, const char* name) override;

	void EndPIXEvent() override;

	void SetPIXMarker(unsigned long color, const char* name) override;

	void ForceHardwareSync() override;
	void BeginFrame() override;
	void EndFrame() override;

	void BeginMorphAccumulation(  );
	void EndMorphAccumulation(  );
	void AccumulateMorph( IMorph* pMorph, int nMorphCount, const MorphWeight_t* pWeights );
	bool GetMorphAccumulatorTexCoord( Vector2D *pTexCoord, IMorph *pIMorph, int nVertex );

	void SetFlexWeights( int nFirstWeight, int nCount, const MorphWeight_t* pWeights );

	// Subdivision surface interface
	int GetSubDBufferWidth() override;

	float* LockSubDBuffer(int rows) override;

	void UnlockSubDBuffer() override;

	void UpdateGameTime(float time) override;


	//-------------------------------------------------------------------------

	void SetCurrentMaterialInternal( IMaterialInternal * );
	void SetCurrentProxy(void* proxy) override;

	int GetLightmapPage() override;

	void ForceDepthFuncEquals( bool );

	void BindStandardTexture( Sampler_t, TextureBindFlags_t nBindFlags, StandardTextureId_t );

	void GetLightmapDimensions(int* width, int* height) override;

	MorphFormat_t GetBoundMorphFormat();

	void DrawClearBufferQuad(unsigned char red, unsigned char green, unsigned char blue, unsigned char alpha, bool clearColor, bool clearAlpha, bool clearDepth) override;

#ifdef _PS3
	void DrawReloadZcullQuad();
#endif // _PS3

	void BeginBatch( IMesh* pIndices );
	void BindBatch( IMesh* pVertices, IMaterial *pAutoBind = NULL );
	void DrawBatch(MaterialPrimitiveType_t primitive, int firstIndex, int indexCount) override;
	void EndBatch();

	// Color correction related methods..
	// Client cannot call IColorCorrectionSystem directly because it is not thread-safe
	// FIXME: Make IColorCorrectionSystem threadsafe?
	ColorCorrectionHandle_t AddLookup(const char* name) override;
	void LockLookup(ColorCorrectionHandle_t handle) override;
	void LoadLookup(ColorCorrectionHandle_t handle, const char* name) override;
	void UnlockLookup(ColorCorrectionHandle_t handle) override;
	bool RemoveLookup(ColorCorrectionHandle_t handle) override;

	void EnableColorCorrection(bool enable) override;
	void ResetLookupWeights() override;
	void SetLookupWeight(ColorCorrectionHandle_t handle, float weight) override;
	void SetResetable(ColorCorrectionHandle_t handle, bool resetable) override;

	void SetFullScreenDepthTextureValidityFlag(bool valid) override;

	void SetToneMappingScaleLinear( const Vector &scale );

	Vector GetToneMappingScaleLinear( void );
	
#if defined( _GAMECONSOLE )
	void BeginConsoleZPass( const WorldListIndicesInfo_t &indicesInfo );
#endif

	void DeferredBeginBatch( );
	void DeferredDrawPrimList( IMesh *pMesh, CPrimList *pLists, int nLists );
	void DeferredSetFlexMesh( IMesh *pStaticMesh, int nVertexOffsetInBytes );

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

//	DEFINE_QUEUED_CALL_1(					EnableSinglePassFlashlightMode, bool, IMatRenderContext, m_pHardwareContext );

	void EnableSinglePassFlashlightMode( bool bEnable );

	bool SinglePassFlashlightModeEnabled( void ) const;

	//--------------------------------------------------------
	// Memory allocation calls for queued mesh, et. al.
	//--------------------------------------------------------
	byte *AllocVertices( int nVerts, int nVertexSize, bool *pUsingExternalMemory );
	byte *AllocIndices( int nIndices, int nIndexSize, bool *pUsingExternalMemory );
	byte *ReallocVertices( byte *pVerts, int nVertsOld, int nVertsNew, int nVertexSize, bool bExternalMemory );
	byte *ReallocIndices( byte *pIndices, int nIndicesOld, int nIndicesNew, int nIndexSize, bool bExternalMemory );
	void FreeVertices( byte *pVerts, int nVerts, int nVertexSize );
	void FreeIndices( byte *pIndices, int nIndices, int nIndexSize );

	//--------------------------------------------------------
	// debug logging - no-op in queued context
	//--------------------------------------------------------
	void Printf(const char* format, ...) override;
	void PrintfVA(char* format, va_list args) override;
	float Knob(char* name, float* value) override;

#if defined( DX_TO_GL_ABSTRACTION ) && !defined( _GAMECONSOLE )
	void									DoStartupShaderPreloading( void );
#endif


#if defined( INCLUDE_SCALEFORM )
	//--------------------------------------------------------
	// scaleform calls
	//
	// *** NOTE - THREAD SAFETY ***
	// SFUI is not mutexed. If you add functions to this list check it is safe
	// to call them in parallel with the main thread
	//--------------------------------------------------------
	void SetScaleformSlotViewport( int, int, int, int, int );
	void RenderScaleformSlot( int );
	void SetScaleformCursorViewport( int, int, int, int );
	void RenderScaleformCursor(  );

	// Unused on PC
	void ForkRenderScaleformSlot( int );
	void JoinRenderScaleformSlot( int );

	void									AdvanceAndRenderScaleformSlot( int slot );

	void									AdvanceAndRenderScaleformCursor();
#endif // INCLUDE_SCALEFORM

	ColorCorrectionHandle_t			FindLookup( const char *pName );

private:
	void QueueMatrixSync();
	void DeferredDrawInstances( int nInstanceCount, const MeshInstanceData_t *pInstances );

#ifndef MS_NO_DYNAMIC_BUFFER_COPY
	FORCEINLINE CMemoryStack &Vertices();
	FORCEINLINE CMemoryStack &Indices();
#else
	FORCEINLINE CMemoryStack &Vertices();
	FORCEINLINE CMemoryStack &Indices();
#endif

	//friend class CMatQueuedMesh;
	friend class CCallQueueExternal;





#ifdef MS_NO_DYNAMIC_BUFFER_COPY
	#define RENDER_CONTEXT_STACKS 3

	static CMemoryStack s_Vertices[RENDER_CONTEXT_STACKS];
	static CMemoryStack s_Indices[RENDER_CONTEXT_STACKS];
	static int s_nCurStack;
	static bool s_bInitializedStacks;
private:
#endif
	
	class CCallQueueExternal : public ICallQueue
	{
	void QueueFunctorInternal( CFunctor *pFunctor );
	};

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
	void ResetCurrentMaterialInternal() override;
	protected:
	CMatQueuedRenderContext() = delete;
	CMatQueuedRenderContext(const CMatQueuedRenderContext&) = delete;
	CMatQueuedRenderContext& operator=(const CMatQueuedRenderContext&) = delete;
	~CMatQueuedRenderContext() override;
};

//-----------------------------------------------------------------------------

#include "tier0/memdbgoff.h"

#endif // CMATQUEUEDRENDERCONTEXT_H
