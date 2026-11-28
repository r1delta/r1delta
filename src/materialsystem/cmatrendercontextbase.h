//========== Copyright (c) 2005, Valve Corporation, All rights reserved. ========
//
// Purpose:
//
//=============================================================================

#ifndef CMATRENDERCONTEXTBASE_H
#define CMATRENDERCONTEXTBASE_H

#if defined( _WIN32 )
#pragma once
#endif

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
class CMatRenderContextBase : public CRefCounted1<IMatRenderContextInternal>
{
public:
	virtual void InitializeFrom(CMatRenderContextBase* initialState);

	InitReturnVal_t							Init();
	void									Shutdown();
	void									CompactMemory();

	void SetFrameTime(float frameTime) override;

	ICallQueue *							GetCallQueue();
	CMatCallQueue *							GetCallQueueInternal();

	ITexture* GetRenderTarget() override;
	ITexture* GetRenderTargetEx(int renderTargetID) override;

	IMaterialInternal* GetCurrentMaterialInternal() const override;
	void							SetCurrentMaterialInternal(IMaterialInternal* pCurrentMaterial);
	IMaterial* GetCurrentMaterial() override;
	void* GetCurrentProxy() override;
	void SetCurrentProxy(void* proxy) override;

	void Bind(IMaterial* material, void* proxyData) override;
	void BindLightmapPage(int lightmapPageID) override;
	void									BindLocalCubemap( ITexture *pTexture );

	// matrix api
	void									MatrixMode( MaterialMatrixMode_t);
	void									PushMatrix();
	void									PopMatrix();
	void									LoadMatrix( const VMatrix& matrix );
	void									LoadMatrix( const matrix3x4_t& matrix );
	void									MultMatrix( const VMatrix& matrix );
	void									MultMatrixLocal( const VMatrix& matrix );
	void									MultMatrix( const matrix3x4_t& matrix );
	void									MultMatrixLocal( const matrix3x4_t& matrix );
	void									GetMatrix( MaterialMatrixMode_t matrixMode, VMatrix *pMatrix );
	void									GetMatrix( MaterialMatrixMode_t matrixMode, matrix3x4_t *pMatrix );
	void									LoadIdentity();
	void									Ortho( double, double, double, double, double, double);
	void									PerspectiveX( double, double, double, double);
	void									PerspectiveOffCenterX( double, double, double, double, double, double, double, double );
	void									PickMatrix( int, int, int, int);
	void									Rotate( float, float, float, float);
	void									Translate( float, float, float);
	void									Scale( float, float, float);
	// end matrix api

	// Set the current texture that is a copy of the framebuffer.
	void SetFrameBufferCopyTexture(ITexture* texture, int textureIndex) override;
	ITexture* GetFrameBufferCopyTexture(int textureIndex) override;

	void									SetHeightClipMode( MaterialHeightClipMode_t mode );
	MaterialHeightClipMode_t				GetHeightClipMode( void );
	void									SetHeightClipZ( float z );

	bool EnableClipping(bool enable) override;

	void SetRenderTarget(ITexture* texture) override;
	void SetRenderTargetEx(int renderTargetID, ITexture* texture, bool resetViewport, unsigned int slice) override;

	void Viewport(int x, int y, int width, int height) override;
	void PushRenderTargetAndViewport() override;
	void PopRenderTargetAndViewport() override;

	void									SyncMatrices();
	void									SyncMatrix( MaterialMatrixMode_t );
	const VMatrix &							AccessCurrentMatrix() const;
	unsigned short GetLightmapTexture(int page, int layer) override;
	unsigned short GetPaintmapTexture(int page) override;

	void							UpdateHeightClipUserClipPlane( void );
	virtual void ApplyCustomClipPlanes();

	float									ComputePixelDiameterOfSphere( const Vector& origin, float flRadius );
	float									ComputePixelWidthOfSphere( const Vector& origin, float flRadius ); // FIXME: REMOVE THIS FUNCTION!

	void							GetWorldSpaceCameraPosition( Vector *pCameraPos );
	void							GetWorldSpaceCameraVectors( Vector *pVecForward, Vector *pVecRight, Vector *pVecUp );

	Vector									GetToneMappingScaleLinear();

	// Inherited from IMaterialSystemInternal
	int GetLightmapPage() override;

	virtual void* LockRenderData(int sizeInBytes);
	virtual void UnlockRenderData(void* data);
	virtual void AddRefRenderData();
	virtual void ReleaseRenderData();
	virtual bool IsRenderData(const void* data) const;
	void MarkRenderDataUnused(bool beginFrame) override;
	int										RenderDataSizeUsed() const;
	
	// debugging
	void PrintfVA(char* format, va_list args) override;
	void Printf(const char* format, ...) override;
	float Knob(char* name, float* value) override;
	
protected:
	enum MatrixStackFlags_t
	{
		MSF_DIRTY		= ( 1 << 0 ),
		MSF_IDENTITY	= ( 1 << 1 ),
	};

	struct MatrixStackItem_t
	{
		VMatrix matrix;
		unsigned flags;
	};

	struct RenderTargetStackElement_t
	{
		// The render target
		ITexture *m_pRenderTargets[MAX_RENDER_TARGETS];

		// Optional depth texture (used for shadow mapping)
		ITexture *m_pDepthTexture;

		// Viewport dimensions
		int m_nViewX;
		int m_nViewY;
		int m_nViewW;
		int m_nViewH;
	};

	struct ScissorRectStackElement_t
	{
		int nLeft;
		int nTop;
		int nRight;
		int nBottom;
	};

	struct PlaneStackElement
	{
		float fValues[4];
		bool bHack_IsHeightClipPlane; //used to hack in compatibility between the user clip planes and the existing height clip plane code
		//I'm doing the hack this way to retain modder's flexibility to mess with clip plane ordering so that they can make special hacks on their side if necessary
		PlaneStackElement( void ) : bHack_IsHeightClipPlane( false ) { };
	};

protected:
	virtual void CommitRenderTargetAndViewport();
	void RecomputeViewState();
	void RecomputeViewProjState();
	void CurrentMatrixChanged();
	virtual void OnRenderDataUnreferenced();

	static CMemoryStack					sm_RenderData[2];
	static int							sm_nRenderLockCount;
	static int							sm_nRenderStack;
	static MemoryStackMark_t			sm_nRenderCurrentAllocPoint;
	static int							sm_nInitializeCount;

	

	public:
	void SetDefaultRenderTarget() override;
	void SetRenderTargetAndViewport(ITexture* texture) override;
	void SetRenderTargetAndViewportWithDepthTexture(ITexture* texture, ITexture* depthTexture, const Rect_t& viewport, unsigned int slice) override;
	void SetRenderTargetAndViewportWithDepthSurface(ITexture* texture, ITexture* depthTexture, const Rect_t& viewport, unsigned int slice) override;
	void SetRenderTargetWithDepth(ITexture* texture) override;
	bool IsExposureEnabled() override;
	void ResetCurrentMaterialInternal() override;
	protected:
	CMatRenderContextBase() = delete;
	CMatRenderContextBase(const CMatRenderContextBase&) = delete;
	CMatRenderContextBase& operator=(const CMatRenderContextBase&) = delete;
	~CMatRenderContextBase() override;
};

#endif // CMATRENDERCONTEXTBASE_H
