;=============================================================================;
;
; Purpose: Exercise the production HUD bridge with native-style live registers.
;          The callee deliberately destroys every normally volatile GPR except
;          its return value; the probe reports which incoming values were lost.
;
;=============================================================================;
option casemap:none

public HudwarpVertexAbiClobber
public HudwarpVertexAbiProbe

PROBE_FRAME_SIZE equ 68h
PROBE_R9  equ 1122334455667788h
PROBE_R10 equ 2233445566778899h
PROBE_R11 equ 33445566778899AAh
LOST_RCX equ 1
LOST_RDX equ 2
LOST_R8  equ 4
LOST_R9  equ 8
LOST_R10 equ 16
LOST_R11 equ 32

.code
; uint32(const float* settings, const float* in, float* out)
HudwarpVertexAbiClobber proc
	mov eax, dword ptr [rdx]
	mov dword ptr [r8], eax
	mov eax, dword ptr [rdx+4]
	mov dword ptr [r8+4], eax
	mov eax, dword ptr [rdx+8]
	mov dword ptr [r8+8], eax
	xor ecx, ecx
	xor edx, edx
	xor r8d, r8d
	xor r9d, r9d
	xor r10d, r10d
	xor r11d, r11d
	ret
HudwarpVertexAbiClobber endp

; uint32(entry, settings, in, out, uint32* returnedBits)
HudwarpVertexAbiProbe proc frame
	sub rsp, PROBE_FRAME_SIZE
	.allocstack PROBE_FRAME_SIZE
	.endprolog
	mov qword ptr [rsp+20h], rcx
	mov qword ptr [rsp+28h], rdx
	mov qword ptr [rsp+30h], r8
	mov qword ptr [rsp+38h], r9
	mov rax, qword ptr [rsp+PROBE_FRAME_SIZE+28h]
	mov qword ptr [rsp+40h], rax

	mov rcx, rdx
	mov rdx, r8
	mov r8, r9
	mov r9, PROBE_R9
	mov r10, PROBE_R10
	mov r11, PROBE_R11
	call qword ptr [rsp+20h]
	mov dword ptr [rsp+48h], eax

	xor eax, eax
	cmp rcx, qword ptr [rsp+28h]
	je probe_rdx
	or eax, LOST_RCX
probe_rdx:
	cmp rdx, qword ptr [rsp+30h]
	je probe_r8
	or eax, LOST_RDX
probe_r8:
	cmp r8, qword ptr [rsp+38h]
	je probe_r9
	or eax, LOST_R8
probe_r9:
	mov rcx, PROBE_R9
	cmp r9, rcx
	je probe_r10
	or eax, LOST_R9
probe_r10:
	mov rcx, PROBE_R10
	cmp r10, rcx
	je probe_r11
	or eax, LOST_R10
probe_r11:
	mov rcx, PROBE_R11
	cmp r11, rcx
	je probe_done
	or eax, LOST_R11
probe_done:
	mov ecx, dword ptr [rsp+48h]
	mov rdx, qword ptr [rsp+40h]
	mov dword ptr [rdx], ecx
	add rsp, PROBE_FRAME_SIZE
	ret
HudwarpVertexAbiProbe endp
end
