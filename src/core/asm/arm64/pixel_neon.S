/*
 * pixel_neon.S
 *
 * Hand-scheduled ARM64 NEON pixel and row-hash kernels for hot raster loops.
 */

#ifdef __APPLE__
#define SYM(name) _##name
#else
#define SYM(name) name
#endif

.text
.p2align 4

/*
 * Darken a BGRA row to 56% brightness (factor 144 / 256) with opaque alpha.
 * x0 = dst (uint32_t *), x1 = src (const uint32_t *), x2 = count (size_t)
 */
.globl SYM(snip_neon_dim_row)
SYM(snip_neon_dim_row):
    cbz     x2, .Ldim_done

    /* Widen and scale both halves of a row with one multiply each. */
    movi    v4.16b, #144
    mov     w9, #0xFF000000
    dup     v5.4s, w9

    cmp     x2, #4
    b.lo    .Ldim_tail

.Ldim_loop4:
    ldr     q0, [x1], #16
    umull   v1.8h, v0.8b, v4.8b
    umull2  v2.8h, v0.16b, v4.16b
    shrn    v3.8b, v1.8h, #8
    shrn2   v3.16b, v2.8h, #8
    orr     v3.16b, v3.16b, v5.16b
    str     q3, [x0], #16
    sub     x2, x2, #4
    cmp     x2, #4
    b.hs    .Ldim_loop4

.Ldim_tail:
    cbz     x2, .Ldim_done
.Ldim_scalar:
    ldr     w3, [x1], #4
    and     w4, w3, #0xFF
    ubfx    w5, w3, #8, #8
    ubfx    w6, w3, #16, #8
    mov     w7, #144
    mul     w4, w4, w7
    mul     w5, w5, w7
    mul     w6, w6, w7
    lsr     w4, w4, #8
    and     w5, w5, #0xFF00
    lsr     w6, w6, #8
    orr     w4, w4, w5
    orr     w4, w4, w6, lsl #16
    orr     w4, w4, #0xFF000000
    str     w4, [x0], #4
    subs    x2, x2, #1
    b.ne    .Ldim_scalar

.Ldim_done:
    ret

/*
 * Pack 32-bit BGRA pixels into 24-bit BGR rows using hardware ld4/st3.
 * x0 = dst (uint8_t *), x1 = src (const uint32_t *), x2 = count (size_t)
 */
.globl SYM(snip_neon_bgra_to_rgb24)
SYM(snip_neon_bgra_to_rgb24):
    cmp     x2, #16
    b.lo    .Lrgb_tail

.Lrgb_loop16:
    ld4     {v0.16b, v1.16b, v2.16b, v3.16b}, [x1], #64
    st3     {v0.16b, v1.16b, v2.16b}, [x0], #48
    sub     x2, x2, #16
    cmp     x2, #16
    b.hs    .Lrgb_loop16

.Lrgb_tail:
    cbz     x2, .Lrgb_done
.Lrgb_scalar:
    ldr     w3, [x1], #4
    strb    w3, [x0], #1
    lsr     w4, w3, #8
    strb    w4, [x0], #1
    lsr     w5, w3, #16
    strb    w5, [x0], #1
    subs    x2, x2, #1
    b.ne    .Lrgb_scalar

.Lrgb_done:
    ret

/*
 * Blend a solid BGRA color over dst using an 8-bit coverage mask and global alpha.
 * Uses exact (x + 128 + ((x + 128) >> 8)) >> 8 division by 255 for bit-exactness.
 * x0 = dst (uint32_t *), x1 = coverage (const uint8_t *), x2 = count (size_t),
 * w3 = color_bgrx (0x00RRGGBB), w4 = global_alpha (0..255)
 */
.globl SYM(snip_neon_blend_mask_span)
SYM(snip_neon_blend_mask_span):
    cbz     x2, .Lblend_done
    cbz     w4, .Lblend_done

    /* Broadcast source color channels (B, G, R, 255) as 16-bit lanes in v6.8h. */
    orr     w3, w3, #0xFF000000
    dup     v7.4s, w3
    uxtl    v6.8h, v7.8b

    /* v16.8b = global_alpha, v17.8h = 128, v18.8h = 255 */
    dup     v16.8b, w4
    movi    v17.8h, #128
    movi    v18.8h, #255

    /* Lookup table for duplicating 4 coverage bytes into 4 BGRA pixels (16 bytes). */
#ifdef __APPLE__
    adrp    x9, .Lcov_shuf@PAGE
    add     x9, x9, .Lcov_shuf@PAGEOFF
#else
    adrp    x9, .Lcov_shuf
    add     x9, x9, :lo12:.Lcov_shuf
#endif
    ldr     q19, [x9]

.Lblend_skip8:
    cmp     x2, #8
    b.lo    .Lblend_check4
    ldr     x10, [x1]
    cbnz    x10, .Lblend_loop4
    add     x1, x1, #8
    add     x0, x0, #32
    sub     x2, x2, #8
    b       .Lblend_skip8

.Lblend_check4:
    cmp     x2, #4
    b.lo    .Lblend_tail

