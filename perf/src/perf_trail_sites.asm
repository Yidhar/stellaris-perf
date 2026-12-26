; Windows x64. Entered by a jump inside the trail update, where a changed strip is about to be written to its buffer.
; RSI is the trail; RAX, RCX, RDX, R8-R11 and the flags are dead. No calls or stack accesses.
EXTERN TrailSite:QWORD
tNative  EQU 0      ; the engine's code (trampoline)
tSkipTo  EQU 8      ; behind the upload
tSkip    EQU 16
tChanges EQU 20
.code
TrailUploadSite PROC
    inc  DWORD PTR [TrailSite+tChanges]
    cmp  DWORD PTR [TrailSite+tSkip],0
    jne  skip
    jmp  QWORD PTR [TrailSite+tNative]
skip:
    jmp  QWORD PTR [TrailSite+tSkipTo]
TrailUploadSite ENDP
END
