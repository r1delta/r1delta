//=============================================================================//
//
// Purpose: Native engine command-buffer entry points.
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/cmd.h"
#include "engine/host_transition_trace.h"
#include "security/command_policy.h"
#include "security/guard.h"

static constexpr const char* SEC_EXEC_PATH = "exec_path";
static constexpr int SEC_EXEC_MAX_DEPTH = 16;
static thread_local int s_nExecDepth = 0;

struct ExecDepthScope_t
{
	ExecDepthScope_t() { ++s_nExecDepth; }
	~ExecDepthScope_t() { --s_nExecDepth; }
};

//-----------------------------------------------------------------------------
// Purpose: blocks the 'exec <file> T' drive bypass (skips path sanitization)
//          and caps recursive 'exec' depth
//-----------------------------------------------------------------------------
DECLARE_HOOK(Cmd_Exec_f,
	"engine.dll + 0x163180 : 40 55 41 56 41 57 48 8D AC 24 30 BF FF FF B8 D0 41 00 00 E8 58 9F 33 00",
	[](auto& hook, const CCommand& args) -> void
{
	if (!Sec_GuardDisabled(SEC_EXEC_PATH))
	{
		if (s_nExecDepth >= SEC_EXEC_MAX_DEPTH)
		{
			Sec_Refused(SEC_EXEC_PATH, "exec recursion depth exceeded (%d)", SEC_EXEC_MAX_DEPTH);
			return;
		}
		if (args.ArgC() >= 2 && !SecExec_IsSafeConfigName(args.Arg(1)))
		{
			Sec_Refused(SEC_EXEC_PATH, "exec config path '%.64s' refused", args.Arg(1));
			return;
		}
		if (args.ArgC() >= 3 && !SecExec_IsAllowedPathId(args.Arg(2)))
		{
			Sec_Refused(SEC_EXEC_PATH, "exec path ID '%.32s' refused", args.Arg(2));
			return;
		}
	}

	ExecDepthScope_t depth;
	hook.Original(args);
});

void Cbuf_AddText(const ECommandTarget_t eTarget, const char* const pText)
{
	if (!v_Cbuf_AddText)
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "%s: called before the engine module was mapped\n", __FUNCTION__);
	HostTransition_LogQueuedCommand(pText);
	v_Cbuf_AddText(eTarget, pText);
}

void Cbuf_Execute(void)
{
	if (!v_Cbuf_Execute)
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "%s: called before the engine module was mapped\n", __FUNCTION__);
	v_Cbuf_Execute();
}

ON_DLL_LOAD("engine.dll", CommandBindings, [](CModule&)
{
	Module_CheckedRVA(g_EngineDll, 0x162250, "40 55 56 57 41 54 41 55 41 56 41 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF").GetPtr(v_Cbuf_Execute);
	LogFunAdr("Cbuf_Execute", v_Cbuf_Execute);
});

DECLARE_HOOK(Cbuf_AddText, "engine.dll + 0x162140 : 40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 40",
	&v_Cbuf_AddText, &Cbuf_AddText);

DECLARE_HOOK(Cmd_ExecuteCommand, "engine.dll + 0x1638D0 : 40 56 57 41 54 41 56 41 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF",
	[](auto& hook, ECommandTarget_t eTarget, const CCommand& args, cmd_source_t source, int nClientSlot) -> const ConCommandBase*
{
	CHostTransitionCommandScope commandScope(args);
	return hook.Original(eTarget, args, source, nClientSlot);
});
