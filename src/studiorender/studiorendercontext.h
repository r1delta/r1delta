//===== Copyright � 1996-2005, Valve Corporation, All rights reserved. ======//
//
// Purpose: 
//
//===========================================================================//

#ifndef STUDIORENDERCONTEXT_H
#define STUDIORENDERCONTEXT_H
#ifdef _WIN32
#pragma once
#endif

#include "istudiorender.h"
#include "studio.h"
#include "tier1/delegates.h"
#include "tier1/memstack.h"
#include "optimize.h"
#include "materialsystem/imaterialsystem.h"
#include "mathlib/lightdesc.h"
#define MAXLOCALLIGHTS 4
#define MAX_MAT_OVERRIDES 4


//-----------------------------------------------------------------------------
// Foward declarations
//-----------------------------------------------------------------------------
class IStudioDataCache;
class CStudioRender;
class CMeshBuilder;


//-----------------------------------------------------------------------------
// Global interfaces
//-----------------------------------------------------------------------------
extern IStudioDataCache *g_pStudioDataCache;
extern CStudioRender *g_pStudioRenderImp;


//-----------------------------------------------------------------------------
// Internal config structure
//-----------------------------------------------------------------------------
struct StudioRenderConfigInternal_t : public StudioRenderConfig_t
{
	bool m_bSupportsVertexAndPixelShaders : 1;
	bool m_bSupportsOverbright : 1;
	bool m_bEnableHWMorph : 1;
};


//-----------------------------------------------------------------------------
// All the data needed to render a studiomodel
//-----------------------------------------------------------------------------
struct FlexWeights_t
{
	float *m_pFlexWeights;
	float *m_pFlexDelayedWeights;
};

struct StudioRenderContext_t
{
	StudioRenderConfigInternal_t	m_Config;
	Vector					m_ViewTarget;
	Vector					m_ViewOrigin;
	Vector					m_ViewRight;
	Vector					m_ViewUp;
	Vector					m_ViewPlaneNormal;
	Vector4D				m_LightBoxColors[6];
	LightDesc_t				m_LocalLights[MAXLOCALLIGHTS];
	int						m_NumLocalLights;
	float					m_ColorMod[3];
	float					m_AlphaMod;
	IMaterial*				m_pForcedMaterial[MAX_MAT_OVERRIDES];
	OverrideType_t			m_nForcedMaterialType;
	int						m_nForcedMaterialIndex[MAX_MAT_OVERRIDES];
	int						m_nForcedMaterialIndexCount;
};



//-----------------------------------------------------------------------------
// Implementation of IStudioRender
//-----------------------------------------------------------------------------
class CStudioRenderContext : public IStudioRender
{
	typedef IStudioRender BaseClass;

	// Methods of IAppSystem 
public:
	bool Connect( CreateInterfaceFn factory );
	void Disconnect();
	void *QueryInterface( const char *pInterfaceName );
	InitReturnVal_t Init();
	void Shutdown();

