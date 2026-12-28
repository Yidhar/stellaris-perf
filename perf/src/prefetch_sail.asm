; Movement ship job. Hint only within this thread's claimed half-open
; [ebx,esi) range. No ship loads, counter updates or calls. RAX/RCX
; replaced by native MOVs; flags dead before the next virtual call.
OPTION CASEMAP:NONE
INCLUDE prefetch_layout.inc
EXTERN PFSailK:DWORD
EXTERN PFSailOrig:QWORD

.code
PFSailHint PROC
    mov     ecx, DWORD PTR [PFSailK]
    test    ecx, ecx
    jz      nativeSail
    add     ecx, ebx
    cmp     ecx, esi
    jae     nativeSail
    mov     rax, QWORD PTR [r14]
    cmp     ecx, DWORD PTR [rax+PF_CPdxArray_count]
    jge     nativeSail
    mov     rax, QWORD PTR [rax+PF_CPdxArray_data]
    test    rax, rax
    jz      nativeSail
    mov     rax, QWORD PTR [rax+rcx*8]
    test    rax, rax
    jz      nativeSail
    prefetcht0 BYTE PTR [rax]
    prefetcht0 BYTE PTR [rax+PF_SimPF_Sail_iface]
    prefetcht0 BYTE PTR [rax+PF_CShip_fleet]
    prefetcht0 BYTE PTR [rax+PF_SimPF_Sail_pos]
    prefetcht0 BYTE PTR [rax+PF_SimPF_Sail_state]
    prefetcht0 BYTE PTR [rax+PF_SimPF_Sail_timer]
nativeSail:
    jmp     QWORD PTR [PFSailOrig]
PFSailHint ENDP
END
