; Only the captured Win64 body with the reviewed register/data flow is accepted.
; Both JMPs arrive after eight pushes and a frame allocation (aligned RSP).
; The 5-byte trampoline still stores R13D before TEST. EDX and R8 hold the
; slot byte and branch, RAX the DB, R13D the loop bound. Flags die at TEST.
; RBX/RBP/RSI/RDI and R12..R15 except the deliberate bound are callee-saved.
; R9-11, RCX and volatile vector registers are dead after the preceding vcall.
OPTION CASEMAP:NONE
EXTERN UtilityPrefixPlan:PROC
EXTERN UtilityPrefixHeadNative:QWORD
EXTERN UtilityPrefixKeepNative:QWORD
EXTERN UtilityPrefixObserved:PROC
.code
UtilityPrefixHead PROC FRAME
    sub rsp,40h
    .allocstack 40h
    .endprolog
    mov [rsp+20h],rax
    mov [rsp+28h],rdx
    mov [rsp+30h],r8
    mov r9,rax
    lea rcx,[rsp+40h]
    call UtilityPrefixPlan
    mov rdx,[rsp+28h]
    mov r8,[rsp+30h]
    test rax,rax
    jz Unchanged
    ; UtilityPrefixPlan returned the address of {private base, count} in C++ storage.
    mov r13d,DWORD PTR [rax+8]
    mov rax,QWORD PTR [rax]
    jmp Resume
Unchanged:
    mov rax,[rsp+20h]
Resume:
    add rsp,40h
    jmp QWORD PTR [UtilityPrefixHeadNative]
UtilityPrefixHead ENDP
; Our witness runs before the original owner's virtual call. The displaced
; instruction loads RBX. Flags are dead. No volatile value reaches a reader
; past the original LEA RCX, MOV RAX, CALL. No side-effectful call repeated.
UtilityPrefixKeep PROC FRAME
    sub rsp,20h
    .allocstack 20h
    .endprolog
    mov rcx,rsi
    mov edx,r15d
    call UtilityPrefixObserved
    add rsp,20h
    jmp QWORD PTR [UtilityPrefixKeepNative]
UtilityPrefixKeep ENDP
END
