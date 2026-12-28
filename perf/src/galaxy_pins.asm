; At the first instruction after the native pin Draw. RBX is the byte offset,
; RDI the remaining count (including this draw). All arguments to the next
; iteration are reloaded. The original ADD/SUB in the trampoline produce the
; flags for JNE. No live volatile GPR or XMM crosses the native Draw call.
; Its stack is already aligned and its home space is available.
EXTERN PinMore:PROC
EXTERN PinOriginal:QWORD
EXTERN PinMode:DWORD
EXTERN PinVerify:DWORD
PUBLIC PinAdvance
.code
PinAdvance PROC
    cmp DWORD PTR [PinVerify], 0
    jne first
    cmp DWORD PTR [PinMode], 0
    je resumeLoop
    test rbx, rbx
    jz first
    cmp rdi, 1
    jne resumeLoop
first:
    mov rcx, r14
    mov rdx, rsi
    mov r8, rsp
    mov r9, rdi
    mov QWORD PTR [rsp+20h], rbx
    call PinMore
    test rax, rax
    jz resumeLoop
    mov rbx, rax
    mov edi, 2
resumeLoop:
    jmp QWORD PTR [PinOriginal]
PinAdvance ENDP
END
