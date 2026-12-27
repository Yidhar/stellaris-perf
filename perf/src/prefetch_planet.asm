; First serial planet list only. RAX is overwritten at the first original
; instruction, R11 and flags are dead before the virtual. No queue loads.
OPTION CASEMAP:NONE
INCLUDE prefetch_layout.inc
EXTERN PFPlanetK:DWORD
EXTERN PFPlanetOrig:QWORD

.code
PFPlanetHint PROC
    mov eax, DWORD PTR [PFPlanetK]
    test eax, eax
    jle resume
    add rax, rsi
    cmp rax, r12
    jae resume
    cmp DWORD PTR [r15+PF_SimPF_Planet_count], r12d
    jne resume
    mov r11, QWORD PTR [r15+PF_SimPF_Planet_data]
    test r11, r11
    jz resume
    mov rax, QWORD PTR [r11+rax*8]
    test rax, rax
    jz resume
    prefetcht0 BYTE PTR [rax+PF_SimPF_Planet_firstQueueCount]
    prefetcht0 BYTE PTR [rax+PF_SimPF_Planet_secondQueueCount]
resume:
    jmp QWORD PTR [PFPlanetOrig]
PFPlanetHint ENDP
END
