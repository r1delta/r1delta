//========== Copyright (c) 2005, Valve Corporation, All rights reserved. ========
//
// Purpose:
//
//===============================================================================

#ifndef IMATRENDERCONTEXTINTERNAL_H
#define IMATRENDERCONTEXTINTERNAL_H

#if defined( _WIN32 )
#pragma once
#endif

#include "materialsystem/imaterialsystem.h"
#include "shaderapi/ishaderapi.h"
#include "materialsystem/imorph.h"
class CPrimList;
class CMatCallQueue;

// typedefs to allow use of delegation macros
typedef Vector4D LightCube_t[6];


abstract_class IMatRenderContextInternal : public IMatRenderContext
{
	// For now, stuck implementing these until IMaterialSystem is reworked
	bool Connect(CreateInterfaceFn) { return true; }
	void Disconnect(void) {}
	void *QueryInterface(const char *pszInterface) { return NULL;	}
	InitReturnVal_t Init(void) { return INIT_OK; }
	void Shutdown(void) {}

public:
	virtual float GetFloatRenderingParameter(int parm_number) const = 0;
	virtual int GetIntRenderingParameter(int parm_number) const = 0;
	virtual Vector GetVectorRenderingParameter(int parm_number) const = 0;

	virtual void SwapBuffers() = 0;

	virtual void ResetCurrentMaterialInternal() = 0;
	virtual IMaterialInternal* GetCurrentMaterialInternal() const = 0;
	virtual int GetLightmapPage() = 0;
	virtual void GetLightmapDimensions( int *, int *) = 0;
	virtual ITexture *GetRenderTargetEx( int ) = 0;
	virtual void DrawClearBufferQuad( unsigned char, unsigned char, unsigned char, unsigned char, bool, bool, bool ) = 0;

	virtual void ForceHardwareSync() = 0;
	virtual void BeginFrame() = 0;
	virtual void EndFrame() = 0;

	virtual void SetFrameTime( float frameTime ) = 0;
	virtual void SetCurrentProxy( void *pProxy ) = 0;
	virtual void MarkRenderDataUnused( bool bBeginFrame ) = 0;

	virtual void EvictManagedResources() = 0;

	virtual unsigned short GetLightmapTexture( int nLightmapPage, int nLayer ) = 0;
	virtual unsigned short GetPaintmapTexture( int nLightmapPage ) = 0;

protected:
	~IMatRenderContextInternal() = default;
	public:
	ITexture *GetTextureRenderingParameter(int parm_number) const;

	void SetCurrentMaterialInternal(IMaterialInternal* pCurrentMaterial);

	void ForceDepthFuncEquals( bool);

	bool InFlashlightMode() const;

	void BindStandardTexture( Sampler_t, TextureBindFlags_t nBindFlags, StandardTextureId_t );

	MorphFormat_t GetBoundMorphFormat();

#ifdef _PS3
	void DrawReloadZcullQuad();
#endif // _PS3

	bool OnDrawMesh( IMesh *pMesh, int firstIndex, int numIndices );

	bool OnDrawMesh( IMesh *pMesh, CPrimList *pLists, int nLists );

	bool OnDrawMeshModulated( IMesh *pMesh, const Vector4D &diffuseModulation, int firstIndex, int numIndices );

	bool OnSetFlexMesh( IMesh *pStaticMesh, IMesh *pMesh, int nVertexOffsetInBytes );

	bool OnSetColorMesh( IMesh *pStaticMesh, IMesh *pMesh, int nVertexOffsetInBytes );

	bool OnSetPrimitiveType( IMesh *pMesh, MaterialPrimitiveType_t type );

	void SyncMatrices();

	void SyncMatrix( MaterialMatrixMode_t );

	CMatCallQueue *GetCallQueueInternal();

	bool IsRenderingPaint() const;

#if defined( DX_TO_GL_ABSTRACTION ) && !defined( _GAMECONSOLE )
	void DoStartupShaderPreloading( void );
#endif
};

#endif // IMATRENDERCONTEXTINTERNAL_H
