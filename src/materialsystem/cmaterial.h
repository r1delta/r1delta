//===== Copyright 1996-2005, Valve Corporation, All rights reserved. ======//
//
// Purpose: Implementation of a material
//
//===========================================================================//
#pragma once

#include "imaterialinternal.h"
#include "tier0/platform.h"
#include "materialsystem/cmaterialstate.h"
struct RenderPassList_t;
//-----------------------------------------------------------------------------
// Material implementation
//-----------------------------------------------------------------------------
class CMaterial : public IMaterialInternal
{
public:
	// Members of the IMaterial interface
	const char  *GetName() const;
	IMaterialVar** GetVars();
	const char  *GetTextureGroupName() const;
	bool	IsPrecached( ) const;
	bool	IsPrecachedVars( ) const;


	PreviewImageRetVal_t GetPreviewImageProperties( int *width, int *height, 
				 				ImageFormat *imageFormat, bool* isTranslucent ) const;
	PreviewImageRetVal_t GetPreviewImage( unsigned char *data, int width, int height,
								ImageFormat imageFormat ) const;

	int			GetMappingWidth( );
	int			GetMappingHeight( );
	int			GetNumAnimationFrames( );

	bool		InMaterialPage( void );
	void		GetMaterialOffset( float *pOffset );
	void		GetMaterialScale( float *pOffset );
	IMaterial	*GetMaterialPage( void );

	void		IncrementReferenceCount( );
	void		DecrementReferenceCount( );
	int 		GetEnumerationID( ) const;
	void		GetLowResColorSample( float s, float t, float *color ) const;
	
	MaterialVarHandle_t FindVar( const char *name, int type, int flags = 0 ) override;
	MaterialVarHandle_t FindVarFast( const char *name, int type, tokencache_t *token ) override;

	// Sets new VMT shader parameters for the material
	virtual void		SetShaderAndParams( KeyValues *pKeyValues );

	bool				UsesEnvCubemap( void );
	bool				NeedsSoftwareSkinning( void );
	virtual bool		NeedsSoftwareLighting( void );
	bool				NeedsTangentSpace( void );
	bool				NeedsPowerOfTwoFrameBufferTexture( bool bCheckSpecificToThisFrame = true );
	bool				NeedsFullFrameBufferTexture( bool bCheckSpecificToThisFrame = true );
	virtual bool		IsUsingVertexID( ) const;

	// GR - Is lightmap alpha needed?
	bool	NeedsLightmapBlendAlpha( void );
	
	virtual void	AlphaModulate( float alpha );
	virtual void	ColorModulate( float r, float g, float b );
	virtual float	GetAlphaModulation();
	virtual void	GetColorModulation( float *color );

	void	SetMaterialVarFlag( int flag, bool on );
	bool	GetMaterialVarFlag( int flag ) const;

	bool	IsTranslucent();
	bool	IsTranslucentInternal( float fAlphaModulation ) const; //need to centralize the logic without relying on the *current* alpha modulation being that which is stored in m_pShaderParams[ALPHA].
	bool	IsTranslucentUnderModulation( float fAlphaModulation ) const;
	bool	IsAlphaTested();
	bool	IsVertexLit();
	virtual bool IsSpriteCard();

	void	GetReflectivity( Vector& reflect );
	bool	GetPropertyFlag( int type );

	// Is the material visible from both sides?
	bool	IsTwoSided();

	int		GetNumPasses( void );
	int		GetTextureMemoryBytes( void );

public:
	// stuff that is visible only from within the material system

	// constructor, destructor
	CMaterial() = delete;
	CMaterial( const CMaterial& ) = delete;
	CMaterial& operator=( const CMaterial& ) = delete;

	CBasePerMaterialContextData **GetContextData( int modulationFlags );

	StateSnapshot_t	GetSnapshotId( int modulation, int renderPass );
	unsigned char* GetInstanceCommandBuffer( int modulation );
	void		DrawMesh( VertexCompressionType_t vertexCompression, bool bIsAlphaModulating, bool bRenderingPreTessPatchMesh );
	void		Uncache( bool bPreserveVars = false );
	void		ReloadTextures( void );
private:
	void		Precache_Internal();
	bool		PrecacheVars_Internal( KeyValues *pKeyValues, KeyValues *pPatchKeyValues, CUtlVector<FileNameHandle_t> *pIncludes );
public:
	// If provided, pKeyValues and pPatchKeyValues should come from LoadVMTFile()
	void Precache();
	bool PrecacheVars( KeyValues *pKeyValues = NULL, KeyValues *pPatchKeyValues = NULL, CUtlVector<FileNameHandle_t> *pIncludes = NULL );

	void		SetMinLightmapPageID( int pageID );
	void		SetMaxLightmapPageID( int pageID );
	int			GetMinLightmapPageID( ) const;
	int			GetMaxLightmapPageID( ) const;
	void		SetNeedsWhiteLightmap( bool val );
	bool		GetNeedsWhiteLightmap( ) const;
	IShader *	GetShader() const;
	const char *GetShaderName() const;
	
