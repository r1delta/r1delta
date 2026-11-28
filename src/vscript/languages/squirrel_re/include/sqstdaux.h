#pragma once
#include "squirrel.h"
#include "sqvm.h"

// Stack index of the error object in the VM's error handler ('this' is 1).
#define SQSTD_AUX_ERROR_STACK_INDEX 2

/* ==== SQUIRREL ======================================================================================================================================================== */
// Runs when an error is fatal by policy: writes the captured report to the
// game's error log file, raises the structured exception 0xE000000B, sends a
// remote error report and stores the message in 'fatal_script_error_prompt'.
// Only the first fatal error after a VM got created is processed.
inline void(*v_sqstd_aux_fatalerror)(const SQChar* pszContextName);

