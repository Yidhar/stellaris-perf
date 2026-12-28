; 4.6 Win64: tail-forward the live registers, stack arguments and return PC.
; All displaced entries define flags before reading them. Forwarding does
; not clobber volatile GPRs or SIMD registers. No calls or stack writes.
OPTION CASEMAP:NONE
EXTERN NameGuardArmed:DWORD
include prefetch_layout.inc
EXTERN NameVarDrops:QWORD
EXTERN NameSaveDrops:QWORD
EXTERN NameInsertDrops:QWORD
EXTERN NameVariableOriginal:QWORD
EXTERN NameCopyOriginal:QWORD
EXTERN NameGlobalOriginal:QWORD
EXTERN NameLocalOriginal:QWORD
EXTERN NameTooltipOriginal:QWORD
EXTERN NameInsertOriginal:QWORD

EXTERN NameNullTarget:QWORD
EXTERN NameVarGetOriginal:QWORD
EXTERN NameVarHasOriginal:QWORD
EXTERN NameVarClearOriginal:QWORD
EXTERN NameTargetGetOriginal:QWORD
EXTERN NameTargetClearOriginal:QWORD
EXTERN NameScopeGetOriginal:QWORD
EXTERN NameScopeTipGetOriginal:QWORD

EXTERN WideActive:DWORD
EXTERN WideGet:PROC
EXTERN WideHas:PROC
EXTERN WideClear:PROC
EXTERN WideInsert:PROC
EXTERN WidePair:PROC

.code
; R9 points to a u16, also the first element of the pair on the copy path.
; result.second = true means the caller must NOT store into result.first.
; No slot is actually inserted. Only the checked callers use this protocol.
GUARD_VAR MACRO procName, original, wide
LOCAL pass
procName PROC
    cmp WideActive, 0
    jne wide
    cmp word ptr [r9], -1
    jne pass
    cmp NameGuardArmed, 0
    je pass
    lock inc NameVarDrops
    mov qword ptr [rdx], 0
    mov byte ptr [rdx+PF_NameId_inserted], 1
    mov rax, rdx
    ret
pass:
    jmp qword ptr [original]
procName ENDP
ENDM
GUARD_VAR NameVariableGate, NameVariableOriginal, WideInsert
GUARD_VAR NameCopyGate, NameCopyOriginal, WidePair

; Save can overwrite in place, without calling InsertAtEmplace.
GUARD_SAVE MACRO procName, original
LOCAL pass
procName PROC
    cmp dx, -1
    jne pass
    cmp NameGuardArmed, 0
    je pass
    lock inc NameSaveDrops
    ret
pass:
    jmp qword ptr [original]
procName ENDP
ENDM
GUARD_SAVE NameGlobalGate, NameGlobalOriginal
GUARD_SAVE NameLocalGate, NameLocalOriginal
GUARD_SAVE NameTooltipGate, NameTooltipOriginal

; Also reached AFTER the whole save record has been consumed. No caller
; uses the returned reference on this build. Never skip the reader itself.
NameInsertGate PROC
    cmp word ptr [r8+PF_NameId_target], -1
    jne passItem
    cmp NameGuardArmed, 0
    je passItem
    lock inc NameInsertDrops
    xor eax, eax
    ret
passItem:
    jmp qword ptr [NameInsertOriginal]
NameInsertGate ENDP

; An unresolved name must not find (or clear) a pre-existing bad key.
; Keep DX intact: GetTarget asks Has and reuses DX on BOTH branches.
NameVarGetGate PROC
    cmp WideActive, 0
    jne WideGet
    cmp r8w, -1
    jne validVariable
    cmp NameGuardArmed, 0
    je validVariable
    mov qword ptr [rdx], 0
    mov rax, rdx
    ret
validVariable:
    jmp qword ptr [NameVarGetOriginal]
NameVarGetGate ENDP

MISSING MACRO procName, original, target
LOCAL pass
procName PROC
    cmp dx, -1
    jne pass
    cmp NameGuardArmed, 0
    je pass
IF target
    ; The engine tests the null object's virtual IsValid, never a C++ null.
    mov rax, NameNullTarget
    mov rax, [rax]
ELSE
    xor eax, eax
ENDIF
    ret
pass:
    jmp qword ptr [original]
procName ENDP
ENDM
MISSING NarrowHas, NameVarHasOriginal, 0
MISSING NarrowClear, NameVarClearOriginal, 0
NameVarClearGate PROC
    cmp WideActive, 0
    jne WideClear
    jmp NarrowClear
NameVarClearGate ENDP

; RDX carries the original key to the next call / the flag fallback.
NameVarHasGate PROC
    cmp WideActive, 0
    je NarrowHas
    mov r8, [rsp]
    jmp KeepDx
NameVarHasGate ENDP
KeepDx PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov [rsp+20h], rdx
    call WideHas
    mov rdx, [rsp+20h]
    add rsp, 28h
    ret
KeepDx ENDP
MISSING NameTargetClearGate, NameTargetClearOriginal, 0
MISSING NameTargetGetGate, NameTargetGetOriginal, 1
MISSING NameScopeGetGate, NameScopeGetOriginal, 1
MISSING NameScopeTipGetGate, NameScopeTipGetOriginal, 1
END
