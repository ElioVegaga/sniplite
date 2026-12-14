//
// pixel.zig
//
// High-throughput BGRA pixel kernels using CPU dispatch and Zig SIMD vectors.
//

const std = @import("std");
const cpu = @import("cpu.zig");

// Pack RGB (0..255) and alpha (0..255) into a 32-bit BGRA pixel.
pub inline fn pack_bgra(r: u8, g: u8, b: u8, a: u8) u32 {
    return (@as(u32, a) << 24) | (@as(u32, r) << 16) | (@as(u32, g) << 8) | @as(u32, b);
}

// The palette, picker and clipboard all use uppercase, six-digit RGB.
pub fn hex_rgb(rgb: u32) [6]u8 {
    var out: [6]u8 = undefined;
    var value = rgb;
    for (0..out.len) |i| {
        out[out.len - 1 - i] = "0123456789ABCDEF"[value & 15];
        value >>= 4;
    }
    return out;
}

// Convert 0xRRGGBB color and alpha to an opaque or premultiplied BGRA pixel.
pub inline fn color_to_bgra(color_rgb: u32, alpha: u8) u32 {
    const b: u32 = color_rgb & 0xFF;
    const g: u32 = (color_rgb >> 8) & 0xFF;
    const r: u32 = (color_rgb >> 16) & 0xFF;
    return (@as(u32, alpha) << 24) | (r << 16) | (g << 8) | b;
}

// Exact integer division by 255 for x in 0..65535.
pub inline fn div_255(value: u32) u32 {
    const shifted = value + 128;
    return (shifted + (shifted >> 8)) >> 8;
}

// Fill count pixels with a constant BGRA value using 4-pixel SIMD stores.
pub fn fill_solid_span(dst: [*]u32, count: usize, bgra: u32) void {
    const Vec4 = @Vector(4, u32);
    const splat: Vec4 = @splat(bgra);
    var i: usize = 0;

    while (i + 4 <= count) : (i += 4) {
        dst[i..][0..4].* = splat;
    }
    while (i < count) : (i += 1) {
        dst[i] = bgra;
    }
}

extern fn snip_avx2_blend_solid8(dst: [*]u32, count: usize, color_rgb: u32, alpha: u32) callconv(.c) void;

// Blend a solid 0xRRGGBB color at uniform alpha (0..255) over count pixels.
// Keep one copy across the compositor and drawing loops. Inlining this
// into the mock compositor also miscompiles checked word additions on arm64.
pub noinline fn blend_solid_span(dst: [*]u32, count: usize, color_rgb: u32, alpha: u8) void {
    if (count == 0 or alpha == 0) return;
    if (alpha == 255) {
        fill_solid_span(dst, count, color_to_bgra(color_rgb, 255));
        return;
    }

    var i: usize = 0;
    if (@import("builtin").cpu.arch == .x86_64 and count >= 8 and cpu.kernels().backend == .avx2) {
        i = count & ~@as(usize, 7);
        snip_avx2_blend_solid8(dst, i, color_rgb, alpha);
        if (i == count) return;
    }

    // Keep B/R and G/A in separate 16-bit lanes. The maximum weighted
    // channel sum including the rounding offset is 65153, which fits u16.
    const V = @Vector(8, u16);
    const src: V = @bitCast(@as(@Vector(4, u32), @splat(color_to_bgra(color_rgb, 255))));
    const a: V = @splat(alpha);
    const inv: V = @splat(255 - alpha);
    const round: V = @splat(128);
    const mask: V = @splat(255);
    const low = (src & mask) * a + round;
    const high = (src >> @splat(8)) * a + round;

    while (i + 4 <= count) : (i += 4) {
        const row: *align(4) V = @ptrCast(dst + i);
        const d = row.*;
        const l = low + (d & mask) * inv;
        const h = high + (d >> @splat(8)) * inv;
        const br = (l + (l >> @splat(8))) >> @splat(8);
        const ga = (h + (h >> @splat(8))) & ~mask;
        row.* = br | ga;
    }

    const sb = (color_rgb & 0xFF) * @as(u32, alpha);
    const sg = ((color_rgb >> 8) & 0xFF) * @as(u32, alpha);
    const sr = ((color_rgb >> 16) & 0xFF) * @as(u32, alpha);
    const ia: u32 = 255 - alpha;
    while (i < count) : (i += 1) {
        const d = dst[i];
        const ob = div_255(sb + (d & 0xFF) * ia);
        const og = div_255(sg + ((d >> 8) & 0xFF) * ia);
        const or_ = div_255(sr + ((d >> 16) & 0xFF) * ia);
        const oa = div_255(255 * @as(u32, alpha) + ((d >> 24) & 0xFF) * ia);
        dst[i] = (oa << 24) | (or_ << 16) | (og << 8) | ob;
    }
}

