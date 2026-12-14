/* Windows x64 stack probe. Touch every guard page before the caller
 * allocates a large frame. Only the scratch registers R10/R11 change. */
.text
.globl ___chkstk_ms
___chkstk_ms:
    lea 8(%rsp), %r10
    mov %r10, %r11
    sub %rax, %r11
1:  sub $4096, %r10
    cmp %r11, %r10
    jbe 2f
    testb $0, (%r10)
    jmp 1b
2:  testb $0, (%r11)
    ret
