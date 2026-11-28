;=============================================================================;
;
; Purpose: FFA (free for all) bridges for team comparisons inside game
;          functions that no function detour can reach. Each bridge replaces
;          one compare-and-branch (see docs/re/server_features.md): it asks the
;          C++ resolver for the ownership relation of the two entities and
;          jumps to the game's own accept or reject continuation; a Native
;          relation runs the replaced comparison unchanged. Every register
;          the game uses after the site is preserved.
;
;=============================================================================;
option casemap:none

public FFA_ServerSmartAmmoBridge
public FFA_ClientSmartAmmoBridge
public FFA_ClientMinimapClassificationBridge
public FFA_ClientMinimapDefaultVisibilityBridge

extern FFA_ServerLiveRelationThunk : proc
extern FFA_ClientLiveRelationThunk : proc
extern FFA_ClientRelationThunk : proc

extern g_pFfaServerSmartAmmoAccept : qword
extern g_pFfaServerSmartAmmoReject : qword
extern g_pFfaClientSmartAmmoAccept : qword
extern g_pFfaClientSmartAmmoReject : qword
extern g_pFfaClientMinimapClassificationContinue : qword
extern g_pFfaClientMinimapDefaultVisibilityShow : qword
extern g_pFfaClientMinimapDefaultVisibilityEnemy : qword

; Relations returned by the resolvers (FfaOwnerRelation).
RELATION_FRIENDLY equ 1
RELATION_HOSTILE  equ 2

; Stack the SAVE_VOLATILES frame adds: 7 pushes and the 88h block.
SAVED_FRAME_SIZE equ 0C0h

SAVE_VOLATILES macro
	push rax
	push rcx
	push rdx
	push r8
	push r9
	push r10
	push r11
	sub rsp, 88h
	movdqu xmmword ptr [rsp+20h], xmm0
	movdqu xmmword ptr [rsp+30h], xmm1
	movdqu xmmword ptr [rsp+40h], xmm2
	movdqu xmmword ptr [rsp+50h], xmm3
	movdqu xmmword ptr [rsp+60h], xmm4
	movdqu xmmword ptr [rsp+70h], xmm5
endm

RESTORE_VOLATILES macro
	movdqu xmm0, xmmword ptr [rsp+20h]
	movdqu xmm1, xmmword ptr [rsp+30h]
	movdqu xmm2, xmmword ptr [rsp+40h]
	movdqu xmm3, xmmword ptr [rsp+50h]
	movdqu xmm4, xmmword ptr [rsp+60h]
	movdqu xmm5, xmmword ptr [rsp+70h]
	lea rsp, [rsp+88h]
	pop r11
	pop r10
	pop r9
	pop r8
	pop rdx
	pop rcx
	pop rax
endm

.code

;-----------------------------------------------------------------------------
; server_local.dll smart ammo target filter (0x5BFEB0), both team gates
; (0x5C0186, 0x5C019A): rbx = candidate, r15 = attacking player.
;-----------------------------------------------------------------------------
FFA_ServerSmartAmmoBridge proc
	SAVE_VOLATILES
	mov rcx, rbx
	mov rdx, r15
	call FFA_ServerLiveRelationThunk
	cmp al, RELATION_FRIENDLY
	je server_smart_ammo_friendly
	cmp al, RELATION_HOSTILE
	je server_smart_ammo_hostile
	RESTORE_VOLATILES

	mov eax, dword ptr [r15+47Ch]
	cmp dword ptr [rbx+47Ch], eax
	jne server_smart_ammo_accept
	jmp server_smart_ammo_reject
server_smart_ammo_friendly:
	RESTORE_VOLATILES
server_smart_ammo_reject:
	jmp qword ptr [g_pFfaServerSmartAmmoReject]
server_smart_ammo_hostile:
	RESTORE_VOLATILES
server_smart_ammo_accept:
	jmp qword ptr [g_pFfaServerSmartAmmoAccept]
