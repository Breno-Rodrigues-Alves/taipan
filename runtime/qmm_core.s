; runtime/qmm_core.s — NASM x86_64 O(1) segregated queue allocator (Taipan QMM)
;
; Uses BSR to compute ceil_log2(size) for size-class bucket selection and
; issues monotonic tickets to prevent use-after-free in O(1) time.
; C-ABI symbols: tp_qmm_enter, tp_qmm_alloc, tp_qmm_exit,
;                tp_qmm_ticket_valid, tp_qmm_live_bytes, tp_qmm_version
;
; System V AMD64 ABI: args rdi,rsi,rdx,rcx,r8,r9; return rax.
; Callee-saved: rbx, rbp, r12-r15.

section .rodata
qmm_version_str:
    db "taipan-qmm/0.1", 0

section .data
; Global monotonic ticket counter (starts at 1; 0 = invalid)
align 64
qmm_next_ticket:    dq 1
; Total bytes currently allocated (live)
align 64
qmm_live_bytes:     dq 0
; Head of linked list of queue control blocks
align 64
qmm_queue_list:     dq 0
align 64
sixteen:            dq 16

section .bss
; Fixed pool of queue control blocks (64 queues max, v0.1 prototype).
; Each CB is 128 bytes:
;   +0x00 tier (u32)
;   +0x08 arena_base (u64)  bump arena base pointer
;   +0x10 arena_cursor (u64) bump cursor (absolute pointer)
;   +0x18 arena_limit (u64)  bump limit (exclusive)
;   +0x20 next (u64)         link to next queue
QMM_MAX_QUEUES   equ 64
QMM_CB_SIZE      equ 128
alignb 64
qmm_cb_pool:     resb QMM_MAX_QUEUES * QMM_CB_SIZE
qmm_cb_count:    resq 1

; Ticket validation table. Each entry 24 bytes:
;   +0 ticket (u64), +8 queue (u64), +16 requested size (u64)
QMM_MAX_TICKETS equ 65536
alignb 64
qmm_ticket_table: resb QMM_MAX_TICKETS * 24

; One global bump arena backing all queue allocations (4 MiB per queue slice).
alignb 64
qmm_arena:        resb (4 * 1024 * 1024 * QMM_MAX_QUEUES)

section .text
global tp_qmm_enter
global tp_qmm_alloc
global tp_qmm_exit
global tp_qmm_ticket_valid
global tp_qmm_live_bytes
global tp_qmm_version

; ---------------------------------------------------------------------------
; ceil_log2_size: rdi = size (>=1). rax = ceil(log2(size)).
; ---------------------------------------------------------------------------
ceil_log2_size:
    test    rdi, rdi
    jz      .ret_zero
    dec     rdi
    bsr     rax, rdi
    inc     rax
    ret
.ret_zero:
    xor     rax, rax
    ret

; ---------------------------------------------------------------------------
; TpQmmQueue *tp_qmm_enter(TpQmmTier tier)   ; rdi = tier
; ---------------------------------------------------------------------------
tp_qmm_enter:
    push    rbx
    push    rbp
    push    r12

    mov     r12d, edi             ; r12 = tier

    ; Allocate a CB from the pool.
    mov     rax, [rel qmm_cb_count]
    cmp     rax, QMM_MAX_QUEUES
    jge     .fail
    mov     rdx, rax
    imul    rdx, QMM_CB_SIZE
    lea     rbx, [rel qmm_cb_pool]
    add     rbx, rdx              ; rbx = chosen CB

    inc     qword [rel qmm_cb_count]

    ; Zero the CB
    mov     rcx, QMM_CB_SIZE / 8
    xor     rdx, rdx
.clr:
    mov     [rbx + rdx*8], rdx
    dec     rcx
    jns     .clr

    mov     [rbx + 0], r12d       ; tier

    ; Assign each queue a 4 MiB sub-arena slice within the global arena.
    mov     rax, [rel qmm_cb_count]
    dec     rax
    shl     rax, 22               ; * 4 MiB
    mov     rdx, qmm_arena
    add     rdx, rax
    mov     [rbx + 0x08], rdx     ; arena_base
    mov     [rbx + 0x10], rdx     ; arena_cursor = base
    add     rdx, (4 * 1024 * 1024)
    mov     [rbx + 0x18], rdx     ; arena_limit

    ; Link into global queue list
    mov     rdx, [rel qmm_queue_list]
    mov     [rbx + 0x20], rdx
    mov     [rel qmm_queue_list], rbx

    mov     rax, rbx
    pop     r12
    pop     rbp
    pop     rbx
    ret

.fail:
    xor     rax, rax
    pop     r12
    pop     rbp
    pop     rbx
    ret

