#ifndef UI_SCRIPT_FAILURE_H
#define UI_SCRIPT_FAILURE_H

// Time at which the prompt shows (Plat_FloatTime), 0 or less when idle.
inline double* g_pflFatalScriptErrorTime;

void UIScriptFailure_ShowFatalDialog(const char* pszContextName);

#endif // UI_SCRIPT_FAILURE_H
