; Windows x64 MASM equivalent of third_party/melonds/src/ARMJIT_x64/ARMJIT_Linkage.S
; ARM_CPSR_offset = 0x64 (verified by static_assert in ARMJIT.cpp)

PUBLIC ARM_Dispatch
PUBLIC ARM_Ret

.code

ALIGN 16
ARM_Dispatch PROC
    push rdi
    push rsi
    push rbx
    push r12
    push r13
    push r14
    push r15
    push rbp

    sub rsp, 28h
    mov rbp, rcx
    mov r15d, DWORD PTR [rbp + 64h]

    jmp rdx
ARM_Dispatch ENDP

ALIGN 16
ARM_Ret PROC
    mov DWORD PTR [rbp + 64h], r15d

    add rsp, 28h

    pop rbp
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    pop rsi
    pop rdi

    ret
ARM_Ret ENDP

END
