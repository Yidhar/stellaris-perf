; Windows x64, only at the verified Render2dTree visibility dispatch.
; RBX is the live node. RAX is overwritten by the displaced load; flags,
; R10 and R11 are dead before the virtual call. No calls or stack accesses.
; A predicted address is ONLY an operand of PREFETCHT0, never a load.
; Streams and offsets are defined and statically checked in perf_frame_walks.cpp.
OPTION CASEMAP:NONE
EXTERN TreeStream:BYTE
EXTERN TreeResume:QWORD

.code
FrameTreeHint PROC
    mov rax,gs:[30h]               ; NtCurrentTeb() on Win64
    cmp rax,QWORD PTR [TreeStream]
    jne original
    mov r10,QWORD PTR [TreeStream+8]   ; cursor
    cmp r10,QWORD PTR [TreeStream+16]  ; end
    jae original
    cmp r10,QWORD PTR [TreeStream+24]  ; previous end minus lookahead
    jae recordNode
    mov r11,QWORD PTR [TreeStream+32]  ; lookahead in bytes
    mov rax,[r10+r11]
    prefetcht0 [rax]
    mov r11,QWORD PTR [TreeStream+40]  ; SDK offset of child link
    prefetcht0 [rax+r11]
recordNode:
    cmp DWORD PTR [TreeStream+48],0
    je storeNode
    cmp r10,QWORD PTR [TreeStream+56]
    jae storeNode
    cmp rbx,[r10]
    jne storeNode
    inc DWORD PTR [TreeStream+52]
storeNode:
    mov [r10],rbx
    add r10,8
    mov QWORD PTR [TreeStream+8],r10
original:
    jmp QWORD PTR [TreeResume]     ; replay both movs, then issue the game's original virtual call
FrameTreeHint ENDP
END