	// Methods of IStudioRender
public:
	void BeginFrame() override;
	void EndFrame() override;
	void Mat_Stub( IMaterialSystem *pMatSys );
	void UpdateConfig(const StudioRenderConfig_t& config) override;
	void GetCurrentConfig(StudioRenderConfig_t& config) override;
	bool LoadModel(studiohdr_t* studioHdr, void* vertexData, studiohwdata_t* hardwareData, unsigned int* loadFlags) override;
	void UnloadModel(studiohwdata_t* hardwareData) override;
	void RefreshStudioHdr(studiohdr_t* studioHdr, studiohwdata_t* hardwareData) override;
	void SetEyeViewTarget(const studiohdr_t* studioHdr, int bodyIndex, const Vector& worldPosition) override;
	void SetAmbientLightColors( const Vector *pAmbientOnlyColors );
	void SetAmbientLightColors( const Vector4D *pAmbientOnlyColors );
	void SetLocalLights( int numLights, const LightDesc_t *pLights );
	int GetNumAmbientLightSamples();
	const Vector *GetAmbientLightDirections();
	void SetViewState(const Vector& origin, const Vector& right, const Vector& up, const Vector& planeNormal) override;
	int GetNumLODs(const studiohwdata_t& hardwareData) const override;
	float GetLODSwitchValue(const studiohwdata_t& hardwareData, int lod) const override;
	void SetLODSwitchValue(studiohwdata_t& hardwareData, int lod, float switchValue) override;
	void SetColorModulation( const float* pColor );
	void SetAlphaModulation( float alpha );
	void DrawModel( DrawModelResults_t *pResults, const DrawModelInfo_t& info, matrix3x4_t *pCustomBoneToWorld, float *pFlexWeights, float *pFlexDelayedWeights, const Vector& origin, int flags = STUDIORENDER_DRAW_ENTIRE_MODEL );
	void DrawModelArray(int count, StudioArrayData_t* arrayData, int instanceStride, int flags) override;
	void DrawModelShadowArray(int count, StudioArrayData_t* arrayData, int instanceStride, int flags) override;
	void DrawModelStaticProp( const DrawModelInfo_t& info, const matrix3x4_t &modelToWorld, int flags = STUDIORENDER_DRAW_ENTIRE_MODEL );
	void DrawModelArrayStaticProp( const DrawModelInfo_t& info, int nInstanceCount, const MeshInstanceData_t *pInstanceData, ColorMeshInfo_t **pColorMeshes );
	void DrawStaticPropDecals( const DrawModelInfo_t &drawInfo, const matrix3x4_t &modelToWorld );
	void DrawStaticPropShadows( const DrawModelInfo_t &drawInfo, const matrix3x4_t &modelToWorld, int flags );
	void ForcedMaterialOverride( IMaterial *newMaterial, OverrideType_t nOverrideType = OVERRIDE_NORMAL, int nMaterialIndex = -1 );
	bool IsForcedMaterialOverride();
	StudioDecalHandle_t CreateDecalList( studiohwdata_t * );
	void DestroyDecalList( StudioDecalHandle_t handle );
	void AddDecal( StudioDecalHandle_t handle, studiohdr_t *pStudioHdr, matrix3x4_t *pBoneToWorld, const Ray_t & ray, const Vector& decalUp, IMaterial* pDecalMaterial, float radius, int body, bool noPokethru, int maxLODToDecal = ADDDECAL_TO_ALL_LODS, void *pvProxyUserData = NULL, int nAdditionalDecalFlags = 0 );
	void ComputeLighting( const Vector* pAmbient, int lightCount, LightDesc_t* pLights, const Vector& pt, const Vector& normal, Vector& lighting );
	void ComputeLightingConstDirectional( const Vector* pAmbient, int lightCount, LightDesc_t* pLights, const Vector& pt, const Vector& normal, Vector& lighting, float flDirectionalAmount );
	void AddShadow( IMaterial* pMaterial, void* pProxyData, FlashlightState_t *pFlashlightState, VMatrix *pWorldToTexture, ITexture *pFlashlightDepthTexture );
	void ClearAllShadows();
	int ComputeModelLod( studiohwdata_t* pHardwareData, float flUnitSphereSize, float *pMetric = NULL );
	void GetPerfStats(DrawModelResults_t* results, const DrawModelInfo_t& info, CUtlBuffer* spewBuffer) const override;
	void GetTriangles(const DrawModelInfo_t& info, const float (*boneToWorld)[3][4], GetTriangles_Output_t& output) override;
	int GetMaterialList(studiohdr_t* studioHdr, int capacity, IMaterial** materials) override;
	int GetMaterialListFromBodyAndSkin(uint16 model, int skin, int body, int capacity, IMaterial** materials) override;

#ifndef _CERT
	// Gathers information about faces rendered this past frame and feeds them into the given callback function (presuambly to spew)
	// Callback may be invoked on mat queue thread!
	void GatherRenderedFaceInfo( IStudioRender::FaceInfoCallbackFunc_t pFunc );
#endif // _CERT

	// Other public methods
public:

private:
	// Load, unload materials
	void LoadMaterials( studiohdr_t *phdr, OptimizedModel::FileHeader_t *, studioloddata_t &lodData, int lodID );

