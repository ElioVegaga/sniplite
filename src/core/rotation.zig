//
// rotation.zig
//
// A selection is a rectangle in output coordinates. The desktop and all
// annotations stay fixed. Only the final crop samples the original image.
//

const std = @import("std");
const types = @import("types.zig");
const draw = @import("draw.zig");
const pixel = @import("pixel.zig");
const Rect = types.Rect;
const Point = types.Point;
const tau = std.math.tau;
const quarter = std.math.pi / 2.0;

fn f(x: i32) f32 {
    return @floatFromInt(x);
}

fn rounded(x: f32) i32 {
    return @intFromFloat(@round(x));
}

pub const Rotation = struct {
    radians: f32 = 0,
    c: f32 = 1,
    s: f32 = 0,

    pub fn from_angle(raw: f32, mods: u32) Rotation {
        var a = @mod(raw + std.math.pi, tau) - std.math.pi;
        const q = @round(a / quarter);
        if (mods & types.MOD_SHIFT != 0) a = @round(a / (quarter / 2.0)) * (quarter / 2.0);
        if (@abs(a - q * quarter) <= (if (mods & types.MOD_ALT == 0) @as(f32, std.math.pi / 36.0) else 0.000001)) {
            if (q == 0) return .{};
            if (@abs(q) == 2) return .{ .radians = std.math.pi, .c = -1, .s = 0 };
            return .{ .radians = q * quarter, .c = 0, .s = q };
        }
        return .{ .radians = a, .c = @cos(a), .s = @sin(a) };
    }

    pub fn angle(rect: Rect, pt: Point) f32 {
        return std.math.atan2(f(2 * pt.y - rect.top - rect.bottom), f(2 * pt.x - rect.left - rect.right));
    }

    pub fn inverse(self: Rotation, delta: Point) Point {
        return .{ .x = rounded(self.c * f(delta.x) + self.s * f(delta.y)), .y = rounded(-self.s * f(delta.x) + self.c * f(delta.y)) };
    }

    pub fn map(self: Rotation, rect: Rect, pt: Point, invert: bool) Point {
        if (self.radians == 0) return pt;
        const cx = f(rect.left + rect.right) * 0.5;
        const cy = f(rect.top + rect.bottom) * 0.5;
        const x = f(pt.x) - cx;
        const y = f(pt.y) - cy;
        const s = if (invert) -self.s else self.s;
        return .{ .x = rounded(cx + x * self.c - y * s), .y = rounded(cy + x * s + y * self.c) };
    }

    pub fn corners(self: Rotation, rect: Rect) [4]Point {
        return .{
            self.map(rect, .{ .x = rect.left, .y = rect.top }, false),
            self.map(rect, .{ .x = rect.right, .y = rect.top }, false),
            self.map(rect, .{ .x = rect.right, .y = rect.bottom }, false),
            self.map(rect, .{ .x = rect.left, .y = rect.bottom }, false),
        };
    }

    pub fn bounds(self: Rotation, rect: Rect, full: Rect) Rect {
        if (self.radians == 0) return rect.intersect(full);
        const dx = @abs(self.c) * f(rect.width()) + @abs(self.s) * f(rect.height());
        const dy = @abs(self.s) * f(rect.width()) + @abs(self.c) * f(rect.height());
        const cx = f(rect.left + rect.right);
        const cy = f(rect.top + rect.bottom);
        const r = Rect{
            .left = @intFromFloat(@floor((cx - dx) * 0.5)),
            .top = @intFromFloat(@floor((cy - dy) * 0.5)),
            .right = @intFromFloat(@ceil((cx + dx) * 0.5)),
            .bottom = @intFromFloat(@ceil((cy + dy) * 0.5)),
        };
        return r.intersect(full);
    }

    // Sample centers, snapping quarter turns to exact integer texels.
    pub fn sample(self: Rotation, rect: Rect, area: Rect, x: i32, y: i32) Sample {
        const dx = f(2 * x + 1 - rect.width()) * 0.5;
        const dy = f(2 * y + 1 - rect.height()) * 0.5;
        return self.sample_at(rect, area, dx, dy);
    }

    inline fn sample_at(self: Rotation, rect: Rect, area: Rect, dx: f32, dy: f32) Sample {
        const sx = f(rect.left + rect.right - 1) * 0.5 + self.c * dx - self.s * dy;
        const sy = f(rect.top + rect.bottom - 1) * 0.5 + self.s * dx + self.c * dy;
        if (self.s == 0 or self.c == 0) {
            // Quarter turns hit integral or half-integral coordinates exactly.
            const x0: i32 = @intFromFloat(sx + std.math.copysign(@as(f32, 0.5), sx));
            const y0: i32 = @intFromFloat(sy + std.math.copysign(@as(f32, 0.5), sy));
            return .{ .x = std.math.clamp(x0, area.left, area.right - 1) - area.left, .y = std.math.clamp(y0, area.top, area.bottom - 1) - area.top, .fx = 0, .fy = 0 };
        }
        const u = std.math.clamp(sx, f(area.left), f(area.right - 1));
        const v = std.math.clamp(sy, f(area.top), f(area.bottom - 1));
        const l: i32 = @intFromFloat(u);
        const t: i32 = @intFromFloat(v);
        return .{ .x = l - area.left, .y = t - area.top, .fx = u - f(l), .fy = v - f(t) };
    }

    pub fn crop(self: Rotation, rect: Rect, area: Rect, input: []const u32, output: []u32) void {
        self.crop_rows(rect, area, input, @intCast(area.width()), output);
    }

    pub fn crop_rows(self: Rotation, rect: Rect, area: Rect, input: []const u32, stride: usize, output: []u32) void {
        const w: usize = @intCast(rect.width());
        if (w == 0) return;
        const V = @Vector(4, f32);
        var pos: usize = 0;
        var y: i32 = 0;
        while (pos < output.len) : (y += 1) {
            const row = output[pos..][0..@min(w, output.len - pos)];
            const dy = f(2 * y + 1 - rect.height()) * 0.5;
            var dx = f(1 - rect.width()) * 0.5;
            for (row) |*dst| {
                const p = self.sample_at(rect, area, dx, dy);
                dx += 1;
                const a = p.indices(stride);
                if (p.fx == 0 and p.fy == 0) {
                    dst.* = input[a[0]];
                    continue;
                }
                // Bilinear interpolation applies the same weights to BGRA.
                var v: [4]V = undefined;
                inline for (0..4) |k| v[k] = @floatFromInt(@as(@Vector(4, u8), @bitCast(input[a[k]])));
                const top = v[0] + (v[1] - v[0]) * @as(V, @splat(p.fx));
                const bottom = v[2] + (v[3] - v[2]) * @as(V, @splat(p.fx));
                const rgba = top + (bottom - top) * @as(V, @splat(p.fy));
                // An exact half-step before rounding avoids four roundf calls
                // on SSE2-only targets, including values immediately below 0.5.
                const twice: @Vector(4, i32) = @intFromFloat(rgba + rgba);
                const bytes = (twice + @as(@Vector(4, i32), @splat(1))) >> @splat(1);
                dst.* = @bitCast(@as(@Vector(4, u8), @intCast(bytes)));
            }
            pos += row.len;
        }
    }
};

