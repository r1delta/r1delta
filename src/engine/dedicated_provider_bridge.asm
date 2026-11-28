; Narrow x64 ABI boundary for dedicated-only providers.
; These are actual C++ override bodies, not a synthesized native vtable.
;
; GetClientViewRect has Source's reference-return contract, but the old
; dedicated provider returned NULL in RAX. Keep those exact bits without a
; C++ null-reference expression or a fabricated non-null rectangle.
;
; ShowMessageBox takes foreign MSVC shared_ptr (16 bytes) and function
; (64 bytes) by value: caller passes pointers in RDX and [RSP+48]. Native
; client.dll destroys these temporaries; the previous dedicated provider
; did not. Preserve dedicated behavior without importing a foreign STL or
; evaluating SDK constructors/destructors for deliberately incomplete types.

OPTION CASEMAP:NONE
.code

PUBLIC ?GetClientViewRect@CDedicatedVideoMode@@UEBAAEBUvrect_t@@XZ
?GetClientViewRect@CDedicatedVideoMode@@UEBAAEBUvrect_t@@XZ PROC
    xor eax, eax
    ret
?GetClientViewRect@CDedicatedVideoMode@@UEBAAEBUvrect_t@@XZ ENDP

PUBLIC ?ShowMessageBox@CDedicatedLobbySystem@@UEAAXVLobbyViewSharedPtr@@PEBD1HVLobbyDialogCallback@@@Z
?ShowMessageBox@CDedicatedLobbySystem@@UEAAXVLobbyViewSharedPtr@@PEBD1HVLobbyDialogCallback@@@Z PROC
    xor eax, eax
    ret
?ShowMessageBox@CDedicatedLobbySystem@@UEAAXVLobbyViewSharedPtr@@PEBD1HVLobbyDialogCallback@@@Z ENDP

END
