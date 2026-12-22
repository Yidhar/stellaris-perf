; MinHook redirects these CALL sites with JMPs. RSP still has the
; engine's outgoing shadow space. Use a real call/return pair, not a forged
; return address. Preserve the engine's continuation even on a native miss.
EXTERN GatewayLinked:PROC
EXTERN GatewayCountry:PROC
EXTERN GatewayFinishDistance:PROC
EXTERN GatewayContinue0:QWORD
EXTERN GatewayContinue2:QWORD
EXTERN GatewayContinue3:QWORD

.code
; Forward all seven original arguments, then the three nonvolatile registers
; whose dataflow is validated in the SDK, and the real return address. All
; stack positions here are x64 ABI argument slots, not engine object fields.
GatewayDistanceEntry PROC FRAME
    sub rsp, 58h
    .allocstack 58h
    .endprolog
    mov rax, [rsp+80h]
    mov [rsp+20h], rax
    mov rax, [rsp+88h]
    mov [rsp+28h], rax
    mov rax, [rsp+90h]
    mov [rsp+30h], rax
    mov [rsp+38h], r12
    mov [rsp+40h], r14
    mov [rsp+48h], r15
    mov rax, [rsp+58h]
    mov [rsp+50h], rax
    call GatewayFinishDistance
    add rsp, 58h
    ret
GatewayDistanceEntry ENDP

GatewaySite0 PROC
    ; RCX = active_connections, RDX = &target, RBX = source bypass,
    ; R12 = pointer to country reference. AL=0/1 is the conjunction.
    ; AL=2/3 is just the original first test (off or out of scope).
    mov r8, rbx
    mov r9, r12
    call GatewayCountry
    cmp al, 2
    jb paired
    sub al, 2
    jmp QWORD PTR [GatewayContinue0]
paired:
    jmp QWORD PTR [GatewayContinue2]
GatewaySite0 ENDP
GatewaySite3 PROC
    call GatewayLinked
    jmp QWORD PTR [GatewayContinue3]
GatewaySite3 ENDP
END
