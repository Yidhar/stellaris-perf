; 4.6.2, only exact, fully fingerprinted flag consumers.
; Each adapter is reached via a call replacing an internal block whose
; original function had already set up its stack and saved nonvolatiles.
; Results in nonvolatile registers are intentional (see each continuation).
OPTION CASEMAP:NONE
include prefetch_layout.inc
EXTERN WideFlag_LoadKey:PROC
EXTERN WideFlag_LoadRow:PROC
EXTERN WideFlag_WriteName:PROC
EXTERN WideFlag_WriteValue:PROC
EXTERN WideFlag_Copy:PROC
EXTERN WideFlag_Equal:PROC
EXTERN WideFlag_DatePut:PROC
EXTERN WideFlag_Relation:PROC
EXTERN WideFlag_Days:PROC
EXTERN WideFlag_Has:PROC

startGate MACRO gate
gate PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
ENDM
endGate MACRO gate
    add rsp, 28h
    ret
gate ENDP
ENDM

.code
; A native name allocation enters with R14=host, RDI=reader. ESI
; survives until the append block, including nested value reads.
startGate WideFlag_Input
    lea rcx, [rsp+30h+PF_WideFlag_ReadNameSP]
    call WideFlag_LoadKey
    mov esi, eax
endGate WideFlag_Input
startGate WideFlag_Append
    mov rcx, r14
    mov edx, esi
    mov r8d, [rbp+PF_WideFlag_ReadDateBP]
    mov r9d, [rsp+30h+PF_WideFlag_ReadDaysSP]
    call WideFlag_LoadRow
endGate WideFlag_Append

; Original CString assignment and writer calls run exactly once. R12 is
; the slot; RBX is reloaded from the original frame at each loop tail.
startGate WideFlag_Output
    mov rcx, rbx
    mov rdx, r12
    call WideFlag_WriteName
    mov rdx, rax
endGate WideFlag_Output
startGate WideFlag_Value
    mov rcx, rbx
    mov rdx, r12
    call WideFlag_WriteValue
    mov [rbp+PF_WideFlag_WriteDaysBP], eax
    shr rax, 32
    mov ebx, eax
endGate WideFlag_Value

; CopyFlagsAndVariables: the following code reloads its variables and
; uses the existing wide variable adapter. Do not touch the scope itself.
startGate WideFlag_Transfer
    mov rcx, rdi
    mov rdx, r15
    call WideFlag_Copy
endGate WideFlag_Transfer

; Pass species objects, AL drives the original negative branch.
startGate WideFlag_Compare
    mov rcx, rsi
    mov rdx, rdi
    call WideFlag_Equal
endGate WideFlag_Compare

; All duration expressions have already been evaluated at this point.
startGate WideFlag_Date
    mov rcx, rsi
    movzx edx, bp
    mov r8d, ebx
    mov r9d, r10d
    call WideFlag_DatePut
endGate WideFlag_Date
startGate WideFlag_Rel
    mov rcx, rax
    movzx edx, bx
    call WideFlag_Relation
    mov edx, eax
endGate WideFlag_Rel

; Original caller epilogues consume AL; the two nonvolatile restores
; displaced along with each search use offsets from the parent frame.
startGate WideFlag_Time
    mov rcx, rax
    movzx edx, bx
    mov r8, rsi
    call WideFlag_Days
    mov rdi, [rsp+30h+PF_WideFlag_DaysDI]
    mov rsi, [rsp+30h+PF_WideFlag_DaysSI]
endGate WideFlag_Time
startGate WideFlag_Check
    mov rcx, rax
    movzx edx, bx
    call WideFlag_Has
    mov rdi, [rsp+30h+PF_WideFlag_HasDI]
    mov rsi, [rsp+30h+PF_WideFlag_HasSI]
endGate WideFlag_Check
END
