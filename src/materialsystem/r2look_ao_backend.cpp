//=============================================================================//
//
// Purpose: r2port_ao_tech (XeGTAO instead of the GFSDK RenderAO call) and
//          r2port_ao_dump (the HBAO+ depth input written to disk).
//
// XeGTAO runs compute shaders (cs_5_0): it needs a feature level 11_0
// device. TFO also accepts 10.x devices; there the backend reports itself
// unavailable once and HBAO+ keeps running.
//
// Origin: R1Delta engine/r2port/ao/r2_ao.cpp ("XeGTAO backend", "depth dump").
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "materialsystem/shaderapidx11/shaderdevicedx11.h"
#include "materialsystem/r2look_ao_internal.h"
#include "materialsystem/r2look_xegtao.h"
#include "materialsystem/shaderpacks.h"
#include <wrl/client.h>
#include <filesystem>
#include <fstream>

using Microsoft::WRL::ComPtr;

constexpr float AO_XEGTAO_MIN_VIEWPORT = 64.0f;
constexpr float AO_XEGTAO_MIN_RADIUS = 0.05f;
constexpr float AO_XEGTAO_INTENSITY_SCALE = 4.0f;   // HBAO+ intensity * exponent / 4 = XeGTAO intensity (R1 defaults 1 * 4 -> 1)
constexpr float AO_XEGTAO_MIN_INTENSITY = 0.1f;
constexpr float AO_XEGTAO_MAX_INTENSITY = 6.0f;
constexpr int AO_XEGTAO_LOG_EVERY = 240;
constexpr UINT AO_CS_SRV_SLOTS = 3;
constexpr UINT AO_CS_UAV_SLOTS = 5;
constexpr UINT AO_CS_CB_SLOTS = 4;
constexpr UINT AO_CS_SAMPLER_SLOTS = 2;
constexpr uint32 AO_DUMP_MAGIC = 0x31443252u;    // 'R2D1'

static bool s_bXeReady = false;
static bool s_bXeFailed = false;
static const ShaderPackSettings_t* s_pXePack = nullptr;

void R2LookAo_ResetBackend()
{
	r2port::ao::xegtao::Shutdown();
	s_bXeReady = false;
	s_bXeFailed = false;
	s_pXePack = nullptr;
}

ON_DLL_LOAD_CLIENT("materialsystem_dx11.dll", R2LookAoBackendLifecycle, [](CModule&)
{
	ShaderDevice_AddShutdownCallback([]
	{
		R2LookAo_ResetBackend();
	});
});

bool R2LookAo_XeGtaoFailed(void)
{
	return s_pXePack == ShaderPacks_GetActive() && s_bXeFailed;
}

const char* R2LookAo_XeGtaoState(void)
{
	return s_bXeFailed ? "failed" : (s_bXeReady ? "ready" : "not initialised");
}