pub const Sample = struct {
    x: i32,
    y: i32,
    fx: f32,
    fy: f32,

    pub fn indices(p: Sample, stride: usize) [4]usize {
        const tl = @as(usize, @intCast(p.y)) * stride + @as(usize, @intCast(p.x));
        const tr = tl + @as(usize, @intFromBool(p.fx > 0));
        const dy = if (p.fy > 0) stride else 0;
        return .{ tl, tr, tl + dy, tr + dy };
    }

    pub fn interpolate(p: Sample, v: [4]f32) f32 {
        const t = v[0] + (v[1] - v[0]) * p.fx;
        const b = v[2] + (v[3] - v[2]) * p.fx;
        return t + (b - t) * p.fy;
    }
};

// Rotate the small premultiplied label independently of the selection pixels.
pub fn rotate_label(rot: Rotation, src: []const u32, w: i32, h: i32, dst: []u32, width: i32, height: i32) void {
    const stride: usize = @intCast(w);
    var y: i32 = 0;
    while (y < height) : (y += 1) {
        const dy = f(2 * y + 1 - height) * 0.5;
        var x: i32 = 0;
        while (x < width) : (x += 1) {
            const dx = f(2 * x + 1 - width) * 0.5;
            const sx = f(w - 1) * 0.5 + rot.c * dx + rot.s * dy;
            const sy = f(h - 1) * 0.5 - rot.s * dx + rot.c * dy;
            const out = &dst[@intCast(y * width + x)];
            if (sx < -1 or sy < -1 or sx >= f(w) or sy >= f(h)) {
                out.* = 0;
                continue;
            }
            const ix: i32 = @intFromFloat(@floor(sx));
            const iy: i32 = @intFromFloat(@floor(sy));
            var col: @Vector(4, f32) = @splat(0);
            const fx = sx - f(ix);
            const fy = sy - f(iy);
            inline for (0..4) |k| {
                const u = ix + @as(i32, k % 2);
                const v = iy + @as(i32, k / 2);
                if (u >= 0 and v >= 0 and u < w and v < h) {
                    const alpha = (if (k % 2 == 0) 1 - fx else fx) * (if (k < 2) 1 - fy else fy);
                    const px: @Vector(4, u8) = @bitCast(src[@as(usize, @intCast(v)) * stride + @as(usize, @intCast(u))]);
                    col += @as(@Vector(4, f32), @floatFromInt(px)) * @as(@Vector(4, f32), @splat(alpha));
                }
            }
            out.* = @bitCast(@as(@Vector(4, u8), @intFromFloat(@round(col))));
        }
    }
}

