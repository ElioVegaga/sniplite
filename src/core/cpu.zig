//
// cpu.zig
//
// Runtime CPU SIMD capability detection and pixel kernel dispatch table.
//

const std = @import("std");
const builtin = @import("builtin");

pub const DimRowFn = *const fn (dst: [*]u32, src: [*]const u32, count: usize) callconv(.c) void;
pub const BgraToRgb24Fn = *const fn (dst: [*]u8, src: [*]const u32, count: usize) callconv(.c) void;
pub const BlendMaskSpanFn = *const fn (
    dst: [*]u32,
    coverage: [*]const u8,
    count: usize,
    color_bgrx: u32,
    global_alpha: u32,
) callconv(.c) void;
pub const RowHashStripFn = *const fn (pixels: [*]const u32, count: usize) callconv(.c) u32;

// Active SIMD acceleration backend selected at runtime.
pub const SimdBackend = enum {
    scalar,
    sse2,
    avx2,
    neon,
};

// Dispatch table pointing to the fastest verified kernel for the host CPU.
pub const KernelTable = struct {
    backend: SimdBackend,
    name: [*:0]const u8,
    dim_row: DimRowFn,
    bgra_to_rgb24: BgraToRgb24Fn,
    blend_mask_span: BlendMaskSpanFn,
    row_hash_strip: RowHashStripFn,
};

// External hand-scheduled ARM64 NEON kernels (src/core/asm/arm64/pixel_neon.S).
extern fn snip_neon_dim_row(dst: [*]u32, src: [*]const u32, count: usize) callconv(.c) void;
extern fn snip_neon_bgra_to_rgb24(dst: [*]u8, src: [*]const u32, count: usize) callconv(.c) void;
extern fn snip_neon_blend_mask_span(
    dst: [*]u32,
    coverage: [*]const u8,
    count: usize,
    color_bgrx: u32,
    global_alpha: u32,
) callconv(.c) void;
extern fn snip_neon_row_hash_strip(pixels: [*]const u32, count: usize) callconv(.c) u32;

// External hand-scheduled x86-64 SSE2/AVX2 kernels (src/core/asm/x86_64/pixel_avx2.S).
extern fn snip_sse2_dim_row(dst: [*]u32, src: [*]const u32, count: usize) callconv(.c) void;
extern fn snip_avx2_dim_row(dst: [*]u32, src: [*]const u32, count: usize) callconv(.c) void;
extern fn snip_avx2_bgra_to_rgb24(dst: [*]u8, src: [*]const u32, count: usize) callconv(.c) void;
extern fn snip_avx2_blend_mask_span(
    dst: [*]u32,
    coverage: [*]const u8,
    count: usize,
    color_bgrx: u32,
    global_alpha: u32,
) callconv(.c) void;
extern fn snip_x64_row_hash_strip(pixels: [*]const u32, count: usize) callconv(.c) u32;

// Reference scalar dim_row (factor 144 / 256, opaque alpha).
pub export fn snip_scalar_dim_row(dst: [*]u32, src: [*]const u32, count: usize) callconv(.c) void {
    var i: usize = 0;
    while (i < count) : (i += 1) {
        const px = src[i];
        const b = ((px & 0xFF) * 144) >> 8;
        const g = (((px >> 8) & 0xFF) * 144) >> 8;
        const r = (((px >> 16) & 0xFF) * 144) >> 8;
        dst[i] = 0xFF000000 | (r << 16) | (g << 8) | b;
    }
}

// Reference scalar 32bpp BGRA to 24bpp BGR row packer.
pub export fn snip_scalar_bgra_to_rgb24(dst: [*]u8, src: [*]const u32, count: usize) callconv(.c) void {
    var i: usize = 0;
    while (i < count) : (i += 1) {
        const px = src[i];
        dst[i * 3 + 0] = @truncate(px);
        dst[i * 3 + 1] = @truncate(px >> 8);
        dst[i * 3 + 2] = @truncate(px >> 16);
    }
}

// Exact integer division by 255 for x in 0..65535.
inline fn div_255(value: u32) u32 {
    const shifted = value + 128;
    return (shifted + (shifted >> 8)) >> 8;
}