	virtual void			DeleteIfUnreferenced();

	void		SetEnumerationID( int id );
	void		CallBindProxy( void *proxyData, ICallQueue *pCallQueue );
	bool		HasProxy( void ) const;

	// Sets the shader associated with the material
	void SetShader( const char *pShaderName );

	// Can we override this material in debug?
	bool NoDebugOverride() const;

	// Gets the vertex format
	VertexFormat_t GetVertexFormat() const;
	
	// diffuse bump lightmap?
	bool IsUsingDiffuseBumpedLighting() const;

	// lightmap?
	bool IsUsingLightmap() const;

	// Gets the vertex usage flags
	VertexFormat_t GetVertexUsage() const;

	// Debugs this material
	bool PerformDebugTrace() const;

	// Are we suppressed?
	bool IsSuppressed() const;

	// Do we use fog?
	bool UseFog( void ) const;
	
	// Should we draw?
	void ToggleSuppression();
	void ToggleDebugTrace();
	
	// Refresh material based on current var values
	void Refresh();
	void RefreshPreservingMaterialVars();

	// This computes the state snapshots for this material
	void RecomputeStateSnapshots();

	// Gets at the shader parameters
	int ShaderParamCount() const;
	IMaterialVar **GetShaderParams( void );

	void AddMaterialVar( IMaterialVar *pMaterialVar );

	virtual bool IsErrorMaterial() const;

	// Was this manually created (not read from a file?)
	virtual bool IsManuallyCreated() const;

	bool NeedsFixedFunctionFlashlight() const;

	virtual void MarkAsPreloaded( bool bSet );
	virtual bool IsPreloaded() const;

	virtual void ArtificialAddRef( void );
	virtual void ArtificialRelease( void );

	virtual void ReportVarChanged( IMaterialVar *pVar );
	virtual void ClearContextData( void );

	virtual uint32 GetChangeID() const;
	uint32 GetChangeTimestamp() const;

	bool IsRealTimeVersion( void ) const;
	virtual IMaterialInternal *GetRealTimeVersion( void );
	virtual IMaterialInternal *GetQueueFriendlyVersion( void );

	void DecideShouldReloadFromWhitelist( IFileList *pFilesToReload );
	void ReloadFromWhitelistIfMarked();
	bool WasReloadedFromWhitelist();

	void CompactMaterialVars();

	// Are any of the proxies attached to this material callable from the queued thread?
	bool HasQueueFriendlyProxies() const;

	bool SetTempExcluded( bool bSet, int nExcludedDimensionLimit );

	virtual int	GetReferenceCount() const;
	IMaterial* GetReplacementMaterial() override;
	const char* GetBaseTextureFileName() override;
	const char* GetBumpMapFileName() override;
	void GetMaterialOffsetAndScale(float* offset, float* scale) override;
	unsigned int MatchesMaterialTypeMask(unsigned int mask) override;
	unsigned int GetAlphaTestAndCullFlags() override;
	bool PrecacheMaterialVars() override;
	void SetUseFixedFunctionBakedLighting(bool enabled) override;
	MaterialVarHandle_t FindVarOfTypes(const char* name, const int* types, int count, int flags, int* selectedType) override;
	MaterialVarHandle_t FindFirstVar(int type) override;
	MaterialVarHandle_t FindNextVar(int type, MaterialVarHandle_t previous) override;
	const char* GetVarName(MaterialVarHandle_t handle) override;
	bool IsVarDefined(MaterialVarHandle_t handle) override;
	ITexture* GetTextureValue(MaterialVarHandle_t handle) override;
	IMaterial* GetMaterialValue(MaterialVarHandle_t handle) override;
	int GetIntValue(MaterialVarHandle_t handle) override;
	float GetFloatValue(MaterialVarHandle_t handle) override;
	const float* GetVecValue(MaterialVarHandle_t handle) override;
	void GetVec2Value(MaterialVarHandle_t handle, float* value) override;
	void GetVec3Value(MaterialVarHandle_t handle, float* value) override;
	void GetVec4Value(MaterialVarHandle_t handle, float* value) override;
	const char* GetStringValue(MaterialVarHandle_t handle) override;
	const float* GetMatrixValue(MaterialVarHandle_t handle) override;
	void SetUndefined(MaterialVarHandle_t handle) override;
	void SetStringValue(MaterialVarHandle_t handle, const char* value) override;
	void SetTextureValue(MaterialVarHandle_t handle, ITexture* value) override;
	void SetMaterialValue(MaterialVarHandle_t handle, IMaterial* value) override;
	void SetIntValue(MaterialVarHandle_t handle, int value) override;
	void SetFloatValue(MaterialVarHandle_t handle, float value) override;
	void SetVec2ValueFromArray(MaterialVarHandle_t handle, const float* value) override;
	void SetVec2Value(MaterialVarHandle_t handle, float x, float y) override;
	void SetVec3ValueFromArray(MaterialVarHandle_t handle, const float* value) override;
	void SetVec3Value(MaterialVarHandle_t handle, float x, float y, float z) override;
	void SetVec4ValueFromArray(MaterialVarHandle_t handle, const float* value) override;
	void SetVec4Value(MaterialVarHandle_t handle, float x, float y, float z, float w) override;
	void SetMatrixValue(MaterialVarHandle_t handle, const float* matrix) override;
	void SetTextureValueQueued(MaterialVarHandle_t handle, ITexture* value) override;
	void SetIntValueQueued(MaterialVarHandle_t handle, int value) override;
	void SetFloatValueQueued(MaterialVarHandle_t handle, float value) override;
	void CopyMaterialModulation(IMaterial* source) override;
	void GetMeshFormat(unsigned short* vertexFormat, unsigned short* indexFormat) const override;
	void UncacheIfUnused() override;
	int GetRenderStateForPass(unsigned int pass, int excludedFlags, MaterialRenderStatePass_t* state) override;
	int GetRenderStateForMesh(MaterialRenderStatePass_t* state) override;
	void GetDiffuseModulation(float* color) const override;

