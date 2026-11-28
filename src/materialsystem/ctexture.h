//========= Copyright (c) Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
//=====================================================================================//
#pragma once
#include "tier0/platform.h"
#include "itextureinternal.h"
#include "filesystem.h"
#include "filesystem/IQueuedLoader.h"
struct AsyncTextureContext_t;
//-----------------------------------------------------------------------------
// Base texture class
//-----------------------------------------------------------------------------

class CTexture : public ITextureInternal
{
public:
	CTexture() = delete;
	CTexture( const CTexture& ) = delete;
	CTexture& operator=( const CTexture& ) = delete;

	virtual const char *GetName( void ) const;
	const char *GetTextureGroupName( void ) const;

	// Stats about the texture itself
	virtual ImageFormat GetImageFormat() const;
	virtual int GetMappingWidth() const;
	virtual int GetMappingHeight() const;
	virtual int GetActualWidth() const;
	virtual int GetActualHeight() const;
	virtual int GetNumAnimationFrames() const;
	virtual bool IsTranslucent() const;
	void GetReflectivity( Vector& reflectivity );

	// Reference counting
	virtual void IncrementReferenceCount( int vpkDepth = 0 );
	virtual void DecrementReferenceCount( int vpkDepth = 0 );
	virtual int GetReferenceCount() const;

	// Used to modify the texture bits (procedural textures only)
	virtual void SetTextureRegenerator( ITextureRegenerator *pTextureRegen, bool releaseExisting = true );

	// Little helper polling methods
	virtual bool IsNormalMap( ) const;
	virtual bool IsCubeMap( void ) const;
	virtual bool IsRenderTarget( ) const;
	bool IsTempRenderTarget( void ) const;
	virtual bool IsProcedural() const;
	virtual bool IsMipmapped() const;
	virtual bool IsError() const;
	bool IsDefaultPool() const;

	// For volume textures
	virtual bool IsVolumeTexture() const;
	virtual int GetMappingDepth() const;
	virtual int GetActualDepth() const;

	// Various ways of initializing the texture
	void InitFileTexture( const char *pTextureFile, const char *pTextureGroupName );
	void InitProceduralTexture( const char *pTextureName, const char *pTextureGroupName, int w, int h, int d, ImageFormat fmt, int nFlags );

	// Releases the texture's hw memory
	void Release();

	virtual void OnRestore();

	// Sets the filtering modes on the texture we're modifying
	void SetFilteringAndClampingMode();
	void Download( Rect_t *pRect = NULL, int nAdditionalCreationFlags = 0, CUtlBuffer *pSource = NULL );

	// Loads up information about the texture 
	virtual void Precache();

	// FIXME: Bogus methods... can we please delete these?
	virtual void GetLowResColorSample( float s, float t, float *color ) const;

	// Gets texture resource data of the specified type.
	// Params:
	//		eDataType		type of resource to retrieve.
	//		pnumBytes		on return is the number of bytes available in the read-only data buffer or is undefined
	// Returns:
	//		pointer to the resource data, or NULL. Note that the data from this pointer can disappear when
	// the texture goes away - you want to copy this data!
	virtual void *GetResourceData( uint32 eDataType, size_t *pNumBytes ) const;

	virtual int GetApproximateVidMemBytes( void ) const;

	// Stretch blit the framebuffer into this texture.
	virtual void CopyFrameBufferToMe( int nRenderTargetID = 0, Rect_t *pSrcRect = NULL, Rect_t *pDstRect = NULL );
	void CopyMeToFrameBuffer( int nRenderTargetID = 0, Rect_t *pSrcRect = NULL, Rect_t *pDstRect = NULL );

	virtual ITexture *GetEmbeddedTexture( int nIndex );

	// Get the shaderapi texture handle associated w/ a particular frame
	virtual ShaderAPITextureHandle_t GetTextureHandle( int nFrame );
	virtual ShaderAPITextureHandle_t GetDepthTextureHandle();

	// Sets the texture as the render target
	virtual void BindFrame( int sampler1, int nBindFlags, int nFrame, int sampler2 = -1 );
	virtual void Bind( int sampler, int nBindFlags );
	virtual void BindVertexTexture( int stage, int nFrame );

