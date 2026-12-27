OPTION CASEMAP:NONE
INCLUDE prefetch_layout.inc
EXTERN PFFleetK:DWORD
EXTERN PFFleetOrig:QWORD
EXTERN PFGameBase:QWORD

.code
PFFleetHint PROC
    ; RAX = copied ID array, RDX = non-null CFleet DB, RDI = i, R15 = n.
    ; The native ID load overwrites R8D. Both sides define RCX before use.
    mov     r8d, DWORD PTR [PFFleetK]
    test    r8d, r8d
    jz      nativeFleet
    add     r8, rdi
    cmp     r8, r15
    jae     nativeFleet
    test    rax, rax
    jz      nativeFleet
    mov     rcx, QWORD PTR [PFGameBase]
    cmp     r8d, DWORD PTR [rcx + PF_SimPF_Fleet_Ids + PF_CPdxArray_count]
    jge     nativeFleet
    mov     r8d, DWORD PTR [rax + r8*4]
    and     r8d, PF_TPdxRef_index_mask
    cmp     r8d, DWORD PTR [rdx + PF_TPdxRefDatabase_capacity]
    jae     nativeFleet
    mov     rcx, QWORD PTR [rdx + PF_TPdxRefDatabase_slots]
    test    rcx, rcx
    jz      nativeFleet
    imul    r8, r8, PF_TPdxRefDatabase_slot_size
    mov     rcx, QWORD PTR [rcx + r8 + PF_TPdxRefDatabase_slot_object]
    test    rcx, rcx
    jz      nativeFleet
    ; No dereference of the slot target. Native code still validates the full ID.
    prefetcht0 BYTE PTR [rcx + PF_SimPF_Fleet_CombatSpan]
    prefetcht0 BYTE PTR [rcx + PF_SimPF_Fleet_OrderCount]
    prefetcht0 BYTE PTR [rcx + PF_CFleet_selectable]
    prefetcht0 BYTE PTR [rcx + PF_CFleet_id]
nativeFleet:
    test    rdx, rdx
    jmp     QWORD PTR [PFFleetOrig]
PFFleetHint ENDP
END
