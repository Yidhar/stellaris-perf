OPTION CASEMAP:NONE
INCLUDE prefetch_layout.inc
EXTERN PFAuraK:DWORD
EXTERN PFAuraOrig:QWORD
EXTERN PFGameBase:QWORD

.code
PFAuraHint PROC
    ; R15 = current ID, R12 = one past end. Both incoming paths use this
    ; same comparison. The two native loads overwrite EAX and R8.
    mov     r8d, DWORD PTR [PFAuraK]
    test    r8d, r8d
    jz      nativeAura
    lea     r8, [r15 + r8*4]
    cmp     r8, r12
    jae     nativeAura
    mov     rax, QWORD PTR [PFGameBase]
    mov     rax, QWORD PTR [rax + PF_TPdxRef_CFleet_pDatabase]
    test    rax, rax
    jz      nativeAura
    mov     r8d, DWORD PTR [r8]
    and     r8d, PF_TPdxRef_index_mask
    cmp     r8d, DWORD PTR [rax + PF_TPdxRefDatabase_capacity]
    jae     nativeAura
    mov     rax, QWORD PTR [rax + PF_TPdxRefDatabase_slots]
    test    rax, rax
    jz      nativeAura
    imul    r8, r8, PF_TPdxRefDatabase_slot_size
    mov     rax, QWORD PTR [rax + r8 + PF_TPdxRefDatabase_slot_object]
    test    rax, rax
    jz      nativeAura
    prefetcht0 BYTE PTR [rax + PF_CFleet_selectable]
    prefetcht0 BYTE PTR [rax + PF_CFleet_id]
nativeAura:
    cmp     r15, r12
    jmp     QWORD PTR [PFAuraOrig]
PFAuraHint ENDP
END
