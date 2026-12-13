/*
 * pixel_avx2.S
 *
 * Hand-scheduled x86-64 SSE2 and AVX2 pixel and row-hash kernels.
 * Supports both Windows x64 ABI and System V AMD64 ABI.
 */

.intel_syntax noprefix

#if defined(__APPLE__)
#define SYM(name) _##name
#else
#define SYM(name) name
#endif

#if defined(_WIN32) || defined(__MINGW32__) || defined(__CYGWIN__)
#define WIN64_ABI 1
#else
#define WIN64_ABI 0
#endif

.text
.p2align 4

/*
 * Darken a BGRA row to 56% brightness (factor 144 / 256) using SSE2 (4px/step).
 */
.globl SYM(snip_sse2_dim_row)
SYM(snip_sse2_dim_row):
#if WIN64_ABI
    push    rdi
    push    rsi
    mov     rdi, rcx
    mov     rsi, rdx
    mov     rcx, r8
#else
    mov     rcx, rdx
#endif
    test    rcx, rcx
    jz      .Lsse2_dim_done

    movdqa  xmm4, xmmword ptr [rip + .Lk_dim144_32]
    movdqa  xmm5, xmmword ptr [rip + .Lk_alpha_32]
    pxor    xmm3, xmm3

    cmp     rcx, 4
    jb      .Lsse2_dim_tail

.Lsse2_dim_loop4:
    movdqu  xmm0, xmmword ptr [rsi]
    movdqa  xmm1, xmm0
    punpcklbw xmm0, xmm3
    punpckhbw xmm1, xmm3
    pmulhuw xmm0, xmm4
    pmulhuw xmm1, xmm4
    packuswb xmm0, xmm1
    por     xmm0, xmm5
    movdqu  xmmword ptr [rdi], xmm0
    add     rsi, 16
    add     rdi, 16
    sub     rcx, 4
    cmp     rcx, 4
    jae     .Lsse2_dim_loop4

.Lsse2_dim_tail:
    test    rcx, rcx
    jz      .Lsse2_dim_done
.Lsse2_dim_scalar:
    mov     eax, dword ptr [rsi]
    mov     r8d, eax
    and     r8d, 0xFF
    imul    r8d, r8d, 144
    shr     r8d, 8

    mov     r9d, eax
    shr     r9d, 8
    and     r9d, 0xFF
    imul    r9d, r9d, 144
    and     r9d, 0xFF00

    mov     r10d, eax
    shr     r10d, 16
    and     r10d, 0xFF
    imul    r10d, r10d, 144
    shr     r10d, 8
    shl     r10d, 16

    or      r8d, r9d
    or      r8d, r10d
    or      r8d, 0xFF000000
    mov     dword ptr [rdi], r8d
    add     rsi, 4
    add     rdi, 4
    dec     rcx
    jnz     .Lsse2_dim_scalar

.Lsse2_dim_done:
#if WIN64_ABI
    pop     rsi
    pop     rdi
#endif
    ret

/*
 * Darken a BGRA row to 56% brightness (factor 144 / 256) using AVX2 (8px/step).
 */
.globl SYM(snip_avx2_dim_row)
SYM(snip_avx2_dim_row):
#if WIN64_ABI
    push    rdi
    push    rsi
    mov     rdi, rcx
    mov     rsi, rdx
    mov     rcx, r8
#else
    mov     rcx, rdx
#endif
    test    rcx, rcx
    jz      .Lsse2_dim_done

    vmovdqa ymm4, ymmword ptr [rip + .Lk_dim144_32]
    vmovdqa ymm5, ymmword ptr [rip + .Lk_alpha_32]
    vpxor   ymm3, ymm3, ymm3

    cmp     rcx, 8
    jb      .Lavx2_dim_tail

.Lavx2_dim_loop8:
    vmovdqu ymm0, ymmword ptr [rsi]
    vpunpcklbw ymm1, ymm0, ymm3
    vpunpckhbw ymm2, ymm0, ymm3
    vpmulhuw ymm1, ymm1, ymm4
    vpmulhuw ymm2, ymm2, ymm4
    vpackuswb ymm0, ymm1, ymm2
    vpor    ymm0, ymm0, ymm5
    vmovdqu ymmword ptr [rdi], ymm0
    add     rsi, 32
    add     rdi, 32
    sub     rcx, 8
    cmp     rcx, 8
    jae     .Lavx2_dim_loop8