.Lblend_loop4:
    ldr     w10, [x1]
    cbz     w10, .Lblend_zero4

    /* Apply alpha once per pixel before duplicating it for the four channels. */
    fmov    s0, w10
    umull   v0.8h, v0.8b, v16.8b
    add     v0.8h, v0.8h, v17.8h
    usra    v0.8h, v0.8h, #8
    shrn    v0.8b, v0.8h, #8
    tbl     v0.16b, {v0.16b}, v19.16b
    uxtl    v1.8h, v0.8b
    uxtl2   v2.8h, v0.16b

    /* Load 4 destination pixels and compute dst + ((src - dst) * eff_alpha) / 255. */
    ldr     q5, [x0]
    uxtl    v20.8h, v5.8b
    uxtl2   v21.8h, v5.16b

    /* inv_a = 255 - eff_alpha */
    sub     v22.8h, v18.8h, v1.8h
    sub     v23.8h, v18.8h, v2.8h

    /* out = (src * eff_a + dst * inv_a + 128 + ((...) >> 8)) >> 8 */
    mul     v20.8h, v20.8h, v22.8h
    mul     v21.8h, v21.8h, v23.8h
    mla     v20.8h, v6.8h, v1.8h
    mla     v21.8h, v6.8h, v2.8h

    add     v20.8h, v20.8h, v17.8h
    add     v21.8h, v21.8h, v17.8h
    usra    v20.8h, v20.8h, #8
    usra    v21.8h, v21.8h, #8
    shrn    v26.8b, v20.8h, #8
    shrn2   v26.16b, v21.8h, #8
    str     q26, [x0]

.Lblend_zero4:
    add     x0, x0, #16
    add     x1, x1, #4
    sub     x2, x2, #4
    cmp     x2, #8
    b.hs    .Lblend_skip8
    cmp     x2, #4
    b.hs    .Lblend_loop4

.Lblend_tail:
    cbz     x2, .Lblend_done
    and     w11, w3, #0xFF
    ubfx    w12, w3, #8, #8
    ubfx    w13, w3, #16, #8

.Lblend_scalar:
    ldrb    w5, [x1], #1
    cbz     w5, .Lblend_scalar_skip

    mul     w5, w5, w4
    add     w5, w5, #128
    add     w5, w5, w5, lsr #8
    lsr     w5, w5, #8
    cbz     w5, .Lblend_scalar_skip

    mov     w6, #255
    sub     w6, w6, w5
    ldr     w7, [x0]

    /* Blue channel */
    and     w8, w7, #0xFF
    mul     w8, w8, w6
    madd    w8, w11, w5, w8
    add     w8, w8, #128
    add     w8, w8, w8, lsr #8
    lsr     w8, w8, #8

    /* Green channel */
    ubfx    w9, w7, #8, #8
    mul     w9, w9, w6
    madd    w9, w12, w5, w9
    add     w9, w9, #128
    add     w9, w9, w9, lsr #8
    lsr     w9, w9, #8

    /* Red channel */
    ubfx    w10, w7, #16, #8
    mul     w10, w10, w6
    madd    w10, w13, w5, w10
    add     w10, w10, #128
    add     w10, w10, w10, lsr #8
    lsr     w10, w10, #8

    /* Alpha channel */
    lsr     w14, w7, #24
    mul     w14, w14, w6
    mov     w15, #255
    madd    w14, w15, w5, w14
    add     w14, w14, #128
    add     w14, w14, w14, lsr #8
    lsr     w14, w14, #8

    orr     w8, w8, w9, lsl #8
    orr     w8, w8, w10, lsl #16
    orr     w8, w8, w14, lsl #24
    str     w8, [x0]

.Lblend_scalar_skip:
    add     x0, x0, #4
    subs    x2, x2, #1
    b.ne    .Lblend_scalar

.Lblend_done:
    ret

/*
 * Dual-chain 64-bit strip row hash for scrolling long-screenshot matching.
 * x0 = pixels (const uint32_t *), x1 = count (size_t) -> w0 = non-zero hash
 */
.globl SYM(snip_neon_row_hash_strip)
SYM(snip_neon_row_hash_strip):
    movz    x2, #0x7C15
    movk    x2, #0x7F4A, lsl #16
    movk    x2, #0x79B9, lsl #32
    movk    x2, #0x9E37, lsl #48

    movz    x3, #0xEB4F
    movk    x3, #0x27D4, lsl #16
    movk    x3, #0xAE3D, lsl #32
    movk    x3, #0xC2B2, lsl #48

    movz    x4, #0x8CCD
    movk    x4, #0xED55, lsl #16
    movk    x4, #0xAFD7, lsl #32
    movk    x4, #0xFF51, lsl #48

    movz    x5, #0xEC53
    movk    x5, #0x1A85, lsl #16
    movk    x5, #0xB9FE, lsl #32
    movk    x5, #0xC4CE, lsl #48

    cmp     x1, #4
    b.lo    .Lhash_tail

.Lhash_loop4:
    ldp     x6, x7, [x0], #16
    eor     x2, x2, x6
    eor     x3, x3, x7
    mul     x2, x2, x4
    mul     x3, x3, x5
    sub     x1, x1, #4
    cmp     x1, #4
    b.hs    .Lhash_loop4

.Lhash_tail:
    cbz     x1, .Lhash_finalize
.Lhash_scalar:
    ldr     w6, [x0], #4
    eor     x2, x2, x6
    mul     x2, x2, x4
    subs    x1, x1, #1
    b.ne    .Lhash_scalar

.Lhash_finalize:
    ror     x3, x3, #32
    eor     x2, x2, x3
    movz    x6, #0x7C15
    movk    x6, #0x7F4A, lsl #16
    movk    x6, #0x79B9, lsl #32
    movk    x6, #0x9E37, lsl #48
    mul     x2, x2, x6
    lsr     x0, x2, #32
    cmp     w0, #0
    csinc   w0, w0, wzr, ne
    ret

#ifdef __APPLE__
.section __TEXT,__const
#else
.section .rodata
#endif
.p2align 4
.Lcov_shuf:
    .byte 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3
