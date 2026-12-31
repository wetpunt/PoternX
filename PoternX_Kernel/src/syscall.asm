; Minimal SYSCALL bridge for the embedded ELF programs.
;
; SYSCALL enters kernel code through MSR_LSTAR.  Both initial user entry and
; syscall return use IRETQ, which avoids SYSRET's selector restrictions and
; lets us use the existing GDT user descriptors directly.
;
; The kernel is cooperative: a blocking syscall saves the user register image
; in its process table slot and resumes another process with user_resume().
; When the original process is scheduled again it restarts the syscall
; instruction (a 2-byte 0F 05) with its saved register image, so the syscall
; simply re-checks its condition.  The final SYS_EXIT of the root process
; returns to the caller of user_enter() through kernel_return().

BITS 64

GDT_USER_CODE_SEL equ 0x2B       ; GDT_USER_CODE (0x28) | RPL3
GDT_USER_DATA_SEL equ 0x33       ; GDT_USER_DATA (0x30) | RPL3

section .text
global user_enter
global syscall_entry
global user_resume
global kernel_return
global g_user_rsp
global g_user_rip
extern syscall_dispatch

; rdi = ELF entry point, rsi = initial user RSP
user_enter:
    mov [g_return_rsp], rsp
    mov [g_return_rbp], rbp
    mov [g_return_rbx], rbx
    mov [g_return_r12], r12
    mov [g_return_r13], r13
    mov [g_return_r14], r14
    mov [g_return_r15], r15

    ; IRETQ frame: RIP, CS, RFLAGS, RSP, SS
    push qword GDT_USER_DATA_SEL
    push rsi
    push qword 0x202             ; user RFLAGS: IF set
    push qword GDT_USER_CODE_SEL
    push rdi

    ; A fresh image starts with a clean register file.
    xor eax, eax
    xor ebx, ebx
    xor ecx, ecx
    xor edx, edx
    xor esi, esi
    xor edi, edi
    xor ebp, ebp
    xor r8d, r8d
    xor r9d, r9d
    xor r10d, r10d
    xor r11d, r11d
    xor r12d, r12d
    xor r13d, r13d
    xor r14d, r14d
    xor r15d, r15d
    iretq

syscall_entry:
    mov [g_user_rsp], rsp
    mov [g_user_rip], rcx
    mov rsp, syscall_stack_top
    cld

    push rax                     ; 0   syscall number
    push rbx                     ; 8
    push rcx                     ; 16  original RCX (return RIP)
    push rdx                     ; 24
    push rsi                     ; 32
    push rdi                     ; 40
    push rbp                     ; 48
    push r8                      ; 56
    push r9                      ; 64
    push r10                     ; 72
    push r11                     ; 80  user RFLAGS
    push r12                     ; 88
    push r13                     ; 96
    push r14                     ; 104
    push r15                     ; 112

    mov rdi, rsp
    sub rsp, 8                   ; keep 16-byte alignment for the C call
    call syscall_dispatch
    add rsp, 8

    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rbp
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rbx
    ; RAX is the syscall return value written by syscall_dispatch().

    push qword GDT_USER_DATA_SEL
    push qword [g_user_rsp]
    push r11                     ; user RFLAGS
    push qword GDT_USER_CODE_SEL
    push qword [g_user_rip]
    iretq

; ---------------------------------------------------------------
; Resume ring 3 with a full register image.
;   rdi = syscall_frame_t *, rsi = user RSP, rdx = user RIP,
;   rcx = user RFLAGS
; ---------------------------------------------------------------
user_resume:
    push qword GDT_USER_DATA_SEL   ; SS
    push rsi                       ; user RSP
    push rcx                       ; user RFLAGS
    push qword GDT_USER_CODE_SEL   ; CS
    push rdx                       ; user RIP

    mov rax, rdi                   ; scratch: frame pointer
    mov r15, [rax + 0]
    mov r14, [rax + 8]
    mov r13, [rax + 16]
    mov r12, [rax + 24]
    mov r11, [rax + 32]
    mov r10, [rax + 40]
    mov r9,  [rax + 48]
    mov r8,  [rax + 56]
    mov rbp, [rax + 64]
    mov rdi, [rax + 72]
    mov rsi, [rax + 80]
    mov rdx, [rax + 88]
    mov rcx, [rax + 96]
    mov rbx, [rax + 104]
    mov rax, [rax + 112]           ; last: the saved return value
    iretq

; ---------------------------------------------------------------
; Return from the userland session to the kernel caller of user_enter().
; ---------------------------------------------------------------
kernel_return:
    mov rsp, [g_return_rsp]
    mov rbp, [g_return_rbp]
    mov rbx, [g_return_rbx]
    mov r12, [g_return_r12]
    mov r13, [g_return_r13]
    mov r14, [g_return_r14]
    mov r15, [g_return_r15]
    ret

section .bss
alignb 8
g_user_rsp:     resq 1
g_user_rip:     resq 1
g_return_rsp:   resq 1
g_return_rbp:   resq 1
g_return_rbx:   resq 1
g_return_r12:   resq 1
g_return_r13:   resq 1
g_return_r14:   resq 1
g_return_r15:   resq 1

alignb 16
syscall_stack_bottom:
    resb 16384
syscall_stack_top:

section .note.GNU-stack noalloc noexec nowrite progbits
