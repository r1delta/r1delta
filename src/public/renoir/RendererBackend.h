// Recovered from TFO's 2017 materialsystem_dx11/Renoir binaries.
// Not the later, ABI-incompatible Renoir/Gameface SDK interface.
#ifndef RENOIR_RENDERERBACKEND_H
#define RENOIR_RENDERERBACKEND_H
#pragma once

namespace renoir
{
struct RendererCaps;
struct Texture2D;
struct DepthStencilTexture;
struct PipelineState;
struct Sampler2D;
struct UpdateBox;
struct PipelineStateObject;
struct VertexBufferObject;
struct IndexBufferObject;
struct ConstantBufferObject;
struct Texture2DObject;
struct DepthStencilTextureObject;
struct Sampler2DObject;
enum VertexType : int;
enum CBType : int;

class RendererBackend
{
public:
	struct BackendCommandsBuffer;
	virtual ~RendererBackend();
	virtual void FillCaps(RendererCaps& caps) = 0;
	virtual void BeginCommands() = 0;
	virtual void WrapUserRenderTarget(void* userObject, const Texture2D& description, Texture2DObject object, void* depthStencil) = 0;
	virtual void WrapUserTexture(void* userObject, const Texture2D& description, Texture2DObject object) = 0;
	virtual bool CreatePipelineState(const PipelineState& description, PipelineStateObject object) = 0;
	virtual void DestroyPipelineState(PipelineStateObject object) = 0;
	virtual bool CreateVertexBuffer(VertexType type, unsigned count, VertexBufferObject object, bool changesOften) = 0;
	virtual void DestroyVertexBuffer(VertexBufferObject object) = 0;
	virtual void* MapVertexBuffer(VertexBufferObject object) = 0;
	virtual void UnmapVertexBuffer(VertexBufferObject object, unsigned count) = 0;
	virtual bool CreateIndexBuffer(unsigned count, IndexBufferObject object, bool changesOften) = 0;
	virtual void DestroyIndexBuffer(IndexBufferObject object) = 0;
	virtual void* MapIndexBuffer(IndexBufferObject object) = 0;
	virtual void UnmapIndexBuffer(IndexBufferObject object, unsigned count) = 0;
	virtual bool CreateConstantBuffer(CBType type, ConstantBufferObject object) = 0;
	virtual void DestroyConstantBuffer(ConstantBufferObject object) = 0;
	virtual bool CreateTexture(Texture2DObject object, const Texture2D& description, const void* data, unsigned dataLength) = 0;
	virtual void DestroyTexture(Texture2DObject object) = 0;
	virtual void UpdateTexture(Texture2DObject object, const Texture2D& description, const UpdateBox* boxes, const void* const* data, unsigned count, bool overwrite) = 0;
	virtual bool CreateDepthStencilTexture(DepthStencilTextureObject object, const DepthStencilTexture& description) = 0;
	virtual void DestroyDepthStencilTexture(DepthStencilTextureObject object) = 0;
	virtual bool CreateSampler2D(Sampler2DObject object, const Sampler2D& description) = 0;
	virtual void DestroySampler2D(Sampler2DObject object) = 0;
	virtual void ExecuteRendering(const BackendCommandsBuffer* buffers, unsigned count) = 0;
	virtual void EndCommands() = 0;
	// [INFERENCE] Old click-through API names. Query IDs are unsigned 32-bit;
	// Issue accepts a native resource pointer, NOT a Texture2DObject handle.
	virtual bool CreateClickThroughQuery(unsigned query, unsigned width, unsigned height) = 0;
	virtual void DestroyClickThroughQuery(unsigned query) = 0;
	virtual void IssueClickThroughQuery(unsigned query, void* nativeTexture, float threshold, float x, float y) = 0;
	virtual bool IsClickThroughQueryReady(unsigned query) = 0;
	virtual bool GetClickThroughQueryResult(unsigned query) = 0;
	// MSVC reverses this overload group: depth/stencil is native slot 31.
	virtual void SetDebugName(Texture2DObject object, const char* name) = 0;
	virtual void SetDebugName(DepthStencilTextureObject object, const char* name) = 0;
	virtual void SetMetadata(const char* metadata) = 0;

protected:
	RendererBackend() = default;
	RendererBackend(const RendererBackend&) = delete;
	RendererBackend& operator=(const RendererBackend&) = delete;
};

// Native-owned implementation. Inherited virtual declarations describe every
// slot; native methods and its scalar deleting destructor remain in the DLL.
class Dx11Backend : public RendererBackend
{
public:
	~Dx11Backend() override;
private:
	Dx11Backend() = delete;
};
}
#endif // RENOIR_RENDERERBACKEND_H
