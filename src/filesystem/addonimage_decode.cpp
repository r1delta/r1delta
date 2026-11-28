//===========================================================================//
//
// Purpose: Decodes an addon's picture with the Windows Imaging Component.
//
// The component is part of Windows, so the SDK ships no image decoder. The
// codecs are system DLLs; the file is decoded from memory, never from a path.
//
//===========================================================================//
#include "core/stdafx.h"
#include "filesystem/addonimage_decode.h"
#include "filesystem/addonimage_vtf.h"

#include <wincodec.h>
#include <wrl/client.h>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

using Microsoft::WRL::ComPtr;

constexpr size_t DECODE_RGBA_BYTES = 4;

//-----------------------------------------------------------------------------
// Purpose: COM for the calling thread, for the duration of a decode. A thread
//          that already runs COM in another mode keeps it and can use it.
//-----------------------------------------------------------------------------
class CComScope
{
public:
	CComScope() : m_hResult(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) { }

	~CComScope()
	{
		if (SUCCEEDED(m_hResult))
			CoUninitialize();
	}

	bool IsUsable() const { return SUCCEEDED(m_hResult) || m_hResult == RPC_E_CHANGED_MODE; }

	CComScope(const CComScope&) = delete;
	CComScope& operator=(const CComScope&) = delete;

private:
	HRESULT m_hResult;
};

bool AddonImage_Decode(const uint8* const pData, const size_t nSize, uint32& nWidth, uint32& nHeight, std::vector<uint8>& vecRgba)
{
	nWidth = 0;
	nHeight = 0;
	vecRgba.clear();

	if (!pData || !nSize || nSize > UINT32_MAX)
		return false;

	CComScope comScope;
	if (!comScope.IsUsable())
		return false;

	ComPtr<IWICImagingFactory> pFactory;
	if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pFactory))))
		return false;

	ComPtr<IWICStream> pStream;
	if (FAILED(pFactory->CreateStream(&pStream))
		|| FAILED(pStream->InitializeFromMemory(const_cast<uint8*>(pData), static_cast<DWORD>(nSize))))
	{
		return false;
	}

	ComPtr<IWICBitmapDecoder> pDecoder;
	ComPtr<IWICBitmapFrameDecode> pFrame;
	if (FAILED(pFactory->CreateDecoderFromStream(pStream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &pDecoder))
		|| FAILED(pDecoder->GetFrame(0, &pFrame)))
	{
		return false;
	}

	UINT nSourceWidth = 0;
	UINT nSourceHeight = 0;
	if (FAILED(pFrame->GetSize(&nSourceWidth, &nSourceHeight))
		|| !nSourceWidth || !nSourceHeight
		|| nSourceWidth > ADDONIMAGE_MAX_SOURCE_DIMENSION || nSourceHeight > ADDONIMAGE_MAX_SOURCE_DIMENSION)
	{
		return false;
	}

	AddonImage_GetTextureSize(nSourceWidth, nSourceHeight, nWidth, nHeight);

	// Scale first, in the codec's own pixel format, then convert the
	// smaller picture.
	ComPtr<IWICBitmapScaler> pScaler;
	ComPtr<IWICFormatConverter> pConverter;
	if (FAILED(pFactory->CreateBitmapScaler(&pScaler))
		|| FAILED(pScaler->Initialize(pFrame.Get(), nWidth, nHeight, WICBitmapInterpolationModeHighQualityCubic))
		|| FAILED(pFactory->CreateFormatConverter(&pConverter))
		|| FAILED(pConverter->Initialize(pScaler.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)))
	{
		return false;
	}

	vecRgba.resize(static_cast<size_t>(nWidth) * nHeight * DECODE_RGBA_BYTES);

	if (FAILED(pConverter->CopyPixels(nullptr, nWidth * DECODE_RGBA_BYTES, static_cast<UINT>(vecRgba.size()), vecRgba.data())))
	{
		vecRgba.clear();
		return false;
	}

	return true;
}