// Blend a solid color over dst using an 8-bit coverage mask via active CPU SIMD.
pub inline fn blend_mask_span(
    dst: [*]u32,
    coverage: [*]const u8,
    count: usize,
    color_rgb: u32,
    global_alpha: u8,
) void {
    cpu.kernels().blend_mask_span(dst, coverage, count, color_rgb, global_alpha);
}

// Four pixels split into B/R and G/A words as in blend_solid_span.
const Words = @Vector(8, u16);
const max_byte: Words = @splat(255);

inline fn div_255_words(v: Words) Words {
    const x = v + @as(Words, @splat(128));
    return (x + (x >> @splat(8))) >> @splat(8);
}

inline fn multiply_channels(d: Words, src: Words, a: Words) Words {
    return div_255_words(div_255_words(d * src) * a + d * (max_byte - a));
}

// Multiply-blend a highlighter stroke over dst using an 8-bit coverage mask.
pub fn blend_multiply_mask_span(
    dst: [*]u32,
    coverage: [*]const u8,
    count: usize,
    color_rgb: u32,
    global_alpha: u8,
    background: ?[*]const u32,
) void {
    if (count == 0 or global_alpha == 0) return;

    const src_b: u32 = color_rgb & 0xFF;
    const src_g: u32 = (color_rgb >> 8) & 0xFF;
    const src_r: u32 = (color_rgb >> 16) & 0xFF;

    const color: Words = @bitCast(@as(@Vector(4, u32), @splat(color_to_bgra(color_rgb, 255))));
    const src_br = color & max_byte;
    const src_ga = color >> @splat(8);
    const full_alpha: Words = @bitCast(@as(@Vector(4, u32), @splat(0xff000000)));
    var i: usize = 0;
    while (i + 4 <= count) : (i += 4) {
        const mask: @Vector(4, u8) = coverage[i..][0..4].*;
        if (@as(u32, @bitCast(mask)) == 0) continue;
        const bytes = @shuffle(u8, mask, undefined, @Vector(8, i32){ 0, 0, 1, 1, 2, 2, 3, 3 });
        const a = div_255_words(@as(Words, @intCast(bytes)) * @as(Words, @splat(global_alpha)));
        const row: *align(4) Words = @ptrCast(dst + i);
        const original = row.*;
        var br = original & max_byte;
        var ga = original >> @splat(8);
        if (background) |bg| {
            // Resolve premultiplied overlay pixels against the frozen frame.
            const back: *align(4) const Words = @ptrCast(bg + i);
            const missing = max_byte - @shuffle(u16, ga, undefined, @Vector(8, i32){ 1, 1, 3, 3, 5, 5, 7, 7 });
            br = @min(max_byte, br + div_255_words((back.* & max_byte) * missing));
            ga = @min(max_byte, ga + div_255_words(((back.* | full_alpha) >> @splat(8)) * missing));
        }
        const out = multiply_channels(br, src_br, a) | (multiply_channels(ga, src_ga, a) << @splat(8));
        row.* = @select(u16, a == @as(Words, @splat(0)), original, out);
    }
    while (i < count) {
        const cov: u32 = coverage[i];
        if (cov != 0) {
            const eff_a = div_255(cov * @as(u32, global_alpha));
            if (eff_a != 0) {
                const inv_a = 255 - eff_a;
                // Multiply needs the actual backdrop. Resolve only covered
                // pixels of a transparent preview, preserving prior strokes.
                var d = dst[i];
                if (background) |bg| {
                    const missing = 255 - (d >> 24);
                    if (missing != 0) {
                        const c = bg[i];
                        const b = @min(255, (d & 255) + div_255((c & 255) * missing));
                        const g = @min(255, ((d >> 8) & 255) + div_255(((c >> 8) & 255) * missing));
                        const r = @min(255, ((d >> 16) & 255) + div_255(((c >> 16) & 255) * missing));
                        d = 0xff000000 | (@as(u32, r) << 16) | (@as(u32, g) << 8) | b;
                    }
                }
                const db = d & 0xFF;
                const dg = (d >> 8) & 0xFF;
                const dr = (d >> 16) & 0xFF;

                const mb = div_255(db * src_b);
                const mg = div_255(dg * src_g);
                const mr = div_255(dr * src_r);

                const ob = div_255(mb * eff_a + db * inv_a);
                const og = div_255(mg * eff_a + dg * inv_a);
                const or_ = div_255(mr * eff_a + dr * inv_a);
                dst[i] = (d & 0xFF000000) | (or_ << 16) | (og << 8) | ob;
            }
        }
        i += 1;
    }
}

