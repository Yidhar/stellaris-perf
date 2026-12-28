; Observe only normal graph exhaustion. The SDK proves the loop restore and
; branch at this site. R12 = records, R14 = flags, R15D = count; the following
; code overwrites RBX and reads only nonvolatile registers and stack locals.
EXTERN FleetSearchExhausted:PROC
EXTERN FleetExhaustNext:QWORD
.code
FleetExhaustEntry PROC FRAME
    sub rsp,20h
    .allocstack 20h
    .endprolog
    mov rcx,r12
    mov rdx,r14
    mov r8d,r15d
    call FleetSearchExhausted
    add rsp,20h
    jmp QWORD PTR [FleetExhaustNext]
FleetExhaustEntry ENDP
END
