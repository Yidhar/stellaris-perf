; Fleet ID list -> *predicted* home bucket. No fleet or bucket loads.
; Keep RAX (current live data) and RDX (DB); R8 overwritten at entry,
; RCX and R9/R10/R11 dead, flags overwritten by the ID mask.
OPTION CASEMAP:NONE
INCLUDE prefetch_layout.inc
EXTERN PFPostK:DWORD
EXTERN PFPostOrig:QWORD
EXTERN PFGameBase:QWORD

.code
PFPostHint PROC
    mov r10d, DWORD PTR [PFPostK]
    test r10d, r10d
    jle resume
    add r10, r15
    cmp r10, r12
    jae resume
    test rax, rax
    jz resume
    mov r11, QWORD PTR [PFGameBase]
    cmp DWORD PTR [r11+PF_SimPF_Post_FleetRefs+PF_CPdxArray_count], r12d
    jne resume
    mov r8d, DWORD PTR [rax+r10*4]
    mov r9d, DWORD PTR [r11+PF_CombatParticipantsPerFleet+PF_Participant_mask]
    mov r11, QWORD PTR [r11+PF_CombatParticipantsPerFleet+PF_Participant_slots]
    ; Full little-endian ID, including generation. An invalid ID, a
    ; collision, or a moved key can only mispredict a valid first slot.
    movzx ecx, r8b
    xor ecx, PF_Participant_hashBasis
    imul ecx, ecx, PF_Participant_hashPrime
    REPT 3
        shr r8d, 8
        movzx r10d, r8b
        xor ecx, r10d
        imul ecx, ecx, PF_Participant_hashPrime
    ENDM
    test r11, r11
    jz resume
    test r9d, r9d
    jle resume
    lea r10d, [r9+1]
    test r9d, r10d
    jnz resume
    and ecx, r9d
    imul rcx, rcx, PF_Participant_stride
    add r11, rcx
    prefetcht0 BYTE PTR [r11+PF_Participant_probe]
    prefetcht0 BYTE PTR [r11+PF_Participant_value+2*PF_Participant_array+PF_CPdxArray_count]
    prefetcht0 BYTE PTR [r11+PF_Participant_value+4*PF_Participant_array+PF_CPdxArray_count]
resume:
    jmp QWORD PTR [PFPostOrig]
PFPostHint ENDP
END
