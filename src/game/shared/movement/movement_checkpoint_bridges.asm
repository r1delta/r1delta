;=============================================================================;
;
; Native mid-instruction movement checkpoints. Every proven site has a HookSys
; continuation slot; no generated executable pages or separate Detours registry.
; Sites enter with RSP aligned to16. The saved frame matches
; MovementCheckpointCpuFrame_t exactly: XMM0..15,14 GPRs,RAX,RFLAGS.
;
;=============================================================================;
option casemap:none

extern MovementCheckpoint_PointDispatch : proc

MOVEMENT_CHECKPOINT macro name, checkpointId
    extern name&_Original : qword
    public name&_Bridge
name&_Bridge proc
    pushfq
    push rax
    sub rsp, 400

    mov qword ptr [rsp+288], rcx
    mov qword ptr [rsp+296], rdx
    mov qword ptr [rsp+304], rbx
    mov qword ptr [rsp+312], rbp
    mov qword ptr [rsp+320], rsi
    mov qword ptr [rsp+328], rdi
    mov qword ptr [rsp+336], r8
    mov qword ptr [rsp+344], r9
    mov qword ptr [rsp+352], r10
    mov qword ptr [rsp+360], r11
    mov qword ptr [rsp+368], r12
    mov qword ptr [rsp+376], r13
    mov qword ptr [rsp+384], r14
    mov qword ptr [rsp+392], r15

    movdqu xmmword ptr [rsp+32], xmm0
    movdqu xmmword ptr [rsp+48], xmm1
    movdqu xmmword ptr [rsp+64], xmm2
    movdqu xmmword ptr [rsp+80], xmm3
    movdqu xmmword ptr [rsp+96], xmm4
    movdqu xmmword ptr [rsp+112], xmm5
    movdqu xmmword ptr [rsp+128], xmm6
    movdqu xmmword ptr [rsp+144], xmm7
    movdqu xmmword ptr [rsp+160], xmm8
    movdqu xmmword ptr [rsp+176], xmm9
    movdqu xmmword ptr [rsp+192], xmm10
    movdqu xmmword ptr [rsp+208], xmm11
    movdqu xmmword ptr [rsp+224], xmm12
    movdqu xmmword ptr [rsp+240], xmm13
    movdqu xmmword ptr [rsp+256], xmm14
    movdqu xmmword ptr [rsp+272], xmm15

    lea rcx, [rsp+32]
    mov edx, checkpointId
    call MovementCheckpoint_PointDispatch

    movdqu xmm0, xmmword ptr [rsp+32]
    movdqu xmm1, xmmword ptr [rsp+48]
    movdqu xmm2, xmmword ptr [rsp+64]
    movdqu xmm3, xmmword ptr [rsp+80]
    movdqu xmm4, xmmword ptr [rsp+96]
    movdqu xmm5, xmmword ptr [rsp+112]
    movdqu xmm6, xmmword ptr [rsp+128]
    movdqu xmm7, xmmword ptr [rsp+144]
    movdqu xmm8, xmmword ptr [rsp+160]
    movdqu xmm9, xmmword ptr [rsp+176]
    movdqu xmm10, xmmword ptr [rsp+192]
    movdqu xmm11, xmmword ptr [rsp+208]
    movdqu xmm12, xmmword ptr [rsp+224]
    movdqu xmm13, xmmword ptr [rsp+240]
    movdqu xmm14, xmmword ptr [rsp+256]
    movdqu xmm15, xmmword ptr [rsp+272]

    mov rcx, qword ptr [rsp+288]
    mov rdx, qword ptr [rsp+296]
    mov rbx, qword ptr [rsp+304]
    mov rbp, qword ptr [rsp+312]
    mov rsi, qword ptr [rsp+320]
    mov rdi, qword ptr [rsp+328]
    mov r8, qword ptr [rsp+336]
    mov r9, qword ptr [rsp+344]
    mov r10, qword ptr [rsp+352]
    mov r11, qword ptr [rsp+360]
    mov r12, qword ptr [rsp+368]
    mov r13, qword ptr [rsp+376]
    mov r14, qword ptr [rsp+384]
    mov r15, qword ptr [rsp+392]

    add rsp, 400
    pop rax
    popfq
    jmp qword ptr [name&_Original]
name&_Bridge endp
endm

.code

; IDs are (MovementDomain_t <<8)|MovementCheckpointPoint_t.
MOVEMENT_CHECKPOINT MovementCheckpointClientDuckRequest, 000h
MOVEMENT_CHECKPOINT MovementCheckpointClientDuckDuration, 001h
MOVEMENT_CHECKPOINT MovementCheckpointClientDuckReverseUp, 002h
MOVEMENT_CHECKPOINT MovementCheckpointClientDuckReverseDown, 003h
MOVEMENT_CHECKPOINT MovementCheckpointClientJumpHeight, 004h
MOVEMENT_CHECKPOINT MovementCheckpointClientAcceleration, 005h
MOVEMENT_CHECKPOINT MovementCheckpointClientDeceleration, 006h
MOVEMENT_CHECKPOINT MovementCheckpointClientGroundPublish, 007h
MOVEMENT_CHECKPOINT MovementCheckpointClientStartGravity, 008h
MOVEMENT_CHECKPOINT MovementCheckpointClientFinishGravity, 009h
MOVEMENT_CHECKPOINT MovementCheckpointClientDuckFraction, 00Ah
MOVEMENT_CHECKPOINT MovementCheckpointAuthorityDuckRequest, 100h
MOVEMENT_CHECKPOINT MovementCheckpointAuthorityDuckDuration, 101h
MOVEMENT_CHECKPOINT MovementCheckpointAuthorityDuckReverseUp, 102h
MOVEMENT_CHECKPOINT MovementCheckpointAuthorityDuckReverseDown, 103h
MOVEMENT_CHECKPOINT MovementCheckpointAuthorityJumpHeight, 104h
MOVEMENT_CHECKPOINT MovementCheckpointAuthorityAcceleration, 105h
MOVEMENT_CHECKPOINT MovementCheckpointAuthorityDeceleration, 106h
MOVEMENT_CHECKPOINT MovementCheckpointAuthorityGroundPublish, 107h
MOVEMENT_CHECKPOINT MovementCheckpointAuthorityStartGravity, 108h
MOVEMENT_CHECKPOINT MovementCheckpointAuthorityFinishGravity, 109h
MOVEMENT_CHECKPOINT MovementCheckpointAuthorityDuckFraction, 10Ah

end
