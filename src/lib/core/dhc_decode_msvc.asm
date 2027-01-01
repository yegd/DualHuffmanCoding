; SPDX-License-Identifier: MIT
; Windows x64, BMI2. The C caller checks the CPU and bounds each batch.
; RBP holds the table. RCX and RDX are the only per-step temporaries.
; Four states, four outputs and four marked windows occupy the other GPRs.
; The C header checks each layout constant at compile time.
OPTION CASEMAP:NONE

CTX_BYTES   EQU 72
CTX_WORD    EQU 0
CTX_USED    EQU 8
CTX_INPUT   EQU 16
CTX_OUTPUT  EQU 40
CTX_STATE   EQU 64
FRAME_BYTES EQU 40
ROUNDS_SLOT EQU 32
; The first home slot is above 8 saved registers and the return address.
CTX_SLOT    EQU (FRAME_BYTES + 8*8 + 8)

DHC_INIT MACRO lane, sd, dest, win
    mov   sd, [rdx + CTX_BYTES*lane + CTX_STATE]
    mov   dest, [rdx + CTX_BYTES*lane + CTX_OUTPUT]
    mov   win, [rdx + CTX_BYTES*lane + CTX_INPUT]
    mov   [rsp + 8*lane], win
    mov   win, [rdx + CTX_BYTES*lane + CTX_WORD]
    mov   ecx, [rdx + CTX_BYTES*lane + CTX_USED]
    or    win, 1
    shl   win, cl
ENDM

; ECX = (outLen << 8) | n. Variable 64-bit shifts use the low six bits.
; The extracted value is (oldWindow >> 1) >> (63 - n), including n == 0.
; XOR changes only the six count bits, leaving the output length intact.
DHC_STEP MACRO sq, sd, dest, win
    movzx ecx, WORD PTR [rbp + sq*8 + 6]
    mov   edx, [rbp + sq*8]
    movzx sd, WORD PTR [rbp + sq*8 + 4]
    mov   [dest], edx
    mov   rdx, win
    shr   rdx, 1
    shlx  win, win, rcx
    xor   ecx, 63
    shrx  rdx, rdx, rcx
    add   sd, edx
    shr   ecx, 8
    add   dest, rcx
ENDM

; The low marker cannot be consumed. Its position is the count since
; the previous byte boundary. Keep only the residual 0..7 bits.
DHC_REFILL MACRO lane, win, wd
    bsf   rcx, win
    mov   rdx, [rsp + 8*lane]
    mov   wd, ecx
    shr   wd, 3
    and   ecx, 7
    sub   rdx, win
    mov   [rsp + 8*lane], rdx
    mov   win, [rdx]
    or    win, 1
    shl   win, cl
ENDM

; Always restore the unmarked input word, including its real bit zero.
DHC_SAVE MACRO lane, sd, dest, win
    mov   [rdx + CTX_BYTES*lane + CTX_STATE], sd
    mov   [rdx + CTX_BYTES*lane + CTX_OUTPUT], dest
    bsf   rcx, win
    mov   [rdx + CTX_BYTES*lane + CTX_USED], ecx
    mov   rcx, [rsp + 8*lane]
    mov   [rdx + CTX_BYTES*lane + CTX_INPUT], rcx
    mov   rcx, [rcx]
    mov   [rdx + CTX_BYTES*lane + CTX_WORD], rcx
ENDM

.code
; RCX = dc, RDX = cells, R8 = positive round count.
dhc_decode_batch_msvc PROC FRAME
    push rbx
    .pushreg rbx
    push rdi
    .pushreg rdi
    push rsi
    .pushreg rsi
    push rbp
    .pushreg rbp
    push r12
    .pushreg r12
    push r13
    .pushreg r13
    push r14
    .pushreg r14
    push r15
    .pushreg r15
    sub  rsp, FRAME_BYTES
    .allocstack FRAME_BYTES
    .endprolog

    mov  [rsp + CTX_SLOT], rcx
    mov  [rsp + ROUNDS_SLOT], r8
    mov  rbp, rdx
    mov  rdx, rcx
    DHC_INIT 0, eax, r8,  r12
    DHC_INIT 1, ebx, r9,  r13
    DHC_INIT 2, esi, r10, r14
    DHC_INIT 3, edi, r11, r15

    ALIGN 16
next_round:
    DHC_STEP rax, eax, r8,  r12
    DHC_STEP rbx, ebx, r9,  r13
    DHC_STEP rsi, esi, r10, r14
    DHC_STEP rdi, edi, r11, r15
    DHC_STEP rax, eax, r8,  r12
    DHC_REFILL 0, r12, r12d

    DHC_STEP rbx, ebx, r9,  r13
    DHC_STEP rsi, esi, r10, r14
    DHC_STEP rdi, edi, r11, r15
    DHC_STEP rax, eax, r8,  r12
    DHC_STEP rbx, ebx, r9,  r13
    DHC_REFILL 1, r13, r13d

    DHC_STEP rsi, esi, r10, r14
    DHC_STEP rdi, edi, r11, r15
    DHC_STEP rax, eax, r8,  r12
    DHC_STEP rbx, ebx, r9,  r13
    DHC_STEP rsi, esi, r10, r14
    DHC_REFILL 2, r14, r14d

    DHC_STEP rdi, edi, r11, r15
    DHC_STEP rax, eax, r8,  r12
    DHC_STEP rbx, ebx, r9,  r13
    DHC_STEP rsi, esi, r10, r14
    DHC_STEP rdi, edi, r11, r15
    DHC_REFILL 3, r15, r15d
    dec  QWORD PTR [rsp + ROUNDS_SLOT]
    jnz  next_round

    mov  rdx, [rsp + CTX_SLOT]
    DHC_SAVE 0, eax, r8,  r12
    DHC_SAVE 1, ebx, r9,  r13
    DHC_SAVE 2, esi, r10, r14
    DHC_SAVE 3, edi, r11, r15
    add  rsp, FRAME_BYTES
    pop  r15
    pop  r14
    pop  r13
    pop  r12
    pop  rbp
    pop  rsi
    pop  rdi
    pop  rbx
    ret
dhc_decode_batch_msvc ENDP
END