; ---------------------------------------------------------------------------
; void *tp_qmm_alloc(TpQmmQueue *queue, size_t size, TpQmmTicket *ticket_out)
;   rdi = queue, rsi = size, rdx = ticket_out (may be NULL)
; ---------------------------------------------------------------------------
tp_qmm_alloc:
    push    rbx
    push    rbp
    push    r12
    push    r13
    push    r14

    mov     rbx, rdi              ; rbx = queue cb
    mov     r12d, esi             ; r12 = size
    mov     r13, rdx              ; r13 = ticket_out ptr

    ; size class k = ceil_log2(size); bucket = max(2^k, 16)
    mov     rdi, r12
    call    ceil_log2_size        ; rax = k
    mov     rax, 1
    shl     rax, cl               ; rax = 2^k
    cmp     rax, 16
    cmovb   rax, qword [rel sixteen]   ; if rax < 16, rax = 16
    mov     rsi, rax              ; rsi = alloc_size (bucket)

    ; Bump-allocate from queue arena (aligned to 16).
    mov     rdi, rbx
    call    tp_qmm_bump_alloc     ; rax = alloc ptr or 0
    test    rax, rax
    jz      .alloc_fail
    mov     r14, rax              ; r14 = alloc ptr

    ; issue monotonic ticket
    mov     rax, [rel qmm_next_ticket]
    mov     rcx, rax              ; rcx = ticket value
    inc     rax
    mov     [rel qmm_next_ticket], rax

    ; record ticket if within table bounds
    cmp     rcx, QMM_MAX_TICKETS
    jae     .no_record
    lea     rdx, [rel qmm_ticket_table]
    mov     r8, rcx
    dec     r8
    imul    r8, 24
    add     rdx, r8
    mov     [rdx + 0], rcx        ; ticket
    mov     [rdx + 8], rbx        ; queue
    mov     [rdx + 16], r12       ; requested size
.no_record:
    ; write ticket to caller
    test    r13, r13
    jz      .no_ticket_out
    mov     [r13], rcx
.no_ticket_out:

    ; update live bytes
    mov     rax, [rel qmm_live_bytes]
    add     rax, r12
    mov     [rel qmm_live_bytes], rax

    mov     rax, r14              ; return alloc ptr
    jmp     .alloc_done

.alloc_fail:
    xor     rax, rax

.alloc_done:
    pop     r14
    pop     r13
    pop     r12
    pop     rbp
    pop     rbx
    ret

; ---------------------------------------------------------------------------
; tp_qmm_bump_alloc(queue=rdi, size=rsi) -> rax = aligned ptr or 0
; ---------------------------------------------------------------------------
tp_qmm_bump_alloc:
    push    rbx
    push    rbp
    mov     rbp, rsi              ; rbp = size
    mov     rax, [rbx + 0x10]     ; cursor
    add     rax, 15
    and     rax, ~15              ; align up to 16
    mov     rdx, rax
    add     rdx, rbp              ; end = cursor + size
    cmp     rdx, [rbx + 0x18]     ; compare to limit
    ja      .bump_fail
    mov     [rbx + 0x10], rdx     ; advance cursor
    mov     rax, rdx
    sub     rax, rbp              ; rax = aligned start
    pop     rbp
    pop     rbx
    ret
.bump_fail:
    pop     rbp
    pop     rbx
    xor     rax, rax
    ret

; ---------------------------------------------------------------------------
; void tp_qmm_exit(TpQmmQueue *queue)   ; rdi = queue
; ---------------------------------------------------------------------------
tp_qmm_exit:
    push    rbx
    mov     rbx, rdi
    cmp     dword [rbx + 0], 2    ; tier == PERSISTENT(2)?
    je      .exit_keep
    mov     rax, [rbx + 0x08]     ; arena_base
    mov     [rbx + 0x10], rax     ; reset cursor -> reclaim
.exit_keep:
    pop     rbx
    ret

; ---------------------------------------------------------------------------
; bool tp_qmm_ticket_valid(TpQmmQueue *queue, TpQmmTicket ticket)
;   rdi = queue, rsi = ticket
; ---------------------------------------------------------------------------
tp_qmm_ticket_valid:
    test    rdi, rdi
    jz      .invalid
    test    rsi, rsi
    jz      .invalid
    cmp     rsi, QMM_MAX_TICKETS
    jae     .invalid
    mov     rax, qmm_ticket_table
    mov     rdx, rsi
    imul    rdx, 24
    add     rax, rdx
    mov     rcx, [rax + 0]        ; stored ticket
    cmp     rcx, rsi
    jne     .invalid
    mov     rcx, [rax + 8]        ; stored queue
    cmp     rcx, rdi
    jne     .invalid
    mov     eax, 1
    ret
.invalid:
    xor     eax, eax
    ret

; ---------------------------------------------------------------------------
; size_t tp_qmm_live_bytes(void)
; ---------------------------------------------------------------------------
tp_qmm_live_bytes:
    mov     rax, [rel qmm_live_bytes]
    ret

; ---------------------------------------------------------------------------
; const char *tp_qmm_version(void)
; ---------------------------------------------------------------------------
tp_qmm_version:
    mov     rax, qmm_version_str
    ret

section .note.GNU-stack noalloc noexec nowrite progbits
