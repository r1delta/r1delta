//=============================================================================//
//
// Purpose: Script runtime error handler
//
//=============================================================================//
#include "core/stdafx.h"
#include "sqvm.h"
#include "sqstring.h"
#include "sqstdaux.h"
#include "game/client/ui_script_failure.h"

//---------------------------------------------------------------------------------
// Purpose: the error handler of every VM; reports a runtime error or a failed
//          assert of a running script
// Input  : v - VM (or script thread) that raised the error
//---------------------------------------------------------------------------------
DECLARE_HOOK(Squirrel_PrintRuntimeError, "launcher.dll + 0x40A60 : 40 53 55 56 57 41 54 41 55 41 56 41 57 48 81 EC F8 00 00 00",
	[](auto& hook, HSQUIRRELVM v) -> SQInteger
{
	// The message has to be copied: the handler below pops and reuses the
	// stack slot it lives in.
	string svMessage;

	if (sq_gettop(v) >= SQSTD_AUX_ERROR_STACK_INDEX)
	{
		const SQObjectPtr& error = stack_get(v, SQSTD_AUX_ERROR_STACK_INDEX);

		if (sq_isstring(error))
		{
			svMessage.assign(_stringval(error), static_cast<size_t>(_string(error)->_len));
		}
	}

	SQVM_BeginErrorReport(v->GetContext());

	const SQInteger results = hook.Original(v);

	SQVM_EndErrorReport(v, ScriptErrorType_t::RUNTIME, svMessage.empty() ? "[unknown]" : svMessage.c_str(), nullptr, 0, 0);
	return results;
});

// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(Squirrel_FatalError, "launcher.dll + 0x40100 : 48 83 EC 78 E8 E7 FE FF FF 84 C0 0F 84 1A 01 00 00 80 3D 72",
	&v_sqstd_aux_fatalerror,
	[](const SQChar* pszContextName) -> void
{
	if (SQVM_ShouldErrorBeFatal(pszContextName))
	{
		UIScriptFailure_ShowFatalDialog(pszContextName);
	}

	v_sqstd_aux_fatalerror(pszContextName);
});

