//=============================================================================//
//
// Purpose: Native engine command-buffer entry points.
//
//=============================================================================//
#ifndef ENGINE_CMD_H
#define ENGINE_CMD_H

#include "tier1/cmd.h"

class ConCommandBase;

void Cbuf_AddText(ECommandTarget_t eTarget, const char* pText);
void Cbuf_AddDeferredText(ECommandTarget_t eTarget, const char* pText);
void Cbuf_Execute(void);

inline void(*v_Cbuf_AddText)(ECommandTarget_t, const char*);
inline void(*v_Cbuf_Execute)(void);

#endif // ENGINE_CMD_H