.Lavx2_dim_tail:
    vzeroupper
    /* The two kernels share the same register layout and scalar tail. */
    jmp     .Lsse2_dim_tail

/*
 * Pack 32-bit BGRA pixels into 24-bit BGR using AVX2 vpshufb (8px/step).
 */
.globl SYM(snip_avx2_bgra_to_rgb24)
SYM(snip_avx2_bgra_to_rgb24):
#if WIN64_ABI
    push    rdi
    push    rsi
    mov     rdi, rcx
    mov     rsi, rdx
    mov     rcx, r8
#else
    mov     rcx, rdx
#endif
    cmp     rcx, 8
    jb      .Lavx2_rgb_tail

    vmovdqa ymm2, ymmword ptr [rip + .Lk_bgr24_shuf]

.Lavx2_rgb_loop8:
    vmovdqu ymm0, ymmword ptr [rsi]
    vpshufb ymm0, ymm0, ymm2
    vmovdqu xmmword ptr [rdi], xmm0
    vextracti128 xmm1, ymm0, 1
    vmovq   qword ptr [rdi + 12], xmm1
    vpextrd dword ptr [rdi + 20], xmm1, 2
    add     rsi, 32
    add     rdi, 24
    sub     rcx, 8
    cmp     rcx, 8
    jae     .Lavx2_rgb_loop8

    vzeroupper

.Lavx2_rgb_tail:
    test    rcx, rcx
    jz      .Lavx2_rgb_done
.Lavx2_rgb_scalar:
    mov     eax, dword ptr [rsi]
    mov     byte ptr [rdi], al
    shr     eax, 8
    mov     byte ptr [rdi + 1], al
    shr     eax, 8
    mov     byte ptr [rdi + 2], al
    add     rsi, 4
    add     rdi, 3
    dec     rcx
    jnz     .Lavx2_rgb_scalar

.Lavx2_rgb_done:
#if WIN64_ABI
    pop     rsi
    pop     rdi
#endif
    ret

/*
 * Dual-chain 64-bit strip row hash for scrolling long-screenshot matching.
 */
.globl SYM(snip_x64_row_hash_strip)
SYM(snip_x64_row_hash_strip):
#if WIN64_ABI
    mov     r8, rcx
    mov     rcx, rdx
#else
    mov     r8, rdi
    mov     rcx, rsi
#endif
    movabs  rax, 0x9E3779B97F4A7C15
    movabs  rdx, 0xC2B2AE3D27D4EB4F
    movabs  r9,  0xFF51AFD7ED558CCD
    movabs  r10, 0xC4CEB9FE1A85EC53

    cmp     rcx, 4
    jb      .Lx64_hash_tail

.Lx64_hash_loop4:
    xor     rax, qword ptr [r8]
    xor     rdx, qword ptr [r8 + 8]
    imul    rax, r9
    imul    rdx, r10
    add     r8, 16
    sub     rcx, 4
    cmp     rcx, 4
    jae     .Lx64_hash_loop4

.Lx64_hash_tail:
    test    rcx, rcx
    jz      .Lx64_hash_fin
.Lx64_hash_scalar:
    mov     r11d, dword ptr [r8]
    xor     rax, r11
    imul    rax, r9
    add     r8, 4
    dec     rcx
    jnz     .Lx64_hash_scalar

.Lx64_hash_fin:
    ror     rdx, 32
    xor     rax, rdx
    movabs  r11, 0x9E3779B97F4A7C15
    imul    rax, r11
    shr     rax, 32
    test    eax, eax
    mov     edx, 1
    cmove   eax, edx
    ret

/*
 * Uniform alpha version of the signed dot product below. The caller
 * supplies a positive multiple of eight pixels and handles the tail.
 */
.globl SYM(snip_avx2_blend_solid8)
SYM(snip_avx2_blend_solid8):
#if !WIN64_ABI
    mov     r9d, ecx
    mov     r8d, edx
    mov     rdx, rsi
    mov     rcx, rdi
#endif
    or      r8d, 0xFF000000
    xor     r8d, 0x80808080
    vmovd   xmm0, r8d
    vpbroadcastd ymm0, xmm0
    imul    r9d, r9d, -255
    add     r9d, 0xFF00
    vmovd   xmm1, r9d
    vpbroadcastw ymm1, xmm1
    vpbroadcastb ymm2, byte ptr [rip + .Lk_128]
    vpsllw  ymm3, ymm2, 8