	// Set this texture as a render target	
	bool SetRenderTarget( int nRenderTargetID );

	// Set this texture as a render target (optionally set depth texture as depth buffer as well)
	bool SetRenderTarget( int nRenderTargetID, ITexture *pDepthTexture);

	virtual void MarkAsPreloaded( bool bSet );
	virtual bool IsPreloaded() const;

	virtual void MarkAsExcluded( bool bSet, int nDimensionsLimit );
	virtual bool UpdateExcludedState();

	// Retrieve the vtf flags mask
	virtual unsigned int GetFlags( void ) const;

	virtual void ForceLODOverride( int iNumLodsOverrideUpOrDown );
	void ForceExcludeOverride( int iExcludeOverride );

	void GetFilename( char *pOut, int maxLen ) const;
	virtual void ReloadFilesInList( IFileList *pFilesToReload );

#ifdef _PS3
	virtual void Ps3gcmRawBufferAlias( char const *pRTName );
#endif

	bool MarkAsTempExcluded( bool bSet, int nExcludedDimensionLimit );

	bool IsTempExcluded() const;
	bool CanBeTempExcluded() const;

	bool FinishAsyncDownload( AsyncTextureContext_t *pContext, void *pData, int nNumReadBytes, bool bAbort, float flMaxTimeMs );

	bool IsForceExcluded() const;
	bool ClearForceExclusion();

	bool IsAsyncDone() const;

protected:
	bool IsDepthTextureFormat( ImageFormat fmt );
	void ReconstructTexture( void *pSourceData = NULL, int nSourceDataSize = 0 );
	void ReconstructPartialTexture( const Rect_t *pRect );
	bool HasBeenAllocated() const;
	void WriteDataToShaderAPITexture( int nFrameCount, int nFaceCount, int nFirstFace, int nMipCount, IVTFTexture *pVTFTexture, ImageFormat fmt );

	// Initializes/shuts down the texture
	void Init( int w, int h, int d, ImageFormat fmt, int iFlags, int iFrameCount );
	void Shutdown();

	// Sets the texture name
	void SetName( const char* pName );

	// Assigns/releases texture IDs for our animation frames
	void AllocateTextureHandles();
	void ReleaseTextureHandles();

	// Calculates info about whether we can make the texture smaller and by how much
	// Returns the number of skipped mip levels
	int ComputeActualSize( bool bIgnorePicmip = false, IVTFTexture *pVTFTexture = NULL );

	// Computes the actual format of the texture given a desired src format
	ImageFormat ComputeActualFormat( ImageFormat srcFormat );

	// Compute the actual mip count based on the actual size
	int ComputeActualMipCount( ) const;

	// Creates/releases the shader api texture
	bool AllocateShaderAPITextures();
	void FreeShaderAPITextures();

	// Download bits
	void DownloadTexture( Rect_t *pRect, void *pSourceData = NULL, int nSourceDataSize = 0 );
	bool DownloadAsyncTexture( AsyncTextureContext_t *pContext, void *pSourceData, int nSourceDataSize, float flMaxTimeMs );
	void ReconstructTextureBits( Rect_t *pRect );

	// Gets us modifying a particular frame of our texture
	void Modify( int iFrame );

	// Sets the texture clamping state on the currently modified frame
	void SetWrapState( );

	// Sets the texture filtering state on the currently modified frame
	void SetFilterState();

	// Loads the texture bits from a file. Optionally provides absolute path
	IVTFTexture *LoadTexttureBitsFromFileOrData( void *pSourceData, int nSourceDataSize, char **pResolvedFilename );
	IVTFTexture *LoadTextureBitsFromFile( char *pCacheFileName, char **pResolvedFilename );
	IVTFTexture *LoadTextureBitsFromData( char *pCacheFileName, void *pSourceData, int nSourceDataSize );
	IVTFTexture *HandleFileLoadFailedTexture( IVTFTexture *pVTFTexture );

	// Generates the procedural bits
	IVTFTexture *ReconstructProceduralBits( );
	IVTFTexture *ReconstructPartialProceduralBits( const Rect_t *pRect, Rect_t *pActualRect );