//-----------------------------------------------------------------------------
// Purpose: compiles the compute shaders on first use (feature level 11_0)
//-----------------------------------------------------------------------------
static bool AoBackend_Init(ID3D11DeviceContext* pContext)
{
	ComPtr<ID3D11Device> device;
	pContext->GetDevice(&device);

	if (!device)
	{
		s_bXeFailed = true;
		Warning(eDLL_T::MS, "r2port_ao_tech: no device; HBAO+ is used\n");
		return false;
	}

	if (device->GetFeatureLevel() < D3D_FEATURE_LEVEL_11_0)
	{
		s_bXeFailed = true;
		Warning(eDLL_T::MS, "r2port_ao_tech: XeGTAO needs feature level 11_0 (cs_5_0), the device has 0x%X; HBAO+ is used\n",
			static_cast<unsigned>(device->GetFeatureLevel()));
		return false;
	}

	LARGE_INTEGER start, end, frequency;
	QueryPerformanceCounter(&start);

	if (!r2port::ao::xegtao::Init(device.Get()))
	{
		s_bXeFailed = true;
		Warning(eDLL_T::MS, "r2port_ao_tech: XeGTAO unavailable (%s); HBAO+ is used\n", r2port::ao::xegtao::LastError());
		return false;
	}

	QueryPerformanceCounter(&end);
	QueryPerformanceFrequency(&frequency);
	s_bXeReady = true;
	Msg(eDLL_T::MS, "r2port_ao_tech: XeGTAO compute shaders ready in %.0f ms\n",
		1000.0 * static_cast<double>(end.QuadPart - start.QuadPart) / static_cast<double>(frequency.QuadPart));
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: XeGTAO into the composite's AO texture, with the compute stage
//          saved and restored around the dispatches
//-----------------------------------------------------------------------------
bool R2LookAo_RunXeGtao(ID3D11DeviceContext* pContext, const void* pInput, const float* pParams,
	const D3D11_VIEWPORT& viewport, const int nTech, const bool bLogTiming)
{
	const ShaderPackSettings_t* const pPack = ShaderPacks_GetActive();
	if (s_pXePack != pPack)
	{
		R2LookAo_ResetBackend();
		s_pXePack = pPack;
	}
	if (!pPack || !ShaderPacks_HasRole("xegtao"))
		return false;
	if (s_bXeFailed)
		return false;

	const uint8* const pBytes = static_cast<const uint8*>(pInput);
	ID3D11ShaderResourceView* const pDepth = *reinterpret_cast<ID3D11ShaderResourceView* const*>(pBytes + R2LOOKAO_INPUT_DEPTH_OFFSET);
	const float* const pProjection = *reinterpret_cast<const float* const*>(pBytes + R2LOOKAO_INPUT_PROJECTION_OFFSET);
	const float flMeters = *reinterpret_cast<const float*>(pBytes + R2LOOKAO_INPUT_METERS_OFFSET);

	if (!pDepth || !pProjection || viewport.Width < AO_XEGTAO_MIN_VIEWPORT || viewport.Height < AO_XEGTAO_MIN_VIEWPORT)
		return false;

	if (!s_bXeReady && !AoBackend_Init(pContext))
		return false;

	r2port::ao::xegtao::Params params;
	params.quality = nTech == 3 ? 1 : 2;
	params.halfRes = nTech >= 2;
	params.denoisePasses = nTech == 3 ? 1 : 2;
	params.radiusMeters = std::max(AO_XEGTAO_MIN_RADIUS, pParams[R2LOOKAO_PARAM_RADIUS]);
	params.intensity = std::clamp(pParams[R2LOOKAO_PARAM_INTENSITY] * pParams[R2LOOKAO_PARAM_EXPONENT] / AO_XEGTAO_INTENSITY_SCALE,
		AO_XEGTAO_MIN_INTENSITY, AO_XEGTAO_MAX_INTENSITY);

	static unsigned s_nCalls = 0;
	if (bLogTiming && (s_nCalls++ % AO_XEGTAO_LOG_EVERY) == 0)
	{
		Msg(eDLL_T::MS, "r2port_ao_tech: tech %d radius %.3f m intensity %.3f (params radius %.3f intensity %.3f exponent %.3f) viewport %.0fx%.0f meters %.1f\n",
			nTech, params.radiusMeters, params.intensity, pParams[R2LOOKAO_PARAM_RADIUS], pParams[R2LOOKAO_PARAM_INTENSITY],
			pParams[R2LOOKAO_PARAM_EXPONENT], viewport.Width, viewport.Height, flMeters);
	}

	// The scene depth is usually still bound as the depth-stencil view: the
	// runtime then nulls any SRV of it and the compute shaders would read 0.
	// Unbind the output merger (the wrapper restores its saved OM state).
	pContext->OMSetRenderTargets(0, nullptr, nullptr);

	ComPtr<ID3D11ComputeShader> shader;
	ID3D11ShaderResourceView* srvs[AO_CS_SRV_SLOTS] = {};
	ID3D11UnorderedAccessView* uavs[AO_CS_UAV_SLOTS] = {};
	ID3D11Buffer* buffers[AO_CS_CB_SLOTS] = {};
	ID3D11SamplerState* samplers[AO_CS_SAMPLER_SLOTS] = {};
	pContext->CSGetShader(&shader, nullptr, nullptr);
	pContext->CSGetShaderResources(0, AO_CS_SRV_SLOTS, srvs);
	pContext->CSGetUnorderedAccessViews(0, AO_CS_UAV_SLOTS, uavs);
	pContext->CSGetConstantBuffers(0, AO_CS_CB_SLOTS, buffers);
	pContext->CSGetSamplers(0, AO_CS_SAMPLER_SLOTS, samplers);

	const bool bOk = r2port::ao::xegtao::Render(pContext, pDepth, pProjection, flMeters, viewport, R2LookAo_GetAoUav(), params);

	const UINT keepCounts[AO_CS_UAV_SLOTS] = { UINT_MAX, UINT_MAX, UINT_MAX, UINT_MAX, UINT_MAX };
	pContext->CSSetShader(shader.Get(), nullptr, 0);
	pContext->CSSetShaderResources(0, AO_CS_SRV_SLOTS, srvs);
	pContext->CSSetUnorderedAccessViews(0, AO_CS_UAV_SLOTS, uavs, keepCounts);
	pContext->CSSetConstantBuffers(0, AO_CS_CB_SLOTS, buffers);
	pContext->CSSetSamplers(0, AO_CS_SAMPLER_SLOTS, samplers);

	for (ID3D11ShaderResourceView* p : srvs) if (p) p->Release();
	for (ID3D11UnorderedAccessView* p : uavs) if (p) p->Release();
	for (ID3D11Buffer* p : buffers) if (p) p->Release();
	for (ID3D11SamplerState* p : samplers) if (p) p->Release();

	if (!bOk)
	{
		s_bXeFailed = true;
		Warning(eDLL_T::MS, "r2port_ao_tech: XeGTAO Render failed (%s); HBAO+ is used from now on\n", r2port::ao::xegtao::LastError());
	}

	return bOk;
}

//-----------------------------------------------------------------------------
// Purpose: writes the HBAO+ depth input as '.r2d': u32 'R2D1', width, height,
//          0 (float hardware depth), float projection[16], float meters,
//          width*height float depths
//-----------------------------------------------------------------------------
void R2LookAo_DumpDepth(ID3D11DeviceContext* pContext, const void* pInput, const char* pszPath)
{
	const uint8* const pBytes = static_cast<const uint8*>(pInput);
	ID3D11ShaderResourceView* const pSrv = *reinterpret_cast<ID3D11ShaderResourceView* const*>(pBytes + R2LOOKAO_INPUT_DEPTH_OFFSET);
	const float* const pProjection = *reinterpret_cast<const float* const*>(pBytes + R2LOOKAO_INPUT_PROJECTION_OFFSET);
	const int nLayout = *reinterpret_cast<const int*>(pBytes + R2LOOKAO_INPUT_LAYOUT_OFFSET);
	const float flMeters = *reinterpret_cast<const float*>(pBytes + R2LOOKAO_INPUT_METERS_OFFSET);

	if (!pSrv || !pProjection)
		return Warning(eDLL_T::MS, "r2port_ao_dump: HBAO+ input has no depth SRV or projection\n");

	ComPtr<ID3D11Resource> resource;
	ComPtr<ID3D11Texture2D> texture;
	pSrv->GetResource(&resource);

	if (!resource || FAILED(resource.As(&texture)))
		return Warning(eDLL_T::MS, "r2port_ao_dump: depth resource is not a Texture2D\n");

	D3D11_TEXTURE2D_DESC desc = {};
	texture->GetDesc(&desc);

	if (desc.SampleDesc.Count != 1 || desc.ArraySize != 1)
		return Warning(eDLL_T::MS, "r2port_ao_dump: depth texture is multisampled or an array\n");

	ComPtr<ID3D11Device> device;
	pContext->GetDevice(&device);
	D3D11_TEXTURE2D_DESC stagingDesc = desc;
	stagingDesc.MipLevels = 1;
	stagingDesc.Usage = D3D11_USAGE_STAGING;
	stagingDesc.BindFlags = 0;
	stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	stagingDesc.MiscFlags = 0;
	ComPtr<ID3D11Texture2D> staging;

	if (!device || FAILED(device->CreateTexture2D(&stagingDesc, nullptr, &staging)))
		return Warning(eDLL_T::MS, "r2port_ao_dump: cannot create the staging texture (format %d)\n", static_cast<int>(desc.Format));

	pContext->CopyResource(staging.Get(), texture.Get());
	D3D11_MAPPED_SUBRESOURCE mapped = {};

	if (FAILED(pContext->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped)))
		return Warning(eDLL_T::MS, "r2port_ao_dump: Map failed\n");

	std::vector<float> depth(static_cast<size_t>(desc.Width) * desc.Height);
	bool bConverted = true;

	for (UINT y = 0; y < desc.Height && bConverted; ++y)
	{
		const uint8* const pRow = static_cast<const uint8*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch;
		float* const pOut = depth.data() + static_cast<size_t>(y) * desc.Width;

		for (UINT x = 0; x < desc.Width && bConverted; ++x)
		{
			switch (desc.Format)
			{
			case DXGI_FORMAT_R32_TYPELESS: case DXGI_FORMAT_D32_FLOAT: case DXGI_FORMAT_R32_FLOAT:
				memcpy(&pOut[x], pRow + 4 * x, 4);
				break;
			case DXGI_FORMAT_R24G8_TYPELESS: case DXGI_FORMAT_D24_UNORM_S8_UINT:
			{
				uint32 v;
				memcpy(&v, pRow + 4 * x, 4);
				pOut[x] = static_cast<float>(v & 0xFFFFFFu) / 16777215.0f;
				break;
			}
			case DXGI_FORMAT_R32G8X24_TYPELESS: case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
				memcpy(&pOut[x], pRow + 8 * x, 4);
				break;
			case DXGI_FORMAT_R16_TYPELESS: case DXGI_FORMAT_D16_UNORM:
			{
				uint16 v;
				memcpy(&v, pRow + 2 * x, 2);
				pOut[x] = static_cast<float>(v) / 65535.0f;
				break;
			}
			default:
				bConverted = false;
				break;
			}
		}
	}

	pContext->Unmap(staging.Get(), 0);

	if (!bConverted)
		return Warning(eDLL_T::MS, "r2port_ao_dump: unsupported depth format %d\n", static_cast<int>(desc.Format));

	std::error_code ec;
	const std::filesystem::path path = std::filesystem::absolute(pszPath, ec);
	std::filesystem::create_directories(path.parent_path(), ec);
	std::ofstream file(path, std::ios::binary | std::ios::trunc);

	const uint32 header[4] = { AO_DUMP_MAGIC, desc.Width, desc.Height, 0u };
	file.write(reinterpret_cast<const char*>(header), sizeof(header));
	file.write(reinterpret_cast<const char*>(pProjection), 16 * sizeof(float));
	file.write(reinterpret_cast<const char*>(&flMeters), sizeof(flMeters));
	file.write(reinterpret_cast<const char*>(depth.data()), static_cast<std::streamsize>(depth.size() * sizeof(float)));

	if (!file)
		return Warning(eDLL_T::MS, "r2port_ao_dump: writing %s failed\n", path.string().c_str());

	Msg(eDLL_T::MS, "r2port_ao_dump: wrote %ux%u depth (texture format %d, projection layout %d, meters %.2f) to %s\n",
		desc.Width, desc.Height, static_cast<int>(desc.Format), nLayout, flMeters, path.string().c_str());
}