.Lsolid_loop:
    vpxor   ymm4, ymm2, ymmword ptr [rcx]
    vpunpcklbw ymm5, ymm0, ymm4
    vpunpckhbw ymm4, ymm0, ymm4
    vpmaddubsw ymm5, ymm1, ymm5
    vpmaddubsw ymm4, ymm1, ymm4
    vpxor   ymm5, ymm5, ymm3
    vpxor   ymm4, ymm4, ymm3
    vpmulhuw ymm5, ymm5, ymmword ptr [rip + .Lk_257]
    vpmulhuw ymm4, ymm4, ymmword ptr [rip + .Lk_257]
    vpackuswb ymm5, ymm5, ymm4
    vmovdqu ymmword ptr [rcx], ymm5
    add     rcx, 32
    sub     rdx, 8
    jnz     .Lsolid_loop
    vzeroupper
    ret

/*
 * Composite eight BGRA pixels. The unsigned weights a,255-a sum to 255.
 * Centering both color bytes on 128 keeps their dot product in signed
 * 16-bit range [-32640,32385], so vpmaddubsw never saturates. Flipping
 * the sign bit then gives the unbiased sum plus the rounding offset 128.
 * mulhi(x,257) is exactly (x + (x >> 8)) >> 8 for these unsigned words.
 */
.globl SYM(snip_avx2_blend_mask_span)
SYM(snip_avx2_blend_mask_span):
#if WIN64_ABI
    .seh_proc snip_avx2_blend_mask_span
    mov     r11, rcx
    mov     r10d, dword ptr [rsp + 40]
    sub     rsp, 72
    .seh_stackalloc 72
    vmovdqa xmmword ptr [rsp], xmm6
    .seh_savexmm xmm6, 0
    vmovdqa xmmword ptr [rsp + 16], xmm7
    .seh_savexmm xmm7, 16
    vmovdqa xmmword ptr [rsp + 32], xmm8
    .seh_savexmm xmm8, 32
    vmovdqa xmmword ptr [rsp + 48], xmm9
    .seh_savexmm xmm9, 48
    .seh_endprologue
#else
    mov     r11, rdi
    mov     r9d, ecx
    mov     r10d, r8d
    mov     r8, rdx
    mov     rdx, rsi
#endif
    /* r11 = dst, rdx = coverage, r8 = count, r9d = color, r10d = alpha */
    test    r8, r8
    jz      .Lbm_done
    test    r10d, r10d
    jz      .Lbm_done
    vmovd   xmm3, r10d
    vpbroadcastw xmm3, xmm3
    vpbroadcastw ymm7, word ptr [rip + .Lk_257]
    vpbroadcastw ymm8, word ptr [rip + .Lk_128]
    vpsllw  ymm9, ymm8, 8                    /* 0x8000 */
    vpor    ymm5, ymm8, ymm9                 /* 0x8080 */
    or      r9d, 0xFF000000
    vmovd   xmm6, r9d
    vpbroadcastd ymm6, xmm6
    vpxor   ymm6, ymm6, ymm5

    cmp     r8, 8
    jb      .Lbm_one

.Lbm_skip:
    cmp     r8, 32
    jb      .Lbm_group
    vmovdqu ymm0, ymmword ptr [rdx]
    vptest  ymm0, ymm0
    jnz     .Lbm_group
    add     rdx, 32
    add     r11, 128
    sub     r8, 32
    jmp     .Lbm_more

.Lbm_group:
    mov     rax, qword ptr [rdx]
    test    rax, rax
    jz      .Lbm_next
