//========= Copyright (c) Valve Corporation, All rights reserved. ============//
// TFO names this IShaderUtil-derived contract IGfxUtil in native RTTI.
// Correlated with pinned Source public/shaderapi/ishaderutil.h; target table
// materialsystem_dx11.dll+179618 has exactly 27 slots, IAppSystem at 0..7.
#ifndef IGFXUTIL_H
#define IGFXUTIL_H
#include "appframework/iappsystem.h"
#include "materialsystem/imaterialsystem.h"

struct ImageFormatInfo_t;
struct ShaderColorCorrectionInfo_t;

class IGfxUtil : public IAppSystem
{
public:
	virtual MaterialSystem_Config_t& GetConfig() = 0; // 8
	virtual bool ConvertImageFormat(unsigned char* source, ImageFormat sourceFormat, unsigned char* destination, ImageFormat destinationFormat, int width, int height, int sourceStride = 0, int destinationStride = 0) = 0; // 9
	virtual int GetMemRequired(int width, int height, int depth, ImageFormat format, bool mipmap) = 0; // 10
	virtual const ImageFormatInfo_t& ImageFormatInfo(ImageFormat format) const = 0; // 11
	virtual void GetLightmapDimensions(int* width, int* height) = 0; // 12
	virtual void ReleaseShaderObjects(int changeFlags = 0) = 0; // 13
	// TFO removed the Source shader-factory argument.
	virtual void RestoreShaderObjects(int changeFlags = 0) = 0; // 14
	virtual bool IsCascadedShadowMapping() const = 0; // 15
	virtual void NoteAnisotropicLevel(int level) = 0; // 16
	virtual ITexture* GetRenderTargetEx(int renderTargetId) = 0; // 17
	virtual void DrawClearBufferQuad(unsigned char red, unsigned char green, unsigned char blue, unsigned char alpha, bool clearColor, bool clearAlpha, bool clearDepth) = 0; // 18
	virtual void GetStandardTextureDimensions(int* width, int* height, StandardTextureId_t texture) = 0; // 19
	virtual void GetCurrentColorCorrection(ShaderColorCorrectionInfo_t* info) = 0; // 20
	virtual float GetSubDHeight() = 0; // 21
	virtual void OnThreadEvent(unsigned int event) = 0; // 22
	virtual void UncacheUnusedMaterials(bool recomputeStateSnapshots = false) = 0; // 23
	virtual bool IsInFrame() const = 0; // 24
	virtual unsigned short GetLightmapTexture(int lightmapPage, int layer) = 0; // 25
	virtual unsigned short GetPaintmapTexture(int lightmapPage) = 0; // 26
protected:
	IGfxUtil() = default;
	~IGfxUtil() = default;
};
#endif // IGFXUTIL_H