	// Determines material flags
	void ComputeMaterialFlags( studiohdr_t *phdr, IMaterial *pMaterial );

	// Creates, destroys static meshes
	void R_StudioCreateStaticMeshes( studiohdr_t *pStudioHdr, OptimizedModel::FileHeader_t* pVtxHdr,
		studiohwdata_t *pStudioHWData, int lodID, int *pColorMeshID );
	void R_StudioCreateSingleMesh( studiohdr_t *pStudioHdr, studioloddata_t *pStudioLodData, 
		mstudiomesh_t* pMesh, OptimizedModel::MeshHeader_t* pVtxMesh, int numBones, 
		studiomeshdata_t* pMeshData, int *pColorMeshID );
	void R_StudioDestroyStaticMeshes( int numStudioMeshes, studiomeshdata_t **ppStudioMeshes );

	// Determine if any strip groups shouldn't be morphed
	void DetermineHWMorphing( mstudiomodel_t *pModel, OptimizedModel::ModelLODHeader_t *pVtxLOD );

	// Count deltas affecting a particular stripgroup
	int CountDeltaFlexedStripGroups( mstudiomodel_t *pModel, OptimizedModel::ModelLODHeader_t *pVtxLOD );

	// Count vertices affected by deltas in a particular strip group
	int CountFlexedVertices( mstudiomesh_t* pMesh, OptimizedModel::StripGroupHeader_t* pStripGroup );

	// Builds morph data
	void R_StudioBuildMorph( studiohdr_t *pStudioHdr, studiomeshgroup_t* pMeshGroup,	mstudiomesh_t* pMesh,
		OptimizedModel::StripGroupHeader_t *pStripGroup );

	// Builds the decal bone remap for a particular mesh
	void ComputeHWMorphDecalBoneRemap( studiohdr_t *pStudioHdr, OptimizedModel::FileHeader_t *pVtxHdr, studiohwdata_t *pStudioHWData, int nLOD );
	void BuildDecalBoneMap( studiohdr_t *pStudioHdr, int *pUsedBones, int *pBoneRemap, int *pMaxBoneCount, mstudiomesh_t* pMesh, OptimizedModel::StripGroupHeader_t* pStripGroup );

	// Helper methods used to construct static meshes
	int GetNumBoneWeights( const OptimizedModel::StripGroupHeader_t *pGroup );
	VertexFormat_t CalculateVertexFormat( const studiohdr_t *pStudioHdr, const studioloddata_t *pStudioLodData,
										  const mstudiomesh_t* pMesh, OptimizedModel::StripGroupHeader_t *pGroup, bool bIsHwSkinned );
	VertexStreamSpec_t *CalculateStreamSpec(	const studiohdr_t *pStudioHdr, const studioloddata_t *pStudioLodData,
		const mstudiomesh_t* pMesh, OptimizedModel::StripGroupHeader_t *pGroup, bool bIsHwSkinned, VertexFormat_t *pVertexFormat );
	bool MeshNeedsTangentSpace( studiohdr_t *pStudioHdr, studioloddata_t *pStudioLodData, mstudiomesh_t* pMesh );
	void R_StudioBuildMeshGroup( const char *pModelName, bool bNeedsTangentSpace, studioloddata_t *pStudioLodData,
		studiomeshgroup_t* pMeshGroup, OptimizedModel::StripGroupHeader_t *pStripGroup, mstudiomesh_t* pMesh,
		studiohdr_t *pStudioHdr, VertexFormat_t vertexFormat, VertexStreamSpec_t *pStreamSpec );
	void R_StudioBuildMeshStrips( studiomeshgroup_t* pMeshGroup,
		OptimizedModel::StripGroupHeader_t *pStripGroup );
	template <VertexCompressionType_t T> bool R_AddVertexToMesh( const char *pModelName, bool bNeedsTangentSpace, CMeshBuilder& meshBuilder, 
		OptimizedModel::Vertex_t* pVertex, mstudiomesh_t* pMesh, const mstudio_meshvertexdata_t *vertData, bool hwSkin, bool bExtraUv );

