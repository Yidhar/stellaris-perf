; Windows x64. Jump targets inside the engine's particle code (perf_particles.cpp installs them and
; checks the whole functions around them first). Each is entered by a jump with RSP as the engine keeps it
; between its own calls: aligned to 16, with the 32 bytes of home space at [RSP] free. So a stub may CALL C++
; without moving RSP. Volatile registers and flags are dead at all of them, except XMM0 at the gate, which
; there is always a copy of XMM6. Offsets come from the SDK through the variables of perf_particles.cpp.
OPTION CASEMAP:NONE
EXTERN ParticleGateState:BYTE
EXTERN ParticleHintState:BYTE
EXTERN ParticleScaleState:BYTE
EXTERN ParticleGateDecide:PROC
EXTERN ParticleLearnLayer:PROC
EXTERN ParticleScaleBegin:PROC
EXTERN ParticleScaleCheck:PROC

; struct GateState (perf_particles.cpp)
gOwner    EQU 0     ; TEB of the thread inside a batched pass, 0 = none
gScale    EQU 8     ; frame offset of the batch's two scales
gGate     EQU 16    ; trampoline: the displaced comparison
gDraw     EQU 24    ; trampoline: the displaced count load
gDef      EQU 32    ; flush frame offset of the type definition
gAlways   EQU 40    ; verify: every emitter goes to C++
gReal     EQU 44    ; the emitter's own scales (two floats)
; struct ScaleState: per site trampoline / where the pair ends, then the offset of the parent emitter
sOrig0    EQU 0
sEnd0     EQU 8
sNext0    EQU 16
sOrig1    EQU 24
sEnd1     EQU 32
sNext1    EQU 40
sParent   EQU 48
sVerify   EQU 56
; struct HintState: how many bytes ahead in the emitter array each step looks, then offsets
hOrig     EQU 0
hEmitter  EQU 8
hInstance EQU 16
hStates   EQU 24
hData     EQU 32
hLines    EQU 40    ; at most this many bytes of one sub-system's instances
oFlags    EQU 48
oInstance EQU 56
oMatrix   EQU 64
oStates   EQU 72
oCount    EQU 80
oSize     EQU 88    ; of one state
oN        EQU 96
oData     EQU 104
oStride   EQU 112

.code
; Before `ucomiss xmm0,[rbp+scale]; mov byte [rbp+flush],0`.
; RSI type, RBP frame, R14 records, XMM6/XMM7 scales. Equal bits, or further apart than 4 steps, or the
; first emitter of a batch: the engine's comparison decides. Integer distance: same sign or it is not small.
ParticleGate PROC
    mov  rax,gs:[30h]
    cmp  rax,QWORD PTR [ParticleGateState+gOwner]
    jne  original
    mov  r9,QWORD PTR [ParticleGateState+gScale]
    movd eax,xmm6
    movd edx,xmm7
    cmp  DWORD PTR [ParticleGateState+gAlways],0
    jne  ask
    mov  ecx,eax
    sub  ecx,DWORD PTR [rbp+r9]
    mov  r8d,edx
    sub  r8d,DWORD PTR [rbp+r9+4]
    mov  r10d,ecx
    or   r10d,r8d
    jz   original
    add  ecx,4
    cmp  ecx,8
    ja   original
    add  r8d,4
    cmp  r8d,8
    ja   original
ask:
    mov  DWORD PTR [ParticleGateState+gReal],eax
    mov  DWORD PTR [ParticleGateState+gReal+4],edx
    mov  rcx,rsi
    mov  rdx,rbp
    mov  r8,r14
    call ParticleGateDecide
    movaps xmm0,xmm6
    test eax,eax
    jz   original
    mov  r9,QWORD PTR [ParticleGateState+gScale]
    movss xmm6,DWORD PTR [rbp+r9]
    movss xmm7,DWORD PTR [rbp+r9+4]
    movaps xmm0,xmm6
original:
    jmp  QWORD PTR [ParticleGateState+gGate]
ParticleGate ENDP

; Before `mov r8d,[r14+rbp+n]; xor edx,edx; mov rcx,rdi; call [draw]`: everything of this layer is bound.
; RDI DX11 renderer, R13D layer, R14+RBP staging entry.
ParticleLayerDraw PROC
    mov  rax,gs:[30h]
    cmp  rax,QWORD PTR [ParticleGateState+gOwner]
    jne  original
    mov  rax,QWORD PTR [ParticleGateState+gDef]
    mov  rcx,QWORD PTR [rsp+rax]
    mov  rdx,rdi
    mov  r8d,r13d
    lea  r9,[r14+rbp]
    call ParticleLearnLayer
original:
    jmp  QWORD PTR [ParticleGateState+gDraw]