	// Sets up debugging texture bits, if appropriate
	bool SetupDebuggingTextures( IVTFTexture *pTexture );

	// Generate a texture that shows the various mip levels
	void GenerateShowMipLevelsTextures( IVTFTexture *pTexture );

	// Generate a RGBA 128 128 128 255 gray texture
	void GenerateGrayTexture( IVTFTexture *pTexture );

	void Cleanup( void );

	// Converts a source image read from disk into its actual format
	bool ConvertToActualFormat( IVTFTexture *pTexture );

	// Builds the low-res image from the texture 
	void LoadLowResTexture( IVTFTexture *pTexture );
	void CopyLowResImageToTexture( IVTFTexture *pTexture );
	
	void GetDownloadFaceCount( int &nFirstFace, int &nFaceCount );
	void ComputeMipLevelSubRect( const Rect_t* pSrcRect, int nMipLevel, Rect_t *pSubRect );

	IVTFTexture *GetScratchVTFTexture();
	IVTFTexture *GetScratchVTFAsyncTexture();

	int GetOptimalReadBuffer( FileHandle_t hFile, int nFileSize, CUtlBuffer &optimalBuffer );
	void FreeOptimalReadBuffer( int nMaxSize );

	void ApplyRenderTargetSizeMode( int &width, int &height, ImageFormat fmt );

	virtual bool IsMultiRenderTarget( void ) const;

	void LoadResourceData( IVTFTexture *pTexture );
	void FreeResourceData();

protected:
	char m_Unknown08[0x30];
	unsigned short m_nFrameCount;
	friend struct CTextureLayoutCheck;
	~CTexture() override;
public:
	void InitRenderTarget( const char *pRTName, int w, int h, RenderTargetSizeMode_t sizeMode, 
		ImageFormat fmt, RenderTargetType_t type, unsigned int textureFlags,
		unsigned int renderTargetFlags );
	
	virtual void DeleteIfUnreferenced();

#if defined( _GAMECONSOLE )
	virtual bool ClearTexture( int r, int g, int b, int a );
#endif

#if defined( _X360 )
	virtual bool CreateRenderTargetSurface( int width, int height, ImageFormat format, bool bSameAsTexture, RTMultiSampleCount360_t multiSampleCount = RT_MULTISAMPLE_NONE );
#endif

	void FixupTexture( const void *pData, int nSize, LoaderError_t loaderError );

	void SwapContents( ITexture *pOther );

protected:
	// private data, generally from VTF resource extensions
	struct DataChunk
	{
		void Allocate( unsigned int numBytes ) 
		{
			m_pvData = new unsigned char[ numBytes ];
			m_numBytes = numBytes;
		}
		void Deallocate() const { delete [] m_pvData; }
		
		unsigned int m_eType;
		unsigned int m_numBytes;
		unsigned char *m_pvData;
	};

private:
	bool ScheduleExcludeAsyncDownload();
	bool ScheduleAsyncDownload();
	public:
	unsigned short GetFrameCount() const { return m_nFrameCount; }
	void LoadTextureBits( void *pHeaderBuffer );
	void LoadTextureHeader();
	static char AllocateGfxAPITextures( CTexture *pTexture, int64 pDescriptorArray, int nImageFormat );
	int64 AllocateGfxAPITextures_RT( int64 pDescriptorArray, int nFormat, int nDepth, int nCount, int nFlags );
	int GetCount() const override;
	bool PriorVPKReloadFailed() const override;
	void SetPriorVPKReloadFailed() override;
	uint32 GetTexRefPrecachedPakDepthMask() const override;
	bool IsNullRenderTarget() const override;
	bool IsArray() const override;
	void ForceDimensionOverride( int dimensionLimit ) override;
	void CopyToStagingTexture( ITexture *pDstTex ) override;
	void GetRenderTargetHandles( unsigned int nRenderTargetID, ShaderAPITextureHandle_t *pColor, ShaderAPITextureHandle_t *pDepth ) override;
};
struct CTextureLayoutCheck
{
	static_assert( offsetof( CTexture, m_nFrameCount ) == 0x38 );
};
