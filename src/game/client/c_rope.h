//=============================================================================//
//
// Purpose: Native-owned TFO client rope entity.
//
//=============================================================================//
#ifndef C_ROPE_H
#define C_ROPE_H
#ifdef _WIN32
#pragma once
#endif

#include "tier0/platform.h"
#include "c_baseentity.h"

// Pinned client.dll RTTI: C_RopeKeyframe -> C_BaseEntity. The primary table at
// +0x86D140 has all 208 inherited slots and no appended entries. Its secondary
// tables retain IClientRenderable +8 (33 slots), IClientNetworkable +16 (18),
// IClientThinkable +24 (5), and IClientModelRenderable +32 (1).
class C_RopeKeyframe : public C_BaseEntity
{
public:
	C_RopeKeyframe() = delete;
	C_RopeKeyframe(const C_RopeKeyframe&) = delete;
	C_RopeKeyframe& operator=(const C_RopeKeyframe&) = delete;

	static constexpr size_t PrimaryVirtualCount = C_BaseEntity::PrimaryVirtualCount;

	// Direct replacement for client.dll+0x1633C0, not a virtual member pointer.
	// The native entry receives IClientRenderable at rope+8; a real static_cast
	// to C_RopeKeyframe performs that adjustment. Preserve all arguments of the
	// complete IClientRenderable::DrawModel declaration even though this native
	// rope implementation uses only its adjusted receiver.
	static int DrawModel(IClientRenderable* renderable, const RenderViewSetup* view, int flags, const RenderableInstance_t& instance);
	static bool IsInstance(const C_BaseEntity* entity);

	// Recv props at client.dll+0x27E399/+0x27E3F5 and the native rope draw body.
	uint32 GetStartPointHandle() const
	{
		return *reinterpret_cast<const uint32*>(reinterpret_cast<const byte*>(this) + 0x22FC);
	}

	uint32 GetEndPointHandle() const
	{
		return *reinterpret_cast<const uint32*>(reinterpret_cast<const byte*>(this) + 0x2300);
	}

protected:
	// Overrides the inherited native destructor; does not append a slot. No SDK
	// construction/deletion or invented derived storage layout is supported.
	~C_RopeKeyframe() override;
};

#endif // C_ROPE_H