ParticleLayerDraw ENDP

; An attachment's emitter gets its scale computed from its old matrix here and, on every path, again from the
; new one before anything reads it. The only reader in between works on the parent emitter, so the first
; computation stays when an emitter were its own parent.
FIRST MACRO name, orig, fin
name PROC
    mov  rbx,[r12]
    mov  rax,QWORD PTR [ParticleScaleState+sParent]
    cmp  rbx,[r12+rax]
    je   original
    cmp  DWORD PTR [ParticleScaleState+sVerify],0
    jne  check
    jmp  QWORD PTR [ParticleScaleState+fin]
check:
    mov  rcx,r12
    mov  rdx,rdi
    call ParticleScaleBegin
    jmp  QWORD PTR [ParticleScaleState+fin]
original:
    jmp  QWORD PTR [ParticleScaleState+orig]
name ENDP
ENDM
FIRST ParticleScaleFirst0, sOrig0, sEnd0
FIRST ParticleScaleFirst1, sOrig1, sEnd1

SECOND MACRO name, next
name PROC
    mov  rcx,r12
    mov  rdx,rdi
    call ParticleScaleCheck
    jmp  QWORD PTR [ParticleScaleState+next]
name ENDP
ENDM
SECOND ParticleScaleSecond0, sNext0
SECOND ParticleScaleSecond1, sNext1

; Before `mov rbx,[rdi]; test byte [rbx+flags],1`: RDI the emitter slot, R12 the end of the bucket.
; Follows only pointers this same loop is about to follow for the same emitters, under the same conditions,
; and reads nothing but them: an emitter, then its instance, then matrix and sub-system states, then the
; particles that will be copied.
AHEAD MACRO step, skip          ;; rdx = the instance of the emitter `step` ahead, or on to `skip`
    mov  rdx,QWORD PTR [ParticleHintState+step]
    add  rdx,rdi
    cmp  rdx,r12
    jae  skip
    mov  rdx,[rdx]
    test BYTE PTR [rdx+rax],1
    jz   skip
    mov  rdx,[rdx+rcx]
    test rdx,rdx
    jz   skip
ENDM
ParticleEmitterHint PROC
    mov  rax,QWORD PTR [ParticleHintState+oFlags]
    mov  rcx,QWORD PTR [ParticleHintState+oInstance]
    mov  rdx,QWORD PTR [ParticleHintState+hEmitter]
    add  rdx,rdi
    cmp  rdx,r12
    jae  hint1
    mov  rdx,[rdx]
    prefetcht0 [rdx+rax]
hint1:
    AHEAD hInstance,hint2
    mov  r8,QWORD PTR [ParticleHintState+oMatrix]
    prefetcht0 [rdx]
    prefetcht0 [rdx+r8]
hint2:
    AHEAD hStates,hint3
    mov  r8,QWORD PTR [ParticleHintState+oMatrix]
    mov  r8,[rdx+r8]
    prefetcht0 [r8]
    prefetcht0 [r8+3Fh]
    mov  r8,QWORD PTR [ParticleHintState+oCount]
    movsxd r8,DWORD PTR [rdx+r8]
    cmp  r8,8
    ja   hint3
    imul r8,QWORD PTR [ParticleHintState+oSize]
    mov  r9,QWORD PTR [ParticleHintState+oStates]
    mov  r9,[rdx+r9]
    add  r8,r9
nextState:
    cmp  r9,r8
    jae  hint3
    prefetcht0 [r9]
    add  r9,40h
    jmp  nextState
hint3:
    AHEAD hData,original
    mov  r8,QWORD PTR [ParticleHintState+oCount]
    movsxd r8,DWORD PTR [rdx+r8]
    cmp  r8,8
    ja   original
    mov  r9,QWORD PTR [ParticleHintState+oStates]
    mov  r9,[rdx+r9]
    test r8d,r8d
    jz   original
nextData:
    mov  rax,QWORD PTR [ParticleHintState+oN]
    mov  r10d,DWORD PTR [r9+rax]
    imul r10,QWORD PTR [ParticleHintState+oStride]
    mov  rax,QWORD PTR [ParticleHintState+oData]
    mov  rax,[r9+rax]
    mov  rcx,QWORD PTR [ParticleHintState+hLines]
    cmp  r10,rcx
    cmova r10,rcx
    add  r10,rax
nextLine:
    cmp  rax,r10
    jae  stateDone
    prefetcht0 [rax]
    add  rax,40h
    jmp  nextLine
stateDone:
    add  r9,QWORD PTR [ParticleHintState+oSize]
    dec  r8d
    jnz  nextData
original:
    jmp  QWORD PTR [ParticleHintState+hOrig]
ParticleEmitterHint ENDP

END
