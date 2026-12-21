; MinHook redirects these CALL sites with JMPs. RSP still has the
; engine's outgoing shadow space. Use a real call/return pair, not a forged
; return address. Preserve the engine's continuation even on a native miss.
EXTERN GatewayLinked:PROC
EXTERN GatewayCountry:PROC
EXTERN GatewayContinue0:QWORD
EXTERN GatewayContinue2:QWORD
EXTERN GatewayContinue3:QWORD

.code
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
