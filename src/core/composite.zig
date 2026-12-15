// Source-over on premultiplied BGRA layers.
const pixel = @import("pixel.zig");
const Px = @Vector(4, u32);
const Pair = @Vector(8, u16);
const Bytes = @Vector(16, u8);
const zero: Px = @splat(0);
const alpha: Px = @splat(0xff000000);
const half_black: Px = @splat(0x80000000);

// Exact rounded divide by 255. The largest intermediate fits u16.
inline fn scale(x: Pair, factor: Pair) Pair {
    const t = x * factor + @as(Pair, @splat(128));
    return (t + (t >> @splat(8))) >> @splat(8);
}

inline fn attenuate(p: Px, factor: Pair) Px {
    const v: Pair = @bitCast(p);
    const br = scale(v & @as(Pair, @splat(255)), factor);
    const ga = scale(v >> @splat(8), factor);
    return @bitCast(br | (ga << @splat(8)));
}

fn over(dst: Px, src: Px, opacity: u32) Px {
    // Transparent pixels may contain unused RGB data.
    const valid = @select(u32, (src & alpha) == zero, zero, src);
    const p = if (opacity == 255) valid else attenuate(valid, @splat(@intCast(opacity)));
    const inv = @as(Px, @splat(255)) - (p >> @splat(24));
    const back = attenuate(dst, @bitCast(inv | (inv << @splat(16))));
    return @bitCast(@as(Bytes, @bitCast(p)) +| @as(Bytes, @bitCast(back)));
}

fn blend_row(dst: [*]u32, src: [*]const u32, n: usize, opacity: u32) void {
    if (opacity == 0) return;
    // A short positive overlap lets an earlier write change a later source
    // inside one mixed group. Retain the original read order for that case.
    const gap = @intFromPtr(dst) -% @intFromPtr(src);
    const overlaps = gap != 0 and gap < 16;
    var x: usize = 0;
    // Classify one cache line at a time. Common layers have long runs
    // of transparent pixels, opaque tools or a half-black spotlight.
    if (opacity == 255 and (gap == 0 or gap >= 64)) {
        while (x + 16 <= n) : (x += 16) {
            const block: *align(4) const [4]Px = @ptrCast(src + x);
            const out: *align(4) [4]Px = @ptrCast(dst + x);
            const a = block[0];
            const b = block[1];
            const c = block[2];
            const d = block[3];
            const any = a | b | c | d;
            if (@reduce(.And, any == zero)) continue;
            const all = a & b & c & d;
            if (@reduce(.And, (all & alpha) == alpha)) {
                out.* = .{ a, b, c, d };
                continue;
            }
            if (@reduce(.And, ((any ^ half_black) | (all ^ half_black)) == zero)) {
                inline for (0..4) |j| out[j] = ((out[j] >> @splat(1)) & @as(Px, @splat(0x7f7f7f7f))) | half_black;
                continue;
            }
            inline for (0..4) |j| out[j] = over(out[j], block[j], 255);
        }
    }
    while (x + 4 <= n) : (x += 4) {
        const in: *align(4) const Px = @ptrCast(src + x);
        const out: *align(4) Px = @ptrCast(dst + x);
        const p = in.*;
        if (@reduce(.And, p == zero)) continue;
        if (opacity == 255) {
            if (@reduce(.And, (p & alpha) == alpha)) {
                out.* = p;
                continue;
            }
            if (@reduce(.And, p == half_black)) {
                out.* = ((out.* >> @splat(1)) & @as(Px, @splat(0x7f7f7f7f))) | half_black;
                continue;
            }
        }
        if (overlaps) {
            for (x..x + 4) |i| dst[i] = over(@splat(dst[i]), @splat(src[i]), opacity)[0];
        } else out.* = over(out.*, p, opacity);
    }
    while (x < n) : (x += 1) dst[x] = over(@splat(dst[x]), @splat(src[x]), opacity)[0];
}

// Blend one clipped layer. Strides are in pixels. A null source is a
// uniform premultiplied color and has no backing bitmap.
pub fn layer(dst: [*]u32, pitch: usize, src: ?[*]const u32, stride: usize, w: usize, h: usize, color: u32, opacity: u8) void {
    if (opacity == 0 or w == 0) return;
    if (src) |pixels| {
        for (0..h) |y| blend_row(dst + y * pitch, pixels + y * stride, w, opacity);
        return;
    }
    for (0..h) |y| {
        const row = dst + y * pitch;
        if (color == 0x70000000 and opacity == 255) {
            pixel.dim_row(row, row, w);
        } else if ((color >> 24) == 255 and opacity == 255) {
            pixel.fill_solid_span(row, w, color);
        } else {
            var i: usize = 0;
            while (i + 4 <= w) : (i += 4) {
                const ptr: *align(4) Px = @ptrCast(row + i);
                ptr.* = over(ptr.*, @splat(color), opacity);
            }
            while (i < w) : (i += 1) row[i] = over(@splat(row[i]), @splat(color), opacity)[0];
        }
    }
}
