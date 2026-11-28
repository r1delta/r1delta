//=============================================================================//
//
// Purpose: Video options menu.
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/videooptions.h"

ON_DLL_LOAD_CLIENT("client.dll", VVideoOptionsBindings, [](CModule&)
{
	g_pVideoOptionsApplyModelDetail = Module_CheckedRVA(g_ClientDll, 0x4BC9C9, "48 8B 87 18 04 00 00 8B 88 6C 04 00 00 85 C9 75 0A");
	LogVarAdr("CVideoOptionsMenu::Apply model detail", g_pVideoOptionsApplyModelDetail);
});

ON_DLL_LOAD_CLIENT_RELIESON("client.dll", VVideoOptionsPatches, VVideoOptionsBindings, [](CModule&)
{
	// Applying the video options set r_lod_switch_scale to the model detail
	// switch's 0.6, 0.8 or 1.0 and replaced R1Delta's 5 from
	// cfg/autoexec_delta.cfg (or a value of autoexec_user.cfg) until the
	// next start. 'mov rax, [rdi+418h]' becomes 'jmp short' to the end of
	// that block (0x4BCA36), so the configured value stays; the other video
	// options are applied as before. docs/RENDER_PARITY.md, "mp_colony bushes".
	g_pVideoOptionsApplyModelDetail.Patch({ 0xEB, 0x6B }); // mov rax, [rdi+418h] -> jmp short +0x6B
});
