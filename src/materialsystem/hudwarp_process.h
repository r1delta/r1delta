//===========================================================================//
//
// Purpose: GPU HUD warp: the HUD is drawn into an off-screen render target
//          with a border, then composited onto the frame through a pixel
//          shader that applies the helmet curvature.
//
// Ported from TFORevive by Barnaby.
//
//===========================================================================//
#ifndef HUDWARP_PROCESS_H
#define HUDWARP_PROCESS_H

#include <d3d11.h>

// Warp parameters as CMatSystemSurface::ApplyHudwarpSettings takes them
// (radians, scales, view distance).
struct HudwarpSettings_t
{
	float m_flXWarp;
	float m_flXScale;
	float m_flYWarp;
	float m_flYScale;
	float m_flViewDist;
};
static_assert(sizeof(HudwarpSettings_t) == 0x14);

// Fraction of the HUD target reserved as overscan on each side. The render
// thread scales MATERIAL_PROJECTION by HUDWARP_CONTENT_SCALE into the central
// region, giving clip-space headroom of [-1 / HUDWARP_CONTENT_SCALE, +1 / HUDWARP_CONTENT_SCALE]
// ([-1.25, +1.25]) for helmet curvature and 3D cockpit sway without amplifying
// the 3D panel motion.
constexpr float HUDWARP_TEX_BORDER_SIZE = 0.10f;
constexpr float HUDWARP_CONTENT_SCALE = 1.0f - 2.0f * HUDWARP_TEX_BORDER_SIZE;

class CHudwarpProcess
{
public:
	CHudwarpProcess(ID3D11Device* pDevice, ID3D11DeviceContext* pContext);
	~CHudwarpProcess();

	// False when shader or resource creation failed; the process must then
	// not be used.
	bool IsValid() const { return m_bValid; }

	// Redirects drawing to the HUD target. Sizes the target from the render
	// target bound at this point, so a resolution change is picked up at the
	// next HUD draw.
	bool Begin();

	// Composites the HUD target onto the render target Begin replaced, and
	// restores every pipeline state it touches.
	void Finish(const HudwarpSettings_t& settings);

private:
	bool CreateShaders();
	bool CreateStaticResources();
	bool CreateTarget(const unsigned int nWidth, const unsigned int nHeight, const DXGI_FORMAT format);
	void ReleaseTarget();
	void ReleaseSavedTarget();

	ID3D11Device* m_pDevice;
	ID3D11DeviceContext* m_pContext;
	bool m_bValid;
	bool m_bActive;

	ID3D11VertexShader* m_pVertexShader;
	ID3D11PixelShader* m_pPixelShader;
	ID3D11InputLayout* m_pVertexLayout;
	ID3D11Buffer* m_pVertexBuffer;
	ID3D11Buffer* m_pIndexBuffer;
	ID3D11Buffer* m_pConstantBuffer;
	ID3D11SamplerState* m_pSamplerState;
	ID3D11BlendState* m_pBlendState;
	ID3D11RasterizerState* m_pRasterizerState;

	ID3D11Texture2D* m_pRenderTexture;
	ID3D11RenderTargetView* m_pRenderTargetView;
	ID3D11ShaderResourceView* m_pShaderResourceView;
	D3D11_VIEWPORT m_targetViewport;
	unsigned int m_nWidth;
	unsigned int m_nHeight;
	DXGI_FORMAT m_targetFormat;

	// Render target and viewports Begin replaced.
	ID3D11RenderTargetView* m_pOriginalRenderTargetView;
	ID3D11DepthStencilView* m_pOriginalDepthStencilView;
	UINT m_nOriginalViewports;
	D3D11_VIEWPORT m_originalViewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
};

#endif // HUDWARP_PROCESS_H