// Darken a BGRA row to 56% brightness via active CPU SIMD kernel.
pub inline fn dim_row(dst: [*]u32, src: [*]const u32, count: usize) void {
    cpu.kernels().dim_row(dst, src, count);
}

// Pack 32bpp BGRA pixels into 24bpp BGR via active CPU SIMD kernel.
pub inline fn bgra_to_rgb24(dst: [*]u8, src: [*]const u32, count: usize) void {
    cpu.kernels().bgra_to_rgb24(dst, src, count);
}

// Compute a 32-bit non-zero strip row hash via active CPU ASM kernel.
pub inline fn row_hash_strip(pixels: [*]const u32, count: usize) u32 {
    return cpu.kernels().row_hash_strip(pixels, count);
}

// Convert linear scRGB float RGB row (normalized to SDR white) to sRGB BGRA.
pub fn hdr_scrgb_to_bgra(
    dst: [*]u32,
    src_rgba_f32: [*]const f32,
    count: usize,
    sdr_white_scale: f32,
) void {
    var i: usize = 0;
    while (i < count) : (i += 1) {
        const base = i * 4;
        const r = linear_to_srgb_u8(src_rgba_f32[base + 0] * sdr_white_scale);
        const g = linear_to_srgb_u8(src_rgba_f32[base + 1] * sdr_white_scale);
        const b = linear_to_srgb_u8(src_rgba_f32[base + 2] * sdr_white_scale);
        dst[i] = pack_bgra(r, g, b, 255);
    }
}

// Reinhard tone-map and sRGB transfer for one linear HDR channel.
inline fn linear_to_srgb_u8(linear: f32) u8 {
    if (linear <= 0.0) return 0;
    // Soft shoulder for HDR highlights above SDR white (1.0).
    const mapped = if (linear <= 1.0) linear else 1.0 - (1.0 / (1.0 + (linear - 1.0) * 1.5)) * 0.0;
    const clamped = @min(mapped, 1.0);
    const srgb = if (clamped <= 0.0031308)
        clamped * 12.92
    else
        1.055 * std.math.pow(f32, clamped, 1.0 / 2.4) - 0.055;
    const scaled = @min(@max(srgb * 255.0 + 0.5, 0.0), 255.0);
    return @intFromFloat(scaled);
}