// Reference scalar masked alpha-over blend with 8-byte empty-run fast skip.
pub export fn snip_scalar_blend_mask_span(
    dst: [*]u32,
    coverage: [*]const u8,
    count: usize,
    color_bgrx: u32,
    global_alpha: u32,
) callconv(.c) void {
    if (count == 0 or global_alpha == 0) return;

    const src_b: u32 = color_bgrx & 0xFF;
    const src_g: u32 = (color_bgrx >> 8) & 0xFF;
    const src_r: u32 = (color_bgrx >> 16) & 0xFF;

    var i: usize = 0;
    while (i < count) {
        if (i + 8 <= count) {
            const word = std.mem.readInt(u64, coverage[i..][0..8], .little);
            if (word == 0) {
                i += 8;
                continue;
            }
        }
        const cov: u32 = coverage[i];
        if (cov != 0) {
            const eff_alpha = div_255(cov * global_alpha);
            if (eff_alpha != 0) {
                const inv_alpha = 255 - eff_alpha;
                const d = dst[i];
                const out_b = div_255(src_b * eff_alpha + (d & 0xFF) * inv_alpha);
                const out_g = div_255(src_g * eff_alpha + ((d >> 8) & 0xFF) * inv_alpha);
                const out_r = div_255(src_r * eff_alpha + ((d >> 16) & 0xFF) * inv_alpha);
                const out_a = div_255(255 * eff_alpha + ((d >> 24) & 0xFF) * inv_alpha);
                dst[i] = (out_a << 24) | (out_r << 16) | (out_g << 8) | out_b;
            }
        }
        i += 1;
    }
}

// SIMD vector masked blend compiled cleanly for both SSE2 and AVX2 targets.
pub export fn snip_simd_blend_mask_span(
    dst: [*]u32,
    coverage: [*]const u8,
    count: usize,
    color_bgrx: u32,
    global_alpha: u32,
) callconv(.c) void {
    if (count == 0 or global_alpha == 0) return;

    const Vec4 = @Vector(4, u32);
    const src_b: Vec4 = @splat(color_bgrx & 0xFF);
    const src_g: Vec4 = @splat((color_bgrx >> 8) & 0xFF);
    const src_r: Vec4 = @splat((color_bgrx >> 16) & 0xFF);
    const src_a: Vec4 = @splat(255);
    const ga: Vec4 = @splat(global_alpha);
    const c128: Vec4 = @splat(128);
    const c255: Vec4 = @splat(255);
    const mask_ff: Vec4 = @splat(0xFF);

    var i: usize = 0;
    while (i + 8 <= count) {
        const word = std.mem.readInt(u64, coverage[i..][0..8], .little);
        if (word == 0) {
            i += 8;
            continue;
        }
        // Process two 4-pixel vector chunks.
        inline for (0..2) |half| {
            const base = i + half * 4;
            const cov_u32 = std.mem.readInt(u32, coverage[base..][0..4], .little);
            if (cov_u32 != 0) {
                const cov: Vec4 = .{
                    coverage[base + 0],
                    coverage[base + 1],
                    coverage[base + 2],
                    coverage[base + 3],
                };
                const ea_tmp = cov * ga + c128;
                const eff_a = (ea_tmp + (ea_tmp >> @splat(8))) >> @splat(8);
                const inv_a = c255 - eff_a;

                const d: Vec4 = dst[base..][0..4].*;
                const db = d & mask_ff;
                const dg = (d >> @splat(8)) & mask_ff;
                const dr = (d >> @splat(16)) & mask_ff;
                const da = (d >> @splat(24)) & mask_ff;

                const tb = src_b * eff_a + db * inv_a + c128;
                const tg = src_g * eff_a + dg * inv_a + c128;
                const tr = src_r * eff_a + dr * inv_a + c128;
                const ta = src_a * eff_a + da * inv_a + c128;

                const ob = (tb + (tb >> @splat(8))) >> @splat(8);
                const og = (tg + (tg >> @splat(8))) >> @splat(8);
                const or_ = (tr + (tr >> @splat(8))) >> @splat(8);
                const oa = (ta + (ta >> @splat(8))) >> @splat(8);

                dst[base..][0..4].* = (oa << @splat(24)) | (or_ << @splat(16)) | (og << @splat(8)) | ob;
            }
        }
        i += 8;
    }

    if (i < count) {
        snip_scalar_blend_mask_span(dst + i, coverage + i, count - i, color_bgrx, global_alpha);
    }
}

// Reference scalar dual-chain 64-bit strip row hash matching ASM bit-for-bit.
pub export fn snip_scalar_row_hash_strip(pixels: [*]const u32, count: usize) callconv(.c) u32 {
    var a: u64 = 0x9E37_79B9_7F4A_7C15;
    var b: u64 = 0xC2B2_AE3D_27D4_EB4F;
    const raw: [*]const u8 = @ptrCast(pixels);
    var i: usize = 0;

    while (i + 4 <= count) : (i += 4) {
        const w0 = std.mem.readInt(u64, raw[i * 4 ..][0..8], .little);
        const w1 = std.mem.readInt(u64, raw[i * 4 + 8 ..][0..8], .little);
        a = (a ^ w0) *% 0xFF51_AFD7_ED55_8CCD;
        b = (b ^ w1) *% 0xC4CE_B9FE_1A85_EC53;
    }
    while (i < count) : (i += 1) {
        a = (a ^ @as(u64, pixels[i])) *% 0xFF51_AFD7_ED55_8CCD;
    }
    a = (a ^ std.math.rotr(u64, b, 32)) *% 0x9E37_79B9_7F4A_7C15;
    const h: u32 = @truncate(a >> 32);
    return if (h == 0) 1 else h;
}

