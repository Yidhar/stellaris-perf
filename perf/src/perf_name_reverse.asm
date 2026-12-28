; A reverse lookup originally assigned a single register with no calls,
; sometimes in the middle of formatting a log message. Preserve all others
; including R9 and the vector registers. The selector is a checked DWORD.
OPTION CASEMAP:NONE
include prefetch_layout.inc
EXTERN WidePages:QWORD
EXTERN WideLegacy:QWORD
EXTERN WideError:QWORD
.code
LOOK MACRO entry, key, lowkey, result
LOCAL legacy, miss, done
entry PROC FRAME
    push r10
    .allocstack 8
    .endprolog
    mov r10d, key
    shr r10d, 16
    je legacy
    mov result, WidePages
    mov result, [result+r10*8]
    test result, result
    jz miss
    movzx r10d, lowkey
    mov result, [result+r10*8]
    test result, result
    jnz done
    jmp miss
legacy:
    mov result, WideLegacy
    cmp key, dword ptr [result+PF_CPdxArray_count]
    jae miss
    mov r10d, key
    imul r10, r10, PF_NameStringSize
    add r10, [result+PF_CPdxArray_data]
    mov result, r10
    jmp done
miss:
    mov result, WideError
done:
    pop r10
    ret
entry ENDP
ENDM
LOOK WideAC, eax, ax, rcx
LOOK WideAD, eax, ax, rdx
LOOK WideAB, eax, ax, rbx
LOOK WideCD, ecx, cx, rdx
LOOK WideSC, esi, si, rcx
END
