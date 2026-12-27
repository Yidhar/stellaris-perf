OPTION CASEMAP:NONE
INCLUDE prefetch_layout.inc
EXTERN PFShipK:DWORD
EXTERN PFShipDeep:DWORD
EXTERN PFShipOrig:QWORD
EXTERN PFGameBase:QWORD

; Distances are halved in place, so the one upper-bound check covers
; both offsets. The filtered vector alone does not prove an object's ID.
; Re-resolve from the live source list, require the same pointer in both
; lists and the complete ID in the slot object. No speculative array read
; until count > 0. A miss at either distance just ends this set of hints.
PFShipSection MACRO first
    shr     eax, 1
    mov     r9d, DWORD PTR [rcx+rax*4]
    mov     r10d, r9d
    and     r10d, PF_TPdxRef_index_mask
    cmp     r10d, r8d
    jae     shipResume
    imul    r10, r10, PF_TPdxRefDatabase_slot_size
    mov     r10, QWORD PTR [r11+r10+PF_TPdxRefDatabase_slot_object]
    test    r10, r10
    jz      shipResume
    cmp     QWORD PTR [rdx+rax*8], r10
    jne     shipResume
    cmp     DWORD PTR [r10+PF_CShip_id], r9d
    jne     shipResume
    cmp     DWORD PTR [r10+PF_SimPF_Ship_sectionCount], 0
    jle     shipResume
    mov     r10, QWORD PTR [r10+PF_SimPF_Ship_sections]
    test    r10, r10
    jz      shipResume
    IF first
        mov     r10, QWORD PTR [r10]
        test    r10, r10
        jz      shipResume
        prefetcht0 BYTE PTR [r10+PF_SimPF_Ship_craftCount]
    ELSE
        prefetcht0 BYTE PTR [r10]
    ENDIF
ENDM

.code
; Entry is the MOV following the loop back-edge. No volatile GPR or
; status flag is live there; no stack, XMM, MXCSR or nonvolatile changes.
; R13 = game state, RDI = i, R12 = original number of source IDs.
PFShipHint PROC
    mov     eax, DWORD PTR [PFShipK]
    test    eax, eax
    jle     shipResume
    lea     rcx, [rdi+rax]
    cmp     rcx, r12
    jge     shipResume
    mov     rdx, QWORD PTR [PFGameBase]
    movsxd  r8, DWORD PTR [rdx+PF_CGameState_ShipArray+PF_CPdxArray_count]
    cmp     rcx, r8
    jge     shipResume
    mov     r9, QWORD PTR [rdx+PF_CGameState_ShipArray+PF_CPdxArray_data]
    test    r9, r9
    jz      shipResume
    mov     r10, QWORD PTR [r9+rcx*8]
    test    r10, r10
    jz      shipResume
    prefetcht0 BYTE PTR [r10+PF_CShip_id]
    prefetcht0 BYTE PTR [r10+PF_CShip_fleet]  ; sdk::ent::CShip::fleet
    prefetcht0 BYTE PTR [r10+PF_SimPF_Ship_sections]
    cmp     DWORD PTR [PFShipDeep], 0
    je      shipResume

    movsxd  r8, DWORD PTR [r13+PF_SimPF_Ship_idCount]
    cmp     rcx, r8
    jge     shipResume
    mov     rcx, QWORD PTR [r13+PF_SimPF_Ship_ids]
    test    rcx, rcx
    jz      shipResume
    lea     rcx, [rcx+rdi*4]
    mov     r8, QWORD PTR [rdx+PF_TPdxRef_CShip_pDatabase]
    test    r8, r8
    jz      shipResume
    lea     rdx, [r9+rdi*8]
    mov     r11, QWORD PTR [r8+PF_TPdxRefDatabase_slots]
    test    r11, r11
    jz      shipResume
    mov     r8d, DWORD PTR [r8+PF_TPdxRefDatabase_capacity]
    PFShipSection 0
    PFShipSection 1
shipResume:
    jmp     QWORD PTR [PFShipOrig]
PFShipHint ENDP
END
