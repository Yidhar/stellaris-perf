; Build the pointer list, before the current ID is masked. No object loads:
; ID and vptr can land on different cache lines. RCX and flags are overwritten
; in the trampoline. R10/R11 are dead before the validity virtual.
OPTION CASEMAP:NONE
INCLUDE prefetch_layout.inc
EXTERN PFCollectK:DWORD
EXTERN PFCollectOrig:QWORD

.code
PFCollectHint PROC
    mov ecx, DWORD PTR [PFCollectK]
    test ecx, ecx
    jle resume
    lea r10, [rdi+rcx*4]
    cmp r10, r15
    jae resume
    ; RDI has already been read by the engine. Admit future reads only
    ; inside both its original span and the current state-owned ID list.
    mov rcx, QWORD PTR [r13+PF_SimPF_Collect_data]
    test rcx, rcx
    jz resume
    cmp rdi, rcx
    jb resume
    movsxd r11, DWORD PTR [r13+PF_SimPF_Collect_count]
    test r11d, r11d
    jle resume
    lea rcx, [rcx+r11*4]
    cmp r15, rcx
    jne resume
    ; R8 is the current non-null ship DB (prior test/je).
    mov ecx, DWORD PTR [r10]
    and ecx, PF_TPdxRef_index_mask
    cmp ecx, DWORD PTR [r8+PF_TPdxRefDatabase_capacity]
    jae resume
    mov r11, QWORD PTR [r8+PF_TPdxRefDatabase_slots]
    test r11, r11
    jz resume
    imul rcx, rcx, PF_TPdxRefDatabase_slot_size
    mov r10, QWORD PTR [r11+rcx+PF_TPdxRefDatabase_slot_object]
    test r10, r10
    jz resume
    prefetcht0 BYTE PTR [r10]
    prefetcht0 BYTE PTR [r10+PF_CShip_id]
resume:
    jmp QWORD PTR [PFCollectOrig]
PFCollectHint ENDP
END