	// This will generate random flex data that has a specified # of non-zero values
	void GenerateRandomFlexWeights( int nWeightCount, float* pWeights, float *pDelayedWeights );

	// Computes LOD
	int ComputeRenderLOD( IMatRenderContext *pRenderContext, const DrawModelInfo_t& info, const Vector &origin, float *pMetric );

	// This invokes proxies of all materials that are queued to be rendered
	void InvokeBindProxies( IMatRenderContext *pRenderContext, ICallQueue *pCallQueue, const DrawModelInfo_t &info );

private:

	public:
	static unsigned int GetMeshBatchRenderSetups(CStudioRenderContext* thisptr, const studiohdr_t* pStudioHdr,
		const studiohwdata_t* pHardwareData, int nSkin, int nLod, unsigned int nFlags, void* pOut, int nMaxOut);
	void ResetPerfCounters() override;
	double GetPerfTime() const override;
	void AddGlobalLightRecreateCallback(void (*callback)(void*), void* userData) override;
	void RemoveGlobalLightRecreateCallback(void (*callback)(void*), void* userData) override;
	bool AddGlobalLightToState(MaterialLightingState_t& lightingState, const dworldlight_t& light) override;
	void SetLightingState(const MaterialLightingState_t& lightingState) override;
	void SetFullbrightLighting() override;
	void StudioRender_SetColorModulation(const float* color) override;
	void StudioRender_SetAlphaModulation(float alpha, unsigned int renderFlags) override;
	void DrawModelSingle(DrawModelResults_t* results, DrawModelInfo_t& info, MaterialBoneMatrixArray* bones, const void* modelState, int flags) override;
	void DrawModelArrayDecals(studiohdr_t* studioHdr, int count, StudioArrayInstanceData_t* instances, int stride, bool deferred) override;
	void PushForcedMaterialOverride(IMaterial* material, OverrideType_t overrideType) override;
	void PopForcedMaterialOverride() override;
	OverrideType_t GetForcedMaterialOverrideType() const override;
	void ClearModelDecals() override;
	void FreeDecalsInModelInstanceID(uint16 modelInstanceID) override;
	void AddStudioDecal(uint16 modelInstanceID, uint16 model, void* bones, const Ray_t& ray, const Vector& decalUp, IMaterial* material, float radius, int body, bool noPokeThrough, int maxLOD) override;
	void DrawStaticPropArrayDecals(int count, MeshBatchInstance* instances, const uint16* instanceIDs, const studiohdr_t* studioHdr, const void* decalData, int lod, int flags) override;
	bool TraceModel(const studiohdr_t* studioHdr, const Ray_t& ray, const float (*modelToWorld)[4], float* fraction, Vector* normal, uint16* material) override;
	void GetModelTraceTriangles(const void** triangles, int* count) override;
	void QueueModelForMaterialReload(studiohdr_t* studioHdr) override;
	bool ReloadQueuedModelMaterials() override;
	void SetCallback_GetLocalClientTime(float (*callback)()) override;
	void GetCurrentThreadId(unsigned int* threadID) override;
	void SetDebug_AddTriangleOverlay(void (*callback)(const Vector&, const Vector&, const Vector&, int, int, int, int, bool, float)) override;
	void* GetRenderState() override;
	protected:
	CStudioRenderContext() = delete;
	CStudioRenderContext(const CStudioRenderContext&) = delete;
	CStudioRenderContext& operator=(const CStudioRenderContext&) = delete;
	~CStudioRenderContext() override;
};

inline unsigned int(*CStudioRenderContext__GetMeshBatchRenderSetups)(CStudioRenderContext* thisptr, const studiohdr_t* pStudioHdr,
	const studiohwdata_t* pHardwareData, int nSkin, int nLod, unsigned int nFlags, void* pOut, int nMaxOut);


//-----------------------------------------------------------------------------
// Inline methods
//-----------------------------------------------------------------------------


#endif // STUDIORENDERCONTEXT_H