// Probe x86-64 CPUID and XGETBV to verify safe AVX2 + OS YMM state support.
fn detect_x86_avx2() bool {
    if (builtin.cpu.arch != .x86_64) return false;

    var eax: u32 = 0;
    var ebx: u32 = 0;
    var ecx: u32 = 0;
    var edx: u32 = 0;

    asm volatile ("cpuid"
        : [eax] "={eax}" (eax),
          [ebx] "={ebx}" (ebx),
          [ecx] "={ecx}" (ecx),
          [edx] "={edx}" (edx),
        : [in_eax] "{eax}" (@as(u32, 0)),
          [in_ecx] "{ecx}" (@as(u32, 0)),
    );
    if (eax < 7) return false;

    asm volatile ("cpuid"
        : [eax] "={eax}" (eax),
          [ebx] "={ebx}" (ebx),
          [ecx] "={ecx}" (ecx),
          [edx] "={edx}" (edx),
        : [in_eax] "{eax}" (@as(u32, 1)),
          [in_ecx] "{ecx}" (@as(u32, 0)),
    );
    // Require OSXSAVE (bit 27) and AVX (bit 28).
    if ((ecx & ((1 << 27) | (1 << 28))) != ((1 << 27) | (1 << 28))) return false;

    // Verify OS saves both XMM (bit 1) and YMM (bit 2) registers via xgetbv(0).
    var xcr0_lo: u32 = 0;
    var xcr0_hi: u32 = 0;
    asm volatile ("xgetbv"
        : [lo] "={eax}" (xcr0_lo),
          [hi] "={edx}" (xcr0_hi),
        : [in_ecx] "{ecx}" (@as(u32, 0)),
    );
    if ((xcr0_lo & 0x6) != 0x6) return false;

    // Check AVX2 feature flag in leaf 7 subleaf 0 EBX bit 5.
    asm volatile ("cpuid"
        : [eax] "={eax}" (eax),
          [ebx] "={ebx}" (ebx),
          [ecx] "={ecx}" (ecx),
          [edx] "={edx}" (edx),
        : [in_eax] "{eax}" (@as(u32, 7)),
          [in_ecx] "{ecx}" (@as(u32, 0)),
    );
    return (ebx & (1 << 5)) != 0;
}

var active_kernels: KernelTable = .{
    .backend = .scalar,
    .name = "SCALAR",
    .dim_row = snip_scalar_dim_row,
    .bgra_to_rgb24 = snip_scalar_bgra_to_rgb24,
    .blend_mask_span = snip_scalar_blend_mask_span,
    .row_hash_strip = snip_scalar_row_hash_strip,
};

var initialized: bool = false;

// Detect host CPU SIMD features once and populate the global kernel table.
pub fn init_dispatch() *const KernelTable {
    if (initialized) return &active_kernels;

    switch (builtin.cpu.arch) {
        .aarch64 => {
            active_kernels = .{
                .backend = .neon,
                .name = "ARM64-NEON",
                .dim_row = snip_neon_dim_row,
                .bgra_to_rgb24 = snip_neon_bgra_to_rgb24,
                .blend_mask_span = snip_neon_blend_mask_span,
                .row_hash_strip = snip_neon_row_hash_strip,
            };
        },
        .x86_64 => {
            if (detect_x86_avx2()) {
                active_kernels = .{
                    .backend = .avx2,
                    .name = "x86_64-AVX2",
                    .dim_row = snip_avx2_dim_row,
                    .bgra_to_rgb24 = snip_avx2_bgra_to_rgb24,
                    .blend_mask_span = snip_avx2_blend_mask_span,
                    .row_hash_strip = snip_x64_row_hash_strip,
                };
            } else {
                active_kernels = .{
                    .backend = .sse2,
                    .name = "x86_64-SSE2",
                    .dim_row = snip_sse2_dim_row,
                    .bgra_to_rgb24 = snip_scalar_bgra_to_rgb24,
                    .blend_mask_span = snip_simd_blend_mask_span,
                    .row_hash_strip = snip_x64_row_hash_strip,
                };
            }
        },
        else => {},
    }

    initialized = true;
    return &active_kernels;
}

// Return the currently active kernel dispatch table.
pub inline fn kernels() *const KernelTable {
    if (!initialized) return init_dispatch();
    return &active_kernels;
}
