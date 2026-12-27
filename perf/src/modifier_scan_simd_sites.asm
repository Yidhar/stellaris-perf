; Windows x64; no run-time code generator. The two hot sites are entered
; only AFTER the engine's own head comparison has missed. No live register
; except the index is an output. The layout rule pins the containing body,
; including the prologue, both flag consumers and both exits of each scan.
OPTION CASEMAP:NONE
EXTERN ModifierScanMode:DWORD
EXTERN ModifierScanHit0:QWORD
EXTERN ModifierScanHit1:QWORD
EXTERN ModifierScanMiss0:QWORD
EXTERN ModifierScanMiss1:QWORD
EXTERN ModifierScanBack0:QWORD
EXTERN ModifierScanBack1:QWORD
EXTERN ModifierScanTop0:QWORD
EXTERN ModifierScanTop1:QWORD
EXTERN ModifierScanObserve0:PROC
EXTERN ModifierScanObserve1:PROC

; The entry point, if enabled partway through a call, can see any valid
; index in EAX, not just zero. ESI is the signed, positive original count.
; RCX must hold the first matching index at the hit exit. R11, XMM0-4
; and flags are dead on both exits. No call, stack use, or data store.
SCAN_TAIL MACRO ids, needle, setting, nativePtr, hitPtr, missPtr
    LOCAL original, scalartest, scalar, full, fourtest, four, found, match, nohit
    cmp  DWORD PTR [setting],1
    jne  original
    inc  eax
    cmp  esi,32
    jl   scalartest
    movd xmm0,needle
    pshufd xmm0,xmm0,0
    lea  r11d,[rsi-16]
    cmp  eax,r11d
    jg   fourtest
full:
    ; 16 lanes in address order. Each signed pack preserves 0 and -1,
    ; producing exactly one bit per source lane for PMOVMSKB.
    movdqu xmm1,XMMWORD PTR [ids+rax*4]
    movdqu xmm2,XMMWORD PTR [ids+rax*4+16]
    movdqu xmm3,XMMWORD PTR [ids+rax*4+32]
    movdqu xmm4,XMMWORD PTR [ids+rax*4+48]
    pcmpeqd xmm1,xmm0
    pcmpeqd xmm2,xmm0
    pcmpeqd xmm3,xmm0
    pcmpeqd xmm4,xmm0
    packssdw xmm1,xmm2
    packssdw xmm3,xmm4
    packsswb xmm1,xmm3
    pmovmskb ecx,xmm1
    test ecx,ecx
    jnz  found
    add  eax,16
    cmp  eax,r11d
    jle  full
fourtest:
    add  r11d,12
    cmp  eax,r11d
    jg   scalartest
four:
    movdqu xmm1,XMMWORD PTR [ids+rax*4]
    pcmpeqd xmm1,xmm0
    movmskps ecx,xmm1
    test ecx,ecx
    jnz  found
    add  eax,4
    cmp  eax,r11d
    jle  four
scalartest:
    cmp  eax,esi
    jge  nohit
scalar:
    ; Original scalar order for every short table and the final 0..3 IDs.
    movsxd rcx,eax
    cmp  DWORD PTR [ids+rcx*4],needle
    je   match
    inc  eax
    cmp  eax,esi
    jl   scalar
nohit:
    jmp  QWORD PTR [missPtr]
found:
    bsf  ecx,ecx
    add  eax,ecx
    movsxd rcx,eax
match:
    jmp  QWORD PTR [hitPtr]
original:
    jmp  QWORD PTR [nativePtr]
ENDM

.code
ALIGN 16
ModifierScanNext0 PROC
    SCAN_TAIL rdx,r9d,ModifierScanMode,ModifierScanBack0,ModifierScanHit0,ModifierScanMiss0
ModifierScanNext0 ENDP
ALIGN 16
ModifierScanNext1 PROC
    SCAN_TAIL r8,edx,ModifierScanMode,ModifierScanBack1,ModifierScanHit1,ModifierScanMiss1
ModifierScanNext1 ENDP

; Only in verify mode: observe the FIRST iteration and then always
; execute the engine loop (including the displaced compare via MinHook).
; This is not present in fast mode. RSP is aligned between engine calls.
; RBP = table; RDX, R8, R9, R10 may still be live. RCX is overwritten
; by the first displaced instruction, and RAX was zero.
SCAN_OBSERVER MACRO entryName,ids,needle,observer,originalPtr
    LOCAL resume
entryName PROC FRAME
    sub  rsp,40h
    .allocstack 40h
    .endprolog
    test eax,eax
    jnz  resume
    mov  [rsp+20h],rdx
    mov  [rsp+28h],r8
    mov  [rsp+30h],r9
    mov  [rsp+38h],r10
    mov  rcx,ids
    mov  r8d,needle
    mov  edx,esi
    mov  r9,rbp
    call observer
    mov  r10,[rsp+38h]
    mov  r9,[rsp+30h]
    mov  r8,[rsp+28h]
    mov  rdx,[rsp+20h]
    xor  eax,eax
resume:
    add  rsp,40h
    jmp  QWORD PTR [originalPtr]
entryName ENDP
ENDM
SCAN_OBSERVER ModifierScanFirst0,rdx,r9d,ModifierScanObserve0,ModifierScanTop0
SCAN_OBSERVER ModifierScanFirst1,r8,edx,ModifierScanObserve1,ModifierScanTop1

; Verification only: int(const int* ids, int n>0, int id). Same incoming
; registers as the two engine loops. The shadow uses private continuations;
; neither variant can call the game's mapping helper or write its output.
SCAN_SHADOW MACRO entryName,side,fast
    LOCAL top,hit,miss,body,hitAddr,missAddr,setting
entryName PROC FRAME
    push rsi
    .pushreg rsi
    .endprolog
    mov  esi,edx
    IF side EQ 0
        mov  r9d,r8d
        mov  rdx,rcx
    ELSE
        mov  edx,r8d
        mov  r8,rcx
    ENDIF
    xor  eax,eax
top:
    movsxd rcx,eax
    IF side EQ 0
        cmp DWORD PTR [rdx+rcx*4],r9d
    ELSE
        cmp DWORD PTR [r8+rcx*4],edx
    ENDIF
    je   SHORT hit
    IF fast
        jmp  body
    ELSE
        inc  eax
        cmp  eax,esi
        jl   SHORT top
    ENDIF
miss:
    mov  eax,-1
    pop  rsi
    ret
hit:
    mov  eax,ecx
    pop  rsi
    ret
    IF fast
        ALIGN 8
hitAddr  DQ OFFSET hit
missAddr DQ OFFSET miss
setting  DD 1
        ALIGN 16
body:
        IF side EQ 0
            SCAN_TAIL rdx,r9d,setting,missAddr,hitAddr,missAddr
        ELSE
            SCAN_TAIL r8,edx,setting,missAddr,hitAddr,missAddr
        ENDIF
    ENDIF
entryName ENDP
ENDM
SCAN_SHADOW ModifierScanScalar0,0,0
SCAN_SHADOW ModifierScanScalar1,1,0
SCAN_SHADOW ModifierScanCandidate0,0,1
SCAN_SHADOW ModifierScanCandidate1,1,1
END