	// Native initialization/release entries retain nullable receivers.
	static char Initialize(CMaterial* pMaterial, KeyValues* pKeyValues, KeyValues* pPatchKeyValues, void* pPatches);
	static int64 ReleaseShader(CMaterial* pMaterial);
	static bool ShaderRecordGuardsEnabled(bool bRelease = false);

private:
	// Initializes, cleans up the shader params
	void CleanUpShaderParams();

	// Sets up an error shader when we run into problems.
	void SetupErrorShader();

	// Does this material have a UNC-file name?
	bool UsesUNCFileName() const;

	// Prints material flags.
	void PrintMaterialFlags( int flags, int flagsDefined );

	// Parses material flags
	bool ParseMaterialFlag( KeyValues* pParseValue, IMaterialVar* pFlagVar,
		IMaterialVar* pFlagDefinedVar, bool parsingOverrides, int& flagMask, int& overrideMask );

	// Computes the material vars for the shader
	int ParseMaterialVars( IShader* pShader, KeyValues& keyValues, 
		KeyValues* pOverride, bool modelDefault, IMaterialVar** ppVars );

	// Figures out the preview image for worldcraft
	char const*	GetPreviewImageName( );
	char const* GetPreviewImageFileName( void ) const;

	// Hooks up the shader, returns keyvalues of fallback that was used
	KeyValues* InitializeShader( KeyValues &keyValues, KeyValues &patchKeyValues );

	// Finds the flag associated with a particular flag name
	int FindMaterialVarFlag( char const* pFlagName ) const;

	// Initializes, cleans up the state snapshots
	bool InitializeStateSnapshots();
	void CleanUpStateSnapshots();

	// Initializes, cleans up the material proxy
	void InitializeMaterialProxy( KeyValues* pFallbackKeyValues );
	void CleanUpMaterialProxy();

	// Creates, destroys snapshots
	RenderPassList_t *CreateRenderPassList();
	void DestroyRenderPassList( RenderPassList_t *pPassList );

	// Grabs the texture width and height from the var list for faster access
	void PrecacheMappingDimensions( );

	// Gets the renderstate
	virtual ShaderRenderState_t *GetRenderState();

	// Do we have a valid renderstate?
	bool IsValidRenderState() const;

	// Get the material var flags
	int	GetMaterialVarFlags() const;
	void SetMaterialVarFlags( int flags, bool on );
	int	GetMaterialVarFlags2() const;
	void SetMaterialVarFlags2( int flags, bool on );

	// Returns a dummy material variable
	IMaterialVar*	GetDummyVariable();

	IMaterialVar*	GetShaderParam( int id );

	void			FindRepresentativeTexture( void );

	bool ShouldSkipVar( KeyValues *pMaterialVar, bool * pWasConditional );



private:
	enum
	{
		MATERIAL_NEEDS_WHITE_LIGHTMAP = 0x1,
		MATERIAL_IS_PRECACHED = 0x2,
		MATERIAL_VARS_IS_PRECACHED = 0x4,
		MATERIAL_VALID_RENDERSTATE = 0x8,
		MATERIAL_IS_MANUALLY_CREATED = 0x10,
		MATERIAL_USES_UNC_FILENAME = 0x20,
		MATERIAL_IS_PRELOADED = 0x40,
		MATERIAL_ARTIFICIAL_REFCOUNT = 0x80,
	};

	MaterialLoad::State_t m_NativeState;

protected:
	virtual ~CMaterial();
};
static_assert( sizeof( CMaterial ) == 0xD0 );