FFA_ServerSmartAmmoBridge endp

;-----------------------------------------------------------------------------
; client.dll smart ammo target filter (0x4D0A90), team gate 0x4D0C56:
; rbx = candidate, r14 = the filter (attacker at [[r14+8]+10h]),
; eax = candidate team, esi = attacker team.
;-----------------------------------------------------------------------------
FFA_ClientSmartAmmoBridge proc
	SAVE_VOLATILES
	mov rcx, rbx
	mov rdx, qword ptr [r14+8]
	mov rdx, qword ptr [rdx+10h]
	call FFA_ClientLiveRelationThunk
	cmp al, RELATION_FRIENDLY
	je client_smart_ammo_friendly
	cmp al, RELATION_HOSTILE
	je client_smart_ammo_hostile
	RESTORE_VOLATILES

	cmp eax, esi
	jne client_smart_ammo_accept
	jmp client_smart_ammo_reject
client_smart_ammo_friendly:
	RESTORE_VOLATILES
client_smart_ammo_reject:
	jmp qword ptr [g_pFfaClientSmartAmmoReject]
client_smart_ammo_hostile:
	RESTORE_VOLATILES
client_smart_ammo_accept:
	jmp qword ptr [g_pFfaClientSmartAmmoAccept]
FFA_ClientSmartAmmoBridge endp

;-----------------------------------------------------------------------------
; client.dll minimap object update (0x38F1C0), right after the relationship
; classification (0x38F4B4): rdi = entity, rbx = minimap record
; (classification at +5Ch), local player at [rsp+50h].
;-----------------------------------------------------------------------------
FFA_ClientMinimapClassificationBridge proc
	SAVE_VOLATILES
	mov rcx, rdi
	mov rdx, qword ptr [rsp+SAVED_FRAME_SIZE+50h]
	call FFA_ClientRelationThunk
	cmp al, RELATION_FRIENDLY
	je client_minimap_friendly
	cmp al, RELATION_HOSTILE
	je client_minimap_hostile
	RESTORE_VOLATILES
	jmp client_minimap_continue

client_minimap_friendly:
	RESTORE_VOLATILES
	cmp dword ptr [rbx+5Ch], 1
	jne client_minimap_continue
	mov dword ptr [rbx+5Ch], 0
	jmp client_minimap_continue
client_minimap_hostile:
	RESTORE_VOLATILES
	mov dword ptr [rbx+5Ch], 1
client_minimap_continue:
	movss xmm2, dword ptr [rdi+1A3Ch]
	jmp qword ptr [g_pFfaClientMinimapClassificationContinue]
FFA_ClientMinimapClassificationBridge endp

;-----------------------------------------------------------------------------
; client.dll minimap object update, default visibility team gate
; (0x38F8DC): rdi = entity, ecx = entity team, edx = local team, local
; player at [rsp+50h].
;-----------------------------------------------------------------------------
FFA_ClientMinimapDefaultVisibilityBridge proc
	SAVE_VOLATILES
	mov rcx, rdi
	mov rdx, qword ptr [rsp+SAVED_FRAME_SIZE+50h]
	call FFA_ClientRelationThunk
	cmp al, RELATION_FRIENDLY
	je client_minimap_default_visibility_friendly
	cmp al, RELATION_HOSTILE
	je client_minimap_default_visibility_hostile
	RESTORE_VOLATILES

	cmp ecx, edx
	jne client_minimap_default_visibility_enemy
	jmp client_minimap_default_visibility_show
client_minimap_default_visibility_friendly:
	RESTORE_VOLATILES
client_minimap_default_visibility_show:
	jmp qword ptr [g_pFfaClientMinimapDefaultVisibilityShow]
client_minimap_default_visibility_hostile:
	RESTORE_VOLATILES
client_minimap_default_visibility_enemy:
	jmp qword ptr [g_pFfaClientMinimapDefaultVisibilityEnemy]
FFA_ClientMinimapDefaultVisibilityBridge endp

end
