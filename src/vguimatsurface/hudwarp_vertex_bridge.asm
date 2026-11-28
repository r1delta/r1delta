;=============================================================================;
;
; Purpose: Preserve the TFO HUD vertex leaf's compiler-internal GPR contract.
;          Native callers keep RCX, RDX and R8-R11 live across this entry.
;          Only RAX and the Windows-volatile XMM registers may change.
;
;=============================================================================;
option casemap:none

public HudwarpVertexBridge
extern g_pHudwarpVertexBody : qword

; 20h bytes of call shadow space, six saved registers, and alignment padding.
VERTEX_FRAME_SIZE equ 58h

.code
HudwarpVertexBridge proc frame
	sub rsp, VERTEX_FRAME_SIZE
	.allocstack VERTEX_FRAME_SIZE
	.endprolog
	mov qword ptr [rsp+20h], rcx
	mov qword ptr [rsp+28h], rdx
	mov qword ptr [rsp+30h], r8
	mov qword ptr [rsp+38h], r9
	mov qword ptr [rsp+40h], r10
	mov qword ptr [rsp+48h], r11

	call qword ptr [g_pHudwarpVertexBody]

	mov rcx, qword ptr [rsp+20h]
	mov rdx, qword ptr [rsp+28h]
	mov r8, qword ptr [rsp+30h]
	mov r9, qword ptr [rsp+38h]
	mov r10, qword ptr [rsp+40h]
	mov r11, qword ptr [rsp+48h]
	add rsp, VERTEX_FRAME_SIZE
	ret
HudwarpVertexBridge endp
end
