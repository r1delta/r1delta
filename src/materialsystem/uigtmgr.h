#ifndef UIGTMGR_H
#define UIGTMGR_H
#include "tier0/platform.h"
#include <memory>
#include <windef.h>
#include "Coherent/UIGT/UISystem.h"
#include "renoir/RendererBackend.h"

struct UIGTViewSet_t;

// TFO-only provider. RTTI proves UIGTMgr : IUIGTMgr at +0; the complete
// 25-slot table is materialsystem_dx11.dll+0x17C348.
// [INFERENCE] Semantic names below (other than the existing Update binding)
// describe target bodies; no original IUIGTMgr header has been located.
class IUIGTMgr
{
public:
	virtual ~IUIGTMgr();
	virtual LRESULT WndProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) = 0;
	virtual void Init() = 0;
	virtual void Shutdown() = 0;
	virtual void SetUIEnabled(bool enabled) = 0;
	virtual void SetViewRenderingEnabled(bool enabled) = 0;
	virtual void SetOverlayViewsEnabled(bool enabled) = 0;
	virtual void SetInputEnabled(bool enabled) = 0;
	virtual void SetInputSuppressed(bool suppressed) = 0;
	virtual bool IsInputSuppressed() const = 0;
	virtual void SetOverlayInputEnabled(bool enabled) = 0;
	virtual void SetPreShutdownCallback(void (*callback)()) = 0;
	virtual void SetPostShutdownCallback(void (*callback)()) = 0;
	virtual void SetUpdateCallback(void (*callback)()) = 0;
	virtual void DestroyView(int viewId) = 0;
	virtual void QueueView(std::shared_ptr<UIGTViewSet_t> view) = 0;
	virtual void SetFocusedView(int viewId) = 0;
	virtual int GetFocusedViewId() const = 0;
	virtual std::shared_ptr<UIGTViewSet_t> GetView(int viewId) = 0;
	virtual std::shared_ptr<UIGTViewSet_t> GetFocusedView() = 0;
	virtual void QueueGroupedView(std::shared_ptr<UIGTViewSet_t> view) = 0;
	virtual void RemoveGroupedView(std::shared_ptr<UIGTViewSet_t> view) = 0;
	virtual void OnViewSizeChanged(Coherent::UIGT::View* view) = 0;
	virtual void Update() = 0;
	virtual void ResizeViews() = 0;
protected:
	IUIGTMgr() = default;
	IUIGTMgr(const IUIGTMgr&) = delete;
	IUIGTMgr& operator=(const IUIGTMgr&) = delete;
};

class UIGTMgr : public IUIGTMgr
{
public:
	~UIGTMgr() override;
	LRESULT WndProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) override;
	void Init() override;
	void Shutdown() override;
	void SetUIEnabled(bool enabled) override;
	void SetViewRenderingEnabled(bool enabled) override;
	void SetOverlayViewsEnabled(bool enabled) override;
	void SetInputEnabled(bool enabled) override;
	void SetInputSuppressed(bool suppressed) override;
	bool IsInputSuppressed() const override;
	void SetOverlayInputEnabled(bool enabled) override;
	void SetPreShutdownCallback(void (*callback)()) override;
	void SetPostShutdownCallback(void (*callback)()) override;
	void SetUpdateCallback(void (*callback)()) override;
	void DestroyView(int viewId) override;
	void QueueView(std::shared_ptr<UIGTViewSet_t> view) override;
	void SetFocusedView(int viewId) override;
	int GetFocusedViewId() const override;
	std::shared_ptr<UIGTViewSet_t> GetView(int viewId) override;
	std::shared_ptr<UIGTViewSet_t> GetFocusedView() override;
	void QueueGroupedView(std::shared_ptr<UIGTViewSet_t> view) override;
	void RemoveGroupedView(std::shared_ptr<UIGTViewSet_t> view) override;
	void OnViewSizeChanged(Coherent::UIGT::View* view) override;
	void Update() override;
	void ResizeViews() override;

	// Explicit receiver: taking &virtual Update would detour to a vcall thunk.
	// Keep the checked hook's existing unused second argument at its boundary.
	static void Update(UIGTMgr* thisptr, void* pUnknown);
	renoir::Dx11Backend*& RendererBackend() { return m_pRendererBackend; }
private:
	UIGTMgr() = delete;
	Coherent::UIGT::UISystem* m_pSystem; // +0x08
	uint8 m_Unknown10[0x40];
	renoir::Dx11Backend* m_pRendererBackend; // +0x50
	friend struct UIGTMgrLayoutCheck;
};
struct UIGTMgrLayoutCheck
{
	static_assert(offsetof(UIGTMgr, m_pSystem) == 0x08);
	static_assert(offsetof(UIGTMgr, m_pRendererBackend) == 0x50);
};

inline void(*UIGTMgr__Update)(UIGTMgr* thisptr, void* pUnknown);
#endif // UIGTMGR_H
