; The engine just returned from a Win64 CALL at both the grow and
; predicate sites. The pre-enumeration site is itself setting up a CALL.
; RSP is aligned and has the outgoing home area. Keep RBX/EDI/R15 intact,
; do not invent a return address; MinHook replays every displaced op.
EXTERN SpeciesScratchAfterReserve:PROC
EXTERN SpeciesScratchGrowResume:QWORD
EXTERN SpeciesScratchObserveZero:PROC
EXTERN SpeciesScratchObserveChild:PROC
EXTERN SpeciesScratchZeroResume:QWORD
EXTERN SpeciesScratchChildResume:QWORD
.code
SpeciesScratchGrowSite PROC
    mov rcx, rbx
    mov edx, edi
    call SpeciesScratchAfterReserve
    jmp QWORD PTR [SpeciesScratchGrowResume]      ; cmp length,edi / jge join
SpeciesScratchGrowSite ENDP
SpeciesScratchZeroSite PROC
    mov rcx, rbx
    call SpeciesScratchObserveZero
    jmp QWORD PTR [SpeciesScratchZeroResume]      ; mov rdx,r15 / mov rcx,[rbx+data]
SpeciesScratchZeroSite ENDP
SpeciesScratchChildSite PROC
    movzx ecx, al
    call SpeciesScratchObserveChild               ; returns the original AL
    jmp QWORD PTR [SpeciesScratchChildResume]     ; test al,al / jne success
SpeciesScratchChildSite ENDP

END
