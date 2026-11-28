#ifndef MATERIALSYSTEM_NODX_H
#define MATERIALSYSTEM_NODX_H

#include "tier0/platform.h"
#include "materialsystem/imaterialsystem.h"

// SDK headless provider, not a native CMatRenderContext allocation.
// Implements all 190 public slots with the existing zero/no-output-write policy.
// The compiler owns the vptr; native direct reads retain 512 zero field bytes.
constexpr size_t DEDICATED_RENDER_CONTEXT_FIELD_BYTES = 0x200;

class CDedicatedRenderContext final : public IMatRenderContext
{
public:
	int AddRef() override { return 0; } // 0
	int Release() override { return 0; } // 1
	void BeginRender() override {} // 2
	void EndRender() override {} // 3
	void Flush(bool) override {} // 4
	void BindLocalCubemap(ITexture*) override {} // 5
	void PushLocalCubemap(ITexture*) override {} // 6
	void PopLocalCubemap() override {} // 7
	void SetDefaultRenderTarget() override {} // 8
	void SetRenderTargetAndViewport(ITexture*) override {} // 9
	void SetRenderTargetAndViewportWithDepthTexture(ITexture*, ITexture*, const Rect_t&, unsigned int) override {} // 10
	void SetRenderTargetAndViewportWithDepthSurface(ITexture*, ITexture*, const Rect_t&, unsigned int) override {} // 11
	void SetRenderTargetWithDepth(ITexture*) override {} // 12
	void SetRenderTarget(ITexture*) override {} // 13
	ITexture* GetRenderTarget() override { return {}; } // 14
	void GetRenderTargetDimensions(int&, int&) const override {} // 15
	void Bind(IMaterial*, void*) override {} // 16
	void BindLightmapPage(int) override {} // 17
	void SetDLightArray(unsigned int, MaterialDynamicLight*) override {} // 18
	void SetDLightBits(unsigned int) override {} // 19
	void DepthRange(float, float) override {} // 20
	void ClearBuffers(bool, bool, bool) override {} // 21
	void ReadPixels(int, int, int, int, unsigned char*, ImageFormat) override {} // 22
	void SetLightingState(const MaterialLightingState_t&) override {} // 23
	void SetShadowDepthParams(float) override {} // 24
	void SetWorldGlobalLights(dworldlight_t*, unsigned int) override {} // 25
	unsigned short AllocateGlobalLight() override { return {}; } // 26
	void ReleaseGlobalLight(unsigned short) override {} // 27
	void UpdateWorldLightOriginNormal(unsigned short, const dworldlight_t*) override {} // 28
	void AddGlobalLightRecreateCallback(void (*)(void*), void*) override {} // 29
	void RemoveGlobalLightRecreateCallback(void (*)(void*), void*) override {} // 30
	void SetGlobalLightShadowMap(ITexture*) override {} // 31
	void SetGlobalLightShadowInfo(unsigned short, const matrix3x4_t*, int) override {} // 32
	void DoZPostProcess() override {} // 33
	void DisplayLightcullOverlay() override {} // 34
	void CopyRenderTargetToTexture(ITexture*) override {} // 35
	void SetFrameBufferCopyTexture(ITexture*, int) override {} // 36
	ITexture* GetFrameBufferCopyTexture(int) override { return {}; } // 37
	void PushIdentity(MaterialMatrixMode_t) override {} // 38
	void PushCopy(MaterialMatrixMode_t) override {} // 39
	void PushMatrix3x4(MaterialMatrixMode_t, const matrix3x4_t&) override {} // 40
	void PushMatrix4x4(MaterialMatrixMode_t, const VMatrix&) override {} // 41
	void PushMatrixMult(MaterialMatrixMode_t, const VMatrix&) override {} // 42
	void PopMatrix(MaterialMatrixMode_t) override {} // 43
	void LoadIdentity(MaterialMatrixMode_t) override {} // 44
	void LoadMatrix3x4(MaterialMatrixMode_t, const matrix3x4_t&) override {} // 45
	void LoadMatrix4x4(MaterialMatrixMode_t, const VMatrix&) override {} // 46
	void Viewport(int, int, int, int) override {} // 47
	void GetViewport(int&, int&, int&, int&) const override {} // 48
	void CullMode(MaterialCullMode_t) override {} // 49
	void FlipCullMode() override {} // 50
	void SetFog(const MaterialFogDesc_t*) override {} // 51
	void PushFog(const MaterialFogDesc_t*) override {} // 52
	void PopFog() override {} // 53
	void PushCSMEnabled(bool) override {} // 54
	void PopCSMEnabled() override {} // 55
	void AllowMSAARendering(bool) override {} // 56
	void BindCommonLightingTextures() override {} // 57
	void UnbindCommonLightingTextures() override {} // 58
	void SetCloudMaskUseWhite(bool) override {} // 59
	void EnableUserClipTransformOverride(bool) override {} // 60
	void SetNumBoneWeights(int) override {} // 61
	bool CreateStaticVertexBuffer(VertexStreamIndex_t, unsigned int, unsigned int, uint64, const void*, TextureGroup_t, VertexBufferRef_t*) override { return {}; } // 62
	void DestroyStaticVertexBuffer(VertexBufferRef_t*) override {} // 63
	void UpdateStaticVertexBuffer(VertexBufferRef_t*, unsigned int, unsigned int, const void*) override {} // 64
	bool CreateStaticIndexBuffer(unsigned int, const unsigned short*, TextureGroup_t, IndexBufferRef_t*) override { return {}; } // 65
	void DestroyStaticIndexBuffer(IndexBufferRef_t*) override {} // 66
	void PushDynamicGeoPool(DynGeoPool) override {} // 67
	void PopDynamicGeoPool() override {} // 68
	void* MapDynamicVertices(unsigned int, DynVtxRange_s*) override { return {}; } // 69
	void* MapAllDynamicVertices(DynVtxRange_s*) override { return {}; } // 70
	void UnmapDynamicVertices(unsigned int) override {} // 71
	unsigned short* MapDynamicIndices(unsigned int, DynIdxRange_s*) override { return {}; } // 72
	unsigned short* MapAllDynamicIndices(DynIdxRange_s*) override { return {}; } // 73
	void UnmapDynamicIndices(unsigned int) override {} // 74
	void DrawDynamic(DynVtxRange_s*, DynIdxRange_s*) override {} // 75
	void DrawDynamicEx(DynVtxRange_s*, DynIdxRange_s*, Vector4D*, MaterialPrimitiveType_t) override {} // 76
	void DrawDynamicUsingIB(DynVtxRange_s*, IndexBufferRef_t*, unsigned int, unsigned int, Vector4D*) override {} // 77
	void DrawDynamicUsingVB(VertexBufferRef_t*, unsigned int, DynIdxRange_s*, Vector4D*) override {} // 78
	void DrawDynamicWorld(VertexBufferRef_t*, unsigned int, DynIdxRange_s*) override {} // 79
	void DrawDynamicPoly(DynVtxRange_s*, Vector4D*) override {} // 80
	void DrawDynamicQuads(DynVtxRange_s*, Vector4D*) override {} // 81
	void DrawDynamicTris(DynVtxRange_s*, Vector4D*) override {} // 82
	void DrawDynamicTriStrip(DynVtxRange_s*, Vector4D*) override {} // 83
	void DrawDynamicLines(DynVtxRange_s*, Vector4D*) override {} // 84
	void DrawDynamicPoints(DynVtxRange_s*, Vector4D*) override {} // 85
	void DrawStatic(VertexBufferRef_t*, unsigned int, IndexBufferRef_t*, unsigned int, unsigned int, Vector4D*) override {} // 86
	int SelectionMode(bool) override { return {}; } // 87
	void SelectionBuffer(unsigned int*, int) override {} // 88
	void ClearSelectionNames() override {} // 89
	void LoadSelectionName(int) override {} // 90
	void PushSelectionName(int) override {} // 91
	void PopSelectionName() override {} // 92
	void ClearColor3ub(unsigned char, unsigned char, unsigned char) override {} // 93
	void ClearColor4ub(unsigned char, unsigned char, unsigned char, unsigned char) override {} // 94
	void ClearColor(float, float, float, float) override {} // 95
	void SetClearColorToFogColor() override {} // 96
	void OverrideDepthEnable(bool, bool, bool) override {} // 97
	void DrawScreenSpaceQuad(IMaterial*) override {} // 98
	void SyncToken(const char*) override {} // 99
	OcclusionQueryObjectHandle_t__* CreateOcclusionQueryObject() override { return {}; } // 100
	void DestroyOcclusionQueryObject(OcclusionQueryObjectHandle_t__*) override {} // 101
	void BeginOcclusionQueryDrawing(OcclusionQueryObjectHandle_t__*) override {} // 102
	void EndOcclusionQueryDrawing(OcclusionQueryObjectHandle_t__*) override {} // 103
	int OcclusionQuery_GetNumPixelsRendered(OcclusionQueryObjectHandle_t__*) override { return {}; } // 104
	void IssueVisibilityQueries(VisQueryRect*, unsigned int, void (*)(const float*, unsigned int, void*), void*) override {} // 105
	bool IsCascadedShadowMapping() const override { return {}; } // 106
	void SetCascadedShadowMapping(bool) override {} // 107
	void SetCascadedShadowMappingTexture(ITexture*) override {} // 108
	void SetCascadedShadowMappingState(const CascadedShadowMappingState_t&) override {} // 109
	void SetViewmodelSelfshadow(int) override {} // 110
	void ResetOcclusionQueryObject(OcclusionQueryObjectHandle_t__*) override {} // 111
	void ReadPixelsAndStretch(Rect_t*, Rect_t*, unsigned char*, ImageFormat, int) override {} // 112
	void ReadPixelsToTempTexture(Rect_t*, bool) override {} // 113
	void StretchTempTextureToBuffer(Rect_t*, Rect_t*, unsigned char*) override {} // 114
	void StretchTempTextureToBuffer_Finish() override {} // 115
	void GetWindowSize(int&, int&) const override {} // 116
	int GetLetterboxOffset() override { return {}; } // 117
	void GetFrameTimings(FrameTimings_t*) override {} // 118
	void RecordInputStartTiming(double) override {} // 119
	void DrawScreenSpaceRectangle(IMaterial*, int, int, int, int, float, float, float, float, int, int, void*, int, int) override {} // 120
	void LoadBoneMatrixArray(MaterialBoneMatrixArrayHeader*, matrix3x4_t*) override {} // 121
	void PushRenderTargetAndViewport() override {} // 122
	void PopRenderTargetAndViewport() override {} // 123
	void CopyTexture(ITexture*, ITexture*, int) override {} // 124
	void CopyRenderTargetToTextureEx(ITexture*, int, Rect_t*, Rect_t*) override {} // 125
	void ResetResolveFlag(unsigned int) override {} // 126
	void SetFloatRenderingParameter(int, float) override {} // 127
	void SetIntRenderingParameter(int, int) override {} // 128
	void SetVectorRenderingParameter(int, const Vector&) override {} // 129
	void SetStencilState(const ShaderStencilState_t&) override {} // 130
	void ClearStencilBufferRectangle(int, int, int, int, int) override {} // 131
	void SetRenderTargetEx(int, ITexture*, bool, unsigned int) override {} // 132
	void PushCustomClipPlane(const float*) override {} // 133
	void PopCustomClipPlane() override {} // 134
	int GetMaxVerticesToRender(IMaterial*) override { return {}; } // 135
	int GetMaxIndicesToRender() override { return {}; } // 136
	int VertexFormatSize(uint64) override { return {}; } // 137
	void DisableAllLocalLights() override {} // 138
	bool EnableClipping(bool) override { return {}; } // 139
	void BeginPIXEvent(unsigned long, const char*) override {} // 140
	void EndPIXEvent() override {} // 141
	void SetPIXMarker(unsigned long, const char*) override {} // 142
	void ResetToneMappingScale(int, float) override {} // 143
	void DisableExposure() override {} // 144
	void SetToneMappingScale(int, float) override {} // 145
	void EnableExposure(int) override {} // 146
	bool IsExposureEnabled() override { return {}; } // 147
	void UpdateToneMappingScale(int, float, float) override {} // 148
	void UpdateToneMappingGoal(int) override {} // 149
	void DrawToneMappingHistogram(int) override {} // 150
	void SetToneMappingUseStencil(int, bool) override {} // 151
	void PerformFullScreenStencilOperation() override {} // 152
	void PushScissorRect(int, int, int, int) override {} // 153
	void PopScissorRect() override {} // 154
	void SetLightingOrigin(Vector) override {} // 155
	IMaterial* GetCurrentMaterial() override { return {}; } // 156
	int GetCurrentNumBones() const override { return {}; } // 157
	void* GetCurrentProxy() override { return {}; } // 158
	void EnableColorCorrection(bool) override {} // 159
	ColorCorrectionHandle_t AddLookup(const char*) override { return {}; } // 160
	bool RemoveLookup(ColorCorrectionHandle_t) override { return {}; } // 161
	void LockLookup(ColorCorrectionHandle_t) override {} // 162
	void LoadLookup(ColorCorrectionHandle_t, const char*) override {} // 163
	void UnlockLookup(ColorCorrectionHandle_t) override {} // 164
	void SetLookupWeight(ColorCorrectionHandle_t, float) override {} // 165
	void ResetLookupWeights() override {} // 166
	void SetResetable(ColorCorrectionHandle_t, bool) override {} // 167
	void SetFullScreenDepthTextureValidityFlag(bool) override {} // 168
	void SetNonInteractiveLogoTexture(ITexture*, float, float, float, float) override {} // 169
	void SetNonInteractivePacifierTexture(ITexture*, float, float, float) override {} // 170
	void SetNonInteractiveTempFullscreenBuffer(ITexture*, MaterialNonInteractiveMode_t) override {} // 171
	void EnableNonInteractiveMode(MaterialNonInteractiveMode_t) override {} // 172
	void RefreshFrontBufferNonInteractive() override {} // 173
	void FlipCulling(bool) override {} // 174
	void DrawInstances(int, const MeshInstanceData_t*) override {} // 175
	void DrawMultiple(int, const MeshInstanceData_t*) override {} // 176
	void DrawInstancesUsingMeshes(unsigned int, MeshBatchInstance*, unsigned int, MeshBatchRenderSetup*) override {} // 177
	void OverrideAlphaWriteEnable(bool, bool) override {} // 178
	void OverrideColorWriteEnable(bool, bool) override {} // 179
	void ClearBuffersObeyStencilEx(bool, bool, bool) override {} // 180
	int GetSubDBufferWidth() override { return {}; } // 181
	float* LockSubDBuffer(int) override { return {}; } // 182
	void UnlockSubDBuffer() override {} // 183
	void UpdateGameTime(float) override {} // 184
	void UpdateSunAndSky(const Vector&, const Vector&, const Vector&) override {} // 185
	void PrintfVA(char*, va_list) override {} // 186
	void Printf(const char*, ...) override {} // 187
	float Knob(char*, float*) override { return {}; } // 188
	void DrawBatch(MaterialPrimitiveType_t, int, int) override {} // 189

private:
	uint8 m_Fields[DEDICATED_RENDER_CONTEXT_FIELD_BYTES] = {};
};

static_assert(sizeof(CDedicatedRenderContext) == sizeof(void*) + DEDICATED_RENDER_CONTEXT_FIELD_BYTES);

#endif // MATERIALSYSTEM_NODX_H