// Keep the exact pivot, including half-pixel centers of odd selections.
// The direction is transformed, never the rounded center of the bitmap.
pub const Compass = struct {
    frame: Rect,
    cx: f32,
    cy: f32,
    radius: f32,
    moving: bool,

    pub fn layout(rot: Rotation, sel: Rect, scale: f32, moving: bool) Compass {
        const least = f(@min(sel.width(), sel.height()));
        const r = @min(least * 0.45, if (moving) std.math.clamp(least * 0.24, 10 * scale, 24 * scale) else std.math.clamp(least * 0.16, 8 * scale, 14 * scale));
        const offset = if (moving) 0 else @max(0, f(sel.height()) * 0.5 - r - @round(6 * scale));
        const x = f(sel.left + sel.right) * 0.5 + offset * rot.s;
        const y = f(sel.top + sel.bottom) * 0.5 - offset * rot.c;
        const half: i32 = @intFromFloat(@ceil(r) + 2);
        const l = rounded(x) - half;
        const t = rounded(y) - half;
        return .{ .frame = .{ .left = l, .top = t, .right = l + 2 * half, .bottom = t + 2 * half }, .cx = x - f(l), .cy = y - f(t), .radius = r, .moving = moving };
    }

    pub fn paint(self: Compass, rot: Rotation, buf: []u32) void {
        const side = self.frame.width();
        const r = self.radius;
        const inv = 1 / r;
        const bg: f32 = if (self.moving) 0.65 else 0.53;
        const fg: f32 = if (self.moving) 0.96 else 0.88;
        var y: i32 = 0;
        while (y < side) : (y += 1) {
            const dy = f(y) + 0.5 - self.cy;
            var x: i32 = 0;
            while (x < side) : (x += 1) {
                const dx = f(x) + 0.5 - self.cx;
                const dist = @sqrt(dx * dx + dy * dy) - r;
                const u = @abs(dx * rot.c + dy * rot.s) * inv;
                const v = (dy * rot.c - dx * rot.s) * inv;
                const head = @max(u - (v + 0.48) * 0.92, -0.48 - v, v - 0.02);
                const shaft = @max(u - 0.15, -v, v - 0.46);
                const ring = std.math.clamp(1.4 - @abs(dist + 0.5), 0, 1) * 0.25;
                const ink = @min(1, std.math.clamp(0.5 - @min(head, shaft) * r, 0, 1) * fg + ring);
                const base = std.math.clamp(0.5 - dist, 0, 1) * bg * (1 - ink);
                const a: u32 = @intFromFloat((ink + base) * 255 + 0.5);
                const c: u32 = @intFromFloat(ink * 255 + base * 24 + 0.5);
                buf[@intCast(y * side + x)] = a << 24 | c * 0x010101;
            }
        }
    }
};

// Clip against four edges once per scanline. Interior pixels, including
// annotations, stay untouched. Read outside spans from the frozen capture.
pub fn shade(points: *const [4]Point, band: Rect, output: [*]u32, source: [*]const u32, pitch: usize, dst_pitch: usize, stroke: f32, color: u32) void {
    const width: usize = @intCast(band.width());
    var y = band.top;
    while (y < band.bottom) : (y += 1) {
        const dst = output + @as(usize, @intCast(y - band.top)) * dst_pitch;
        const src = source + @as(usize, @intCast(y)) * pitch + @as(usize, @intCast(band.left));
        var l = band.right;
        var r = band.left;
        for (points, 0..) |p, i| {
            const q = points[(i + 1) % 4];
            if ((p.y > y) == (q.y > y)) continue;
            const ix = p.x + rounded((f(y - p.y) + 0.5) * f(q.x - p.x) / f(q.y - p.y));
            l = @min(l, ix);
            r = @max(r, ix);
        }
        if (r <= band.left or l >= band.right or l >= r) {
            pixel.dim_row(dst, src, width);
        } else {
            if (l > band.left) pixel.dim_row(dst, src, @intCast(l - band.left));
            if (r < band.right) {
                const off: usize = @intCast(r - band.left);
                pixel.dim_row(dst + off, src + off, width - off);
            }
        }
    }
    const surf = draw.Surface{ .pixels = output, .stride = @intCast(dst_pitch), .origin_x = band.left, .origin_y = band.top, .clip = band };
    for (points, 0..) |p, i| {
        const q = points[(i + 1) % 4];
        draw.draw_line(&surf, f(p.x), f(p.y), f(q.x), f(q.y), stroke, color, 255);
    }
}