.Lbm_blend:
    /* Compute one effective alpha per pixel before duplicating weights. */
    vmovq   xmm0, rax
    vpmovzxbw xmm0, xmm0
    vpmullw xmm0, xmm0, xmm3
    vpaddw  xmm0, xmm0, xmm8
    vpmulhuw xmm0, xmm0, xmm7
    vpmullw xmm0, xmm0, xmm7
    vpxor   xmm0, xmm0, xmmword ptr [rip + .Lk_inverse]
    vpermq  ymm0, ymm0, 0x50
    vpshufb ymm1, ymm0, ymmword ptr [rip + .Lk_lo]
    vpshufb ymm0, ymm0, ymmword ptr [rip + .Lk_hi]

    vpxor   ymm2, ymm5, ymmword ptr [r11]
    vpunpcklbw ymm4, ymm6, ymm2
    vpunpckhbw ymm2, ymm6, ymm2
    vpmaddubsw ymm1, ymm1, ymm4
    vpmaddubsw ymm0, ymm0, ymm2
    vpxor   ymm1, ymm1, ymm9
    vpxor   ymm0, ymm0, ymm9
    vpmulhuw ymm1, ymm1, ymm7
    vpmulhuw ymm0, ymm0, ymm7
    vpackuswb ymm1, ymm1, ymm0
    vmovdqu ymmword ptr [r11], ymm1

.Lbm_next:
    add     rdx, 8
    add     r11, 32
    sub     r8, 8
.Lbm_more:
    cmp     r8, 8
    jae     .Lbm_skip
    test    r8, r8
    jz      .Lbm_done

    /* Finish on the last eight pixels. Previously blended lanes receive
     * zero coverage, preserving them without reading beyond the row. */
    lea     r11, [r11 + 4*r8 - 32]
    mov     rax, qword ptr [rdx + r8 - 8]
    lea     ecx, [8*r8]
    neg     ecx
    mov     r8d, 8
    shr     rax, cl
    shl     rax, cl
    jmp     .Lbm_blend

.Lbm_one:
    /* Short rows never have eight readable pixels. */
    movzx   eax, byte ptr [rdx]
    test    eax, eax
    jz      .Lbm_one_next
    imul    eax, r10d
    add     eax, 128
    imul    eax, eax, 257
    shr     eax, 16
    imul    eax, eax, -255
    add     eax, 0xFF00
    vmovd   xmm0, eax
    vpbroadcastw xmm0, xmm0
    vmovd   xmm1, dword ptr [r11]
    vpxor   xmm1, xmm1, xmm5
    vpunpcklbw xmm1, xmm6, xmm1
    vpmaddubsw xmm0, xmm0, xmm1
    vpxor   xmm0, xmm0, xmm9
    vpmulhuw xmm0, xmm0, xmm7
    vpackuswb xmm0, xmm0, xmm0
    vmovd   dword ptr [r11], xmm0
.Lbm_one_next:
    inc     rdx
    add     r11, 4
    dec     r8
    jnz     .Lbm_one

.Lbm_done:
    vzeroupper
#if WIN64_ABI
    vmovdqa xmm6, xmmword ptr [rsp]
    vmovdqa xmm7, xmmword ptr [rsp + 16]
    vmovdqa xmm8, xmmword ptr [rsp + 32]
    vmovdqa xmm9, xmmword ptr [rsp + 48]
    add     rsp, 72
#endif
    ret
#if WIN64_ABI
    .seh_endproc
#endif

#if defined(__APPLE__)
.section __TEXT,__const
#elif WIN64_ABI
.section .rdata,"dr"
#else
.section .rodata
#endif
.p2align 5
.Lk_lo:
    .byte 0,1,0,1,0,1,0,1,2,3,2,3,2,3,2,3
    .byte 0,1,0,1,0,1,0,1,2,3,2,3,2,3,2,3
.Lk_hi:
    .byte 4,5,4,5,4,5,4,5,6,7,6,7,6,7,6,7
    .byte 4,5,4,5,4,5,4,5,6,7,6,7,6,7,6,7
.Lk_dim144_32:
    /* mulhi_u16(channel, 144 << 8) = floor(channel * 144 / 256). */
    .rept 16
    .word 0x9000
    .endr
.Lk_alpha_32:
    .long 0xFF000000,0xFF000000,0xFF000000,0xFF000000
    .long 0xFF000000,0xFF000000,0xFF000000,0xFF000000
.Lk_bgr24_shuf:
    .byte 0,1,2, 4,5,6, 8,9,10, 12,13,14, 0x80,0x80,0x80,0x80
    .byte 0,1,2, 4,5,6, 8,9,10, 12,13,14, 0x80,0x80,0x80,0x80
.p2align 4
.Lk_inverse:
    .word 0xff00,0xff00,0xff00,0xff00,0xff00,0xff00,0xff00,0xff00
.Lk_128:
    .word 128
.Lk_257:
    .word 257,257,257,257,257,257,257,257
    .word 257,257,257,257,257,257,257,257
