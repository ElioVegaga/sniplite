//
// draw.zig
//
// Anti-aliased 32bpp BGRA software rasterizer backed by SIMD span kernels.
//

const std = @import("std");
const types = @import("types.zig");
const pixel = @import("pixel.zig");

const Rect = types.Rect;

// Clip-bounded BGRA pixel drawing target.
pub const Surface = struct {
    pixels: [*]u32,
    background: ?*const Surface = null,
    stride: i32,
    origin_x: i32 = 0,
    origin_y: i32 = 0,
    clip: Rect,

    // Return a pointer to pixel (x, y) in surface world coordinates.
    pub inline fn pixel_ptr(self: *const Surface, x: i32, y: i32) [*]u32 {
        const row_offset: usize = @intCast(y - self.origin_y);
        const col_offset: usize = @intCast(x - self.origin_x);
        const stride_u: usize = @intCast(self.stride);
        return self.pixels + row_offset * stride_u + col_offset;
    }
};

// Reusable coverage row buffer for scanline rasterization without heap churn.
const MAX_SCAN_WIDTH = 8192;
const Vec4 = @Vector(4, f32);

// Convert to the integer scanline boundary directly on baseline x86,
// which would otherwise call floorf and ceilf in each span.
inline fn floor_i32(value: f32) i32 {
    const i: i32 = @intFromFloat(value);
    return i - @as(i32, @intFromBool(@as(f32, @floatFromInt(i)) > value));
}

inline fn ceil_i32(value: f32) i32 {
    return -floor_i32(-value);
}

inline fn splat(value: f32) Vec4 {
    return @splat(value);
}

inline fn centers(x: i32) Vec4 {
    return splat(@floatFromInt(x)) + Vec4{ 0.5, 1.5, 2.5, 3.5 };
}

inline fn unit(v: Vec4) Vec4 {
    const positive = @select(f32, v > splat(0), v, splat(0));
    return @select(f32, positive < splat(1), positive, splat(1));
}

inline fn coverage(v: Vec4) @Vector(4, u8) {
    return @intFromFloat(unit(v) * splat(255) + splat(0.5));
}

// Fill an opaque rectangle inside the surface clip.
pub fn fill_rect(surf: *const Surface, rect: Rect, color_rgb: u32) void {
    const r = rect.intersect(surf.clip);
    if (r.is_empty()) return;

    const bgra = pixel.color_to_bgra(color_rgb, 255);
    const width_u: usize = @intCast(r.right - r.left);
    var y: i32 = r.top;
    while (y < r.bottom) : (y += 1) {
        pixel.fill_solid_span(surf.pixel_ptr(r.left, y), width_u, bgra);
    }
}

// Fill a translucent rectangle with uniform alpha (0..255).
pub fn fill_rect_alpha(surf: *const Surface, rect: Rect, color_rgb: u32, alpha: u8) void {
    const r = rect.intersect(surf.clip);
    if (r.is_empty() or alpha == 0) return;

    const width_u: usize = @intCast(r.right - r.left);
    var y: i32 = r.top;
    while (y < r.bottom) : (y += 1) {
        pixel.blend_solid_span(surf.pixel_ptr(r.left, y), width_u, color_rgb, alpha);
    }
}

// Fill a rounded rectangle with anti-aliased corner coverage.
pub fn fill_rounded_rect(
    surf: *const Surface,
    rect: Rect,
    radius: f32,
    color_rgb: u32,
    alpha: u8,
) void {
    const r = rect.intersect(surf.clip);
    if (r.is_empty() or alpha == 0) return;

    const w: usize = @intCast(r.right - r.left);
    if (w > MAX_SCAN_WIDTH) return;

    const rad = @min(radius, @min(@as(f32, @floatFromInt(rect.width())) * 0.5, @as(f32, @floatFromInt(rect.height())) * 0.5));
    const left_f: f32 = @floatFromInt(rect.left);
    const top_f: f32 = @floatFromInt(rect.top);
    const right_f: f32 = @floatFromInt(rect.right);
    const bottom_f: f32 = @floatFromInt(rect.bottom);

    var mask_row: [MAX_SCAN_WIDTH]u8 = undefined;
    var y: i32 = r.top;
    while (y < r.bottom) : (y += 1) {
        const py: f32 = @as(f32, @floatFromInt(y)) + 0.5;
        const dy_top = top_f + rad - py;
        const dy_bot = py - (bottom_f - rad);
        const dy = @max(dy_top, @max(dy_bot, 0.0));

        if (dy == 0.0) {
            pixel.blend_solid_span(surf.pixel_ptr(r.left, y), w, color_rgb, alpha);
            continue;
        }

        var x: i32 = r.left;
        while (x < r.right) : (x += 1) {
            const px: f32 = @as(f32, @floatFromInt(x)) + 0.5;
            const dx_left = left_f + rad - px;
            const dx_right = px - (right_f - rad);
            const dx = @max(dx_left, @max(dx_right, 0.0));
            const dist = @sqrt(dx * dx + dy * dy) - rad;
            const cov = @min(@max(0.5 - dist, 0.0), 1.0);
            mask_row[@intCast(x - r.left)] = @intFromFloat(cov * 255.0 + 0.5);
        }
        pixel.blend_mask_span(surf.pixel_ptr(r.left, y), &mask_row, w, color_rgb, alpha);
    }
}

// Draw an inward rectangular border of thickness pixels.
pub fn draw_frame(surf: *const Surface, rect: Rect, thickness: i32, color_rgb: u32, alpha: u8) void {
    if (rect.is_empty() or thickness <= 0) return;
    const t = @min(thickness, @min(rect.width(), rect.height()));
    fill_rect_alpha(surf, .{ .left = rect.left, .top = rect.top, .right = rect.right, .bottom = rect.top + t }, color_rgb, alpha);
    fill_rect_alpha(surf, .{ .left = rect.left, .top = rect.bottom - t, .right = rect.right, .bottom = rect.bottom }, color_rgb, alpha);
    fill_rect_alpha(surf, .{ .left = rect.left, .top = rect.top + t, .right = rect.left + t, .bottom = rect.bottom - t }, color_rgb, alpha);
    fill_rect_alpha(surf, .{ .left = rect.right - t, .top = rect.top + t, .right = rect.right, .bottom = rect.bottom - t }, color_rgb, alpha);
}

// Compute shortest squared distance from point (px, py) to segment (x0, y0)-(x1, y1).
pub inline fn point_to_segment_dist_sq(px: f32, py: f32, x0: f32, y0: f32, x1: f32, y1: f32) f32 {
    const dx = x1 - x0;
    const dy = y1 - y0;
    const len_sq = dx * dx + dy * dy;
    if (len_sq <= 1e-6) {
        const vx = px - x0;
        const vy = py - y0;
        return vx * vx + vy * vy;
    }
    const t = @min(@max(((px - x0) * dx + (py - y0) * dy) / len_sq, 0.0), 1.0);
    const cx = x0 + t * dx - px;
    const cy = y0 + t * dy - py;
    return cx * cx + cy * cy;
}

// Draw an anti-aliased line segment with round caps.
pub fn draw_line(
    surf: *const Surface,
    x0: f32,
    y0: f32,
    x1: f32,
    y1: f32,
    stroke_width: f32,
    color_rgb: u32,
    alpha: u8,
) void {
    const pts = [_]f32{ x0, y0, x1, y1 };
    draw_polyline(surf, &pts, stroke_width, color_rgb, alpha, false);
}

// Draw an anti-aliased polyline with optional multiply blend (for highlighters).
pub fn draw_polyline(
    surf: *const Surface,
    xy: []const f32,
    stroke_width: f32,
    color_rgb: u32,
    alpha: u8,
    multiply: bool,
) void {
    const point_count = xy.len / 2;
    if (point_count == 0 or alpha == 0) return;

    const half_w = @max(stroke_width * 0.5, 0.5);
    const pad = half_w + 1.5;

    var min_x: f32 = xy[0];
    var max_x: f32 = xy[0];
    var min_y: f32 = xy[1];
    var max_y: f32 = xy[1];
    var idx: usize = 1;
    while (idx < point_count) : (idx += 1) {
        const px = xy[idx * 2];
        const py = xy[idx * 2 + 1];
        min_x = @min(min_x, px);
        max_x = @max(max_x, px);
        min_y = @min(min_y, py);
        max_y = @max(max_y, py);
    }

    const bounds = (Rect{
        .left = @intFromFloat(@floor(min_x - pad)),
        .top = @intFromFloat(@floor(min_y - pad)),
        .right = @intFromFloat(@ceil(max_x + pad)),
        .bottom = @intFromFloat(@ceil(max_y + pad)),
    }).intersect(surf.clip);
    if (bounds.is_empty()) return;

    const span_w: usize = @intCast(bounds.right - bounds.left);
    if (span_w > MAX_SCAN_WIDTH) return;

    // A final vector may straddle the end of a segment by three bytes.
    var mask_row: [MAX_SCAN_WIDTH + 3]u8 = undefined;
    const segment_count = @max(1, point_count - 1);
    const delta: usize = if (point_count == 1) 0 else 2;
    // Bin contiguous segments into 64 vertical bands. One bit refers to a
    // group of adjacent segments, so scratch space is independent of path length.
    const rows = @divTrunc(bounds.height() + 63, 64);
    const group = (segment_count + 63) / 64;
    var bands: [64]u64 = @splat(0);
    for (0..segment_count) |i| {
        const ay = xy[i * 2 + 1];
        const by = xy[i * 2 + delta + 1];
        const top = @max(bounds.top, floor_i32((if (ay < by) ay else by) - pad));
        const bottom = @min(bounds.bottom, ceil_i32((if (ay > by) ay else by) + pad));
        if (bottom <= top) continue;
        const from: usize = @intCast(@divTrunc(top - bounds.top, rows));
        const to: usize = @intCast(@divTrunc(bottom - bounds.top - 1, rows) + 1);
        for (bands[from..to]) |*band| band.* |= @as(u64, 1) << @intCast(i / group);
    }
    @memset(mask_row[0 .. span_w + 3], 0);

    var y: i32 = bounds.top;
    while (y < bounds.bottom) : (y += 1) {
        const py: f32 = @as(f32, @floatFromInt(y)) + 0.5;
        var first = bounds.right;
        var end = bounds.left;

        var touched: u64 = 0;
        var groups = bands[@intCast(@divTrunc(y - bounds.top, rows))];
        while (groups != 0) : (groups &= groups - 1) {
            const start = @ctz(groups) * group;
            for (start..@min(start + group, segment_count)) |seg| {
                const ay = xy[seg * 2 + 1];
                const by = xy[seg * 2 + delta + 1];
                if ((py < ay - pad and py < by - pad) or (py > ay + pad and py > by + pad)) continue;
                const ax = xy[seg * 2];
                const bx = xy[seg * 2 + delta];

                // Restrict a diagonal to its intersection with this scanline's
                // coverage band. Long strokes no longer visit their entire box.
                var left = if (ax < bx) ax else bx;
                var right = if (ax > bx) ax else bx;
                if (@abs(by - ay) > 2 * pad) {
                    const slope = (bx - ax) / (by - ay);
                    const center = ax + (py - ay) * slope;
                    const extent = @abs(slope) * pad;
                    if (center - extent > left) left = center - extent;
                    if (center + extent < right) right = center + extent;
                }
                const seg_left = @max(bounds.left, floor_i32(left - pad));
                const seg_right = @min(bounds.right, ceil_i32(right + pad));
                if (seg_left >= seg_right) continue;
                first = @min(first, seg_left);
                end = @max(end, seg_right);
                const lo: u6 = @intCast(@as(usize, @intCast(seg_left - bounds.left)) / 128);
                const hi: u6 = @intCast(@as(usize, @intCast(seg_right - 1 - bounds.left)) / 128);
                touched |= (~@as(u64, 0) << lo) & (~@as(u64, 0) >> (63 - hi));

                const dx = bx - ax;
                const dy = by - ay;
                const len_sq = dx * dx + dy * dy;
                var px = centers(seg_left);
                var x = seg_left;
                while (x < seg_right) : (x += 4) {
                    const dot = (px - splat(ax)) * splat(dx) + splat((py - ay) * dy);
                    const t = if (len_sq <= 1e-6) splat(0) else unit(dot / splat(len_sq));
                    const vx = splat(ax) + t * splat(dx) - px;
                    const vy = splat(ay) + t * splat(dy) - splat(py);
                    const cov = coverage(splat(half_w + 0.5) - @sqrt(vx * vx + vy * vy));
                    const col: usize = @intCast(x - bounds.left);
                    const prev: @Vector(4, u8) = mask_row[col..][0..4].*;
                    const valid = px < splat(@floatFromInt(seg_right));
                    px += splat(4);
                    mask_row[col..][0..4].* = @max(prev, @select(u8, valid, cov, @as(@Vector(4, u8), @splat(0))));
                }
            }
        }

        // Blend overlap once. Skip empty 128-pixel tiles between disjoint
        // sections of a path, and clear only the coverage bytes we touched.
        while (touched != 0) : (touched &= touched - 1) {
            const tile = bounds.left + @as(i32, @ctz(touched)) * 128;
            const l = @max(tile, first);
            const r = @min(tile + 128, end);
            const mask = mask_row[@intCast(l - bounds.left)..@intCast(r - bounds.left)];
            const dst = surf.pixel_ptr(l, y);
            if (multiply) {
                const bg = if (surf.background) |image| image.pixel_ptr(l, y) else null;
                pixel.blend_multiply_mask_span(dst, mask.ptr, mask.len, color_rgb, alpha, bg);
            } else {
                pixel.blend_mask_span(dst, mask.ptr, mask.len, color_rgb, alpha);
            }
            @memset(mask, 0);
        }
    }
}

// Draw an anti-aliased ellipse outline.
pub fn draw_ellipse(
    surf: *const Surface,
    cx: f32,
    cy: f32,
    rx: f32,
    ry: f32,
    stroke_width: f32,
    color_rgb: u32,
    alpha: u8,
) void {
    if (rx <= 0.5 or ry <= 0.5 or alpha == 0) return;

    const half_w = @max(stroke_width * 0.5, 0.5);
    const pad = half_w + 1.5;
    const bounds = (Rect{
        .left = @intFromFloat(@floor(cx - rx - pad)),
        .top = @intFromFloat(@floor(cy - ry - pad)),
        .right = @intFromFloat(@ceil(cx + rx + pad)),
        .bottom = @intFromFloat(@ceil(cy + ry + pad)),
    }).intersect(surf.clip);
    if (bounds.is_empty()) return;

    const inv_rx2 = 1.0 / (rx * rx);
    const inv_ry2 = 1.0 / (ry * ry);
    // Solve (t - m)^2 <= pad^2 * (4*t/rx^2 + gy^2), t = dx^2/rx^2.
    // The two roots bound the visible ring. Keep the wider pad for rounding
    // and evaluate the original coverage only inside those spans.
    const q = 2 * pad * pad * inv_rx2;
    var mask_row: [256]u8 = undefined;

    var y: i32 = bounds.top;
    while (y < bounds.bottom) : (y += 1) {
        const dy = (@as(f32, @floatFromInt(y)) + 0.5) - cy;
        const dy2_term = dy * dy * inv_ry2;
        const gy = 2.0 * dy * inv_ry2;
        const m = 1.0 - dy2_term;
        const delta = @sqrt(@max(0, q * (q + 2 * m) + pad * pad * gy * gy));
        const extent = rx * @sqrt(@max(0, m + q + delta)) + 1;
        const outer = if (extent < rx + pad) extent else rx + pad;
        const inner = @max(0, rx * @sqrt(@max(0, m + q - delta)) - 1);
        const left = @max(bounds.left, floor_i32(cx - outer));
        const right = @min(bounds.right, ceil_i32(cx + outer));
        const gap_left: i32 = ceil_i32(cx - inner);
        const gap_right: i32 = floor_i32(cx + inner);
        var begin = left;
        while (begin < right) {
            if (begin >= gap_left and begin < gap_right) {
                begin = gap_right;
                continue;
            }
            const edge = if (begin < gap_left and gap_left < gap_right) @min(gap_left, right) else right;
            const end = @min(edge, begin + @as(i32, mask_row.len));
            var px = centers(begin);
            var x = begin;
            while (x < end) : (x += 4) {
                const dx = px - splat(cx);
                px += splat(4);
                const f = dx * dx * splat(inv_rx2) + splat(dy2_term) - splat(1);
                const gx = splat(2) * dx * splat(inv_rx2);
                const grad = @sqrt(gx * gx + splat(gy * gy));
                const dist = @select(f32, grad > splat(1e-6), @abs(f) / grad, splat(half_w + 2));
                const col: usize = @intCast(x - begin);
                mask_row[col..][0..4].* = coverage(splat(half_w + 0.5) - dist);
            }
            pixel.blend_mask_span(surf.pixel_ptr(begin, y), &mask_row, @intCast(end - begin), color_rgb, alpha);
            begin = end;
        }
    }
}

// Draw a filled anti-aliased circle (disc).
pub fn draw_disc(
    surf: *const Surface,
    cx: f32,
    cy: f32,
    radius: f32,
    color_rgb: u32,
    alpha: u8,
) void {
    if (radius <= 0.0 or alpha == 0) return;

    const pad = radius + 1.5;
    const bounds = (Rect{
        .left = @intFromFloat(@floor(cx - pad)),
        .top = @intFromFloat(@floor(cy - pad)),
        .right = @intFromFloat(@ceil(cx + pad)),
        .bottom = @intFromFloat(@ceil(cy + pad)),
    }).intersect(surf.clip);
    if (bounds.is_empty()) return;

    const span_w: usize = @intCast(bounds.right - bounds.left);
    if (span_w > MAX_SCAN_WIDTH) return;

    var mask_row: [MAX_SCAN_WIDTH]u8 = undefined;
    var y: i32 = bounds.top;
    while (y < bounds.bottom) : (y += 1) {
        const dy = (@as(f32, @floatFromInt(y)) + 0.5) - cy;
        const dy2 = dy * dy;
        var x: i32 = bounds.left;
        while (x < bounds.right) : (x += 1) {
            const dx = (@as(f32, @floatFromInt(x)) + 0.5) - cx;
            const dist = @sqrt(dx * dx + dy2) - radius;
            const cov = @min(@max(0.5 - dist, 0.0), 1.0);
            mask_row[@intCast(x - bounds.left)] = @intFromFloat(cov * 255.0 + 0.5);
        }
        pixel.blend_mask_span(surf.pixel_ptr(bounds.left, y), &mask_row, span_w, color_rgb, alpha);
    }
}

// Draw a filled anti-aliased convex polygon using signed edge half-planes.
pub fn draw_convex_polygon(
    surf: *const Surface,
    xy: []const f32,
    color_rgb: u32,
    alpha: u8,
) void {
    const n = xy.len / 2;
    if (n < 3 or alpha == 0) return;

    var min_x: f32 = xy[0];
    var max_x: f32 = xy[0];
    var min_y: f32 = xy[1];
    var max_y: f32 = xy[1];
    var area2: f32 = 0.0;

    for (0..n) |i| {
        const j = (i + 1) % n;
        const ax = xy[i * 2];
        const ay = xy[i * 2 + 1];
        const bx = xy[j * 2];
        const by = xy[j * 2 + 1];
        min_x = @min(min_x, ax);
        max_x = @max(max_x, ax);
        min_y = @min(min_y, ay);
        max_y = @max(max_y, ay);
        area2 += ax * by - bx * ay;
    }
    if (@abs(area2) < 1e-4) return;
    const winding: f32 = if (area2 > 0.0) 1.0 else -1.0;

    const bounds = (Rect{
        .left = @intFromFloat(@floor(min_x - 1.0)),
        .top = @intFromFloat(@floor(min_y - 1.0)),
        .right = @intFromFloat(@ceil(max_x + 1.0)),
        .bottom = @intFromFloat(@ceil(max_y + 1.0)),
    }).intersect(surf.clip);
    if (bounds.is_empty()) return;

    const span_w: usize = @intCast(bounds.right - bounds.left);
    if (span_w > MAX_SCAN_WIDTH) return;

    // Precompute normalized inward edge normals (up to 16 vertices).
    if (n > 16) return;
    var nx: [16]f32 = undefined;
    var ny: [16]f32 = undefined;
    var nd: [16]f32 = undefined;
    for (0..n) |i| {
        const j = (i + 1) % n;
        const ex = xy[j * 2] - xy[i * 2];
        const ey = xy[j * 2 + 1] - xy[i * 2 + 1];
        const len = @sqrt(ex * ex + ey * ey);
        const inv = if (len > 1e-6) winding / len else 0.0;
        nx[i] = -ey * inv;
        ny[i] = ex * inv;
        nd[i] = -(nx[i] * xy[i * 2] + ny[i] * xy[i * 2 + 1]);
    }

    var mask_row: [MAX_SCAN_WIDTH]u8 = undefined;
    var y: i32 = bounds.top;
    while (y < bounds.bottom) : (y += 1) {
        const py: f32 = @as(f32, @floatFromInt(y)) + 0.5;
        var x: i32 = bounds.left;
        while (x < bounds.right) : (x += 1) {
            const px: f32 = @as(f32, @floatFromInt(x)) + 0.5;
            var min_dist: f32 = 1e9;
            for (0..n) |i| {
                const dist = nx[i] * px + ny[i] * py + nd[i];
                min_dist = @min(min_dist, dist);
            }
            const cov = @min(@max(min_dist + 0.5, 0.0), 1.0);
            mask_row[@intCast(x - bounds.left)] = @intFromFloat(cov * 255.0 + 0.5);
        }
        pixel.blend_mask_span(surf.pixel_ptr(bounds.left, y), &mask_row, span_w, color_rgb, alpha);
    }
}

// Draw an arrow in either tapered (style 0) or uniform-shaft (style 1) form.
pub fn draw_arrow(
    surf: *const Surface,
    x0: f32,
    y0: f32,
    x1: f32,
    y1: f32,
    stroke_width: f32,
    color_rgb: u32,
    alpha: u8,
    uniform_shaft: bool,
    pattern: u8,
) void {
    const dx = x1 - x0;
    const dy = y1 - y0;
    const len = @sqrt(dx * dx + dy * dy);
    if (len < 1.0) return;

    const ux = dx / len;
    const uy = dy / len;
    const px = -uy;
    const py = ux;

    const head_len = @min(len * 0.45, @max(stroke_width * 4.5, 16.0));
    const head_half_w = head_len * 0.46;
    const base_x = x1 - ux * head_len;
    const base_y = y1 - uy * head_len;
    const notch_x = x1 - ux * (head_len * 0.76);
    const notch_y = y1 - uy * (head_len * 0.76);

    if (pattern != 0) {
        const tail = if (uniform_shaft) stroke_width else @max(1, stroke_width * 0.55);
        patterned_line(surf, x0, y0, notch_x, notch_y, tail, stroke_width, color_rgb, alpha, pattern);
    } else if (uniform_shaft) {
        draw_line(surf, x0, y0, notch_x + ux * 1.5, notch_y + uy * 1.5, stroke_width, color_rgb, alpha);
    } else {
        const tail_hw = @max(stroke_width * 0.28, 0.9);
        const neck_hw = @max(stroke_width * 0.78, 2.4);
        const shaft = [_]f32{
            x0 + px * tail_hw,                 y0 + py * tail_hw,
            notch_x + ux * 1.5 + px * neck_hw, notch_y + uy * 1.5 + py * neck_hw,
            notch_x + ux * 1.5 - px * neck_hw, notch_y + uy * 1.5 - py * neck_hw,
            x0 - px * tail_hw,                 y0 - py * tail_hw,
        };
        draw_convex_polygon(surf, &shaft, color_rgb, alpha);
    }

    // Draw the arrowhead as two convex half-triangles so the concave notch renders crisply.
    const tri_left = [_]f32{
        x1,                        y1,
        base_x + px * head_half_w, base_y + py * head_half_w,
        notch_x,                   notch_y,
    };
    const tri_right = [_]f32{
        x1,                        y1,
        notch_x,                   notch_y,
        base_x - px * head_half_w, base_y - py * head_half_w,
    };
    draw_convex_polygon(surf, &tri_left, color_rgb, alpha);
    draw_convex_polygon(surf, &tri_right, color_rgb, alpha);
}

// Pixelate rect on dst using average block colors sampled from src.
pub fn draw_mosaic(dst: *const Surface, src: *const Surface, area: Rect, block_size: i32) void {
    const r = area.intersect(dst.clip).intersect(src.clip);
    if (r.is_empty()) return;

    const block = @max(block_size, 2);
    var by: i32 = @divFloor(r.top, block) * block;
    while (by < r.bottom) : (by += block) {
        const y0 = @max(by, r.top);
        const y1 = @min(by + block, r.bottom);
        var bx: i32 = @divFloor(r.left, block) * block;
        while (bx < r.right) : (bx += block) {
            const x0 = @max(bx, r.left);
            const x1 = @min(bx + block, r.right);

            var sum_b: u32 = 0;
            var sum_g: u32 = 0;
            var sum_r: u32 = 0;
            var count: u32 = 0;
            var sy: i32 = y0;
            while (sy < y1) : (sy += 1) {
                const row = src.pixel_ptr(x0, sy);
                var sx: usize = 0;
                const span: usize = @intCast(x1 - x0);
                while (sx < span) : (sx += 1) {
                    const px = row[sx];
                    sum_b += px & 0xFF;
                    sum_g += (px >> 8) & 0xFF;
                    sum_r += (px >> 16) & 0xFF;
                    count += 1;
                }
            }
            if (count == 0) continue;

            const avg = pixel.pack_bgra(
                @intCast(sum_r / count),
                @intCast(sum_g / count),
                @intCast(sum_b / count),
                255,
            );
            const span_u: usize = @intCast(x1 - x0);
            var dy: i32 = y0;
            while (dy < y1) : (dy += 1) {
                pixel.fill_solid_span(dst.pixel_ptr(x0, dy), span_u, avg);
            }
        }
    }
}

// Fill area with deterministic grayscale random mosaic blocks tied to seed.
pub fn draw_random_mosaic(dst: *const Surface, area: Rect, block_size: i32, seed: u32) void {
    const r = area.intersect(dst.clip);
    if (r.is_empty()) return;

    const block: u32 = @intCast(@max(block_size, 2));
    var y: i32 = r.top;
    while (y < r.bottom) {
        const dy: u32 = @intCast(y - area.top);
        const row_idx = dy / block;
        const rem_h: i32 = @intCast(block - (dy % block));
        const step_h = @min(rem_h, r.bottom - y);

        var x: i32 = r.left;
        const first_line = dst.pixel_ptr(r.left, y);
        while (x < r.right) {
            const dx: u32 = @intCast(x - area.left);
            const col_idx = dx / block;
            const rem_w: i32 = @intCast(block - (dx % block));
            const step_w = @min(rem_w, r.right - x);

            var h: u32 = (row_idx *% 0x9E3779B9 +% col_idx *% 0x85EBCA6B) *% (2 *% seed +% 1);
            h ^= h >> 16;
            h *%= 0x7FEB352D;
            h ^= h >> 15;
            h *%= 0x846CA68B;
            const tone: u32 = ((h >> 25) +% seed *% 73) & 127;
            const px_val: u32 = 0xFF000000 | ((64 + tone) * 0x010101);

            const col_off: usize = @intCast(x - r.left);
            pixel.fill_solid_span(first_line + col_off, @intCast(step_w), px_val);
            x += step_w;
        }

        // Replicate the completed block row downwards using fast memcpy.
        const row_pixels: usize = @intCast(r.right - r.left);
        var dup: i32 = 1;
        while (dup < step_h) : (dup += 1) {
            const dst_line = dst.pixel_ptr(r.left, y + dup);
            @memcpy(dst_line[0..row_pixels], first_line[0..row_pixels]);
        }
        y += step_h;
    }
}

// Blit an 8-bit OS-rasterized glyph alpha mask onto the surface using SIMD blend.
pub fn draw_alpha_mask(
    surf: *const Surface,
    x: i32,
    y: i32,
    alpha_buf: [*]const u8,
    width: i32,
    height: i32,
    stride_bytes: i32,
    color_rgb: u32,
    alpha: u8,
) void {
    const area = (Rect{ .left = x, .top = y, .right = x + width, .bottom = y + height }).intersect(surf.clip);
    if (area.is_empty() or alpha == 0) return;

    const span_w: usize = @intCast(area.right - area.left);
    const src_x_off: usize = @intCast(area.left - x);
    const stride_u: usize = @intCast(stride_bytes);

    var row: i32 = area.top;
    while (row < area.bottom) : (row += 1) {
        const src_y: usize = @intCast(row - y);
        const mask_ptr = alpha_buf + src_y * stride_u + src_x_off;
        pixel.blend_mask_span(surf.pixel_ptr(area.left, row), mask_ptr, span_w, color_rgb, alpha);
    }
}

// Draw a solid (0), dashed (1), or dotted (2) anti-aliased line segment.
pub fn draw_styled_line(
    surf: *const Surface,
    x0: f32,
    y0: f32,
    x1: f32,
    y1: f32,
    stroke_width: f32,
    color_rgb: u32,
    alpha: u8,
    style: u8,
) void {
    if (style == 0) {
        draw_line(surf, x0, y0, x1, y1, stroke_width, color_rgb, alpha);
        return;
    }
    patterned_line(surf, x0, y0, x1, y1, stroke_width, stroke_width, color_rgb, alpha, style);
}

// Distribute an integral number of intervals between the endpoints. A tapered
// arrow interpolates its pen width along the same path as the toolbar preview.
pub fn patterned_line(surf: *const Surface, x0: f32, y0: f32, x1: f32, y1: f32, w0: f32, w1: f32, color: u32, alpha: u8, style: u8) void {
    const dx = x1 - x0;
    const dy = y1 - y0;
    const length = @sqrt(dx * dx + dy * dy);
    const width = @max(w0, w1);
    const dotted = style == 2;
    const spacing = if (dotted) @max(3, width * 2.5) else @max(8, width * 6);
    const count: usize = @intFromFloat(@round(length / spacing));
    if (count == 0) {
        if (dotted) draw_disc(surf, (x0 + x1) * 0.5, (y0 + y1) * 0.5, width * 0.5, color, alpha) else draw_line(surf, x0, y0, x1, y1, width, color, alpha);
        return;
    }
    const step = 1 / @as(f32, @floatFromInt(count));
    for (0..count + 1) |i| {
        const t = @as(f32, @floatFromInt(i)) * step;
        const pen = w0 + (w1 - w0) * t;
        if (dotted) {
            draw_disc(surf, x0 + dx * t, y0 + dy * t, pen * 0.5, color, alpha);
        } else {
            const a = @max(0, t - step * 0.25);
            const b = @min(1, t + step * 0.25);
            draw_line(surf, x0 + dx * a, y0 + dy * a, x0 + dx * b, y0 + dy * b, pen, color, alpha);
        }
    }
}

// Fill an anti-aliased solid ellipse (used for solid and bordered-fill ellipses).
pub fn fill_ellipse(
    surf: *const Surface,
    cx: f32,
    cy: f32,
    rx: f32,
    ry: f32,
    color_rgb: u32,
    alpha: u8,
) void {
    if (rx <= 0.5 or ry <= 0.5 or alpha == 0) return;

    const bounds = (Rect{
        .left = @intFromFloat(@floor(cx - rx - 1.5)),
        .top = @intFromFloat(@floor(cy - ry - 1.5)),
        .right = @intFromFloat(@ceil(cx + rx + 1.5)),
        .bottom = @intFromFloat(@ceil(cy + ry + 1.5)),
    }).intersect(surf.clip);
    if (bounds.is_empty()) return;

    const span_w: usize = @intCast(bounds.right - bounds.left);
    if (span_w > MAX_SCAN_WIDTH) return;

    const inv_rx2 = 1.0 / (rx * rx);
    const inv_ry2 = 1.0 / (ry * ry);
    var mask_row: [MAX_SCAN_WIDTH]u8 = undefined;

    var y: i32 = bounds.top;
    while (y < bounds.bottom) : (y += 1) {
        const dy = (@as(f32, @floatFromInt(y)) + 0.5) - cy;
        const dy2_term = dy * dy * inv_ry2;
        const gy = 2.0 * dy * inv_ry2;

        var x: i32 = bounds.left;
        while (x < bounds.right) : (x += 1) {
            const dx = (@as(f32, @floatFromInt(x)) + 0.5) - cx;
            const f = dx * dx * inv_rx2 + dy2_term - 1.0;
            const gx = 2.0 * dx * inv_rx2;
            const grad = @sqrt(gx * gx + gy * gy);
            const signed_dist = if (grad > 1e-6) f / grad else 2.0;
            const cov = @min(@max(0.5 - signed_dist, 0.0), 1.0);
            mask_row[@intCast(x - bounds.left)] = @intFromFloat(cov * 255.0 + 0.5);
        }
        pixel.blend_mask_span(surf.pixel_ptr(bounds.left, y), &mask_row, span_w, color_rgb, alpha);
    }
}

// Compute the 10 alternating outer/inner vertices of a 5-pointed star inside rect.
pub fn star_vertices(area: Rect, out_xy: *[20]f32) void {
    const cx = @as(f32, @floatFromInt(area.left + area.right)) * 0.5;
    const cy = @as(f32, @floatFromInt(area.top + area.bottom)) * 0.5;
    const rx = @as(f32, @floatFromInt(area.width())) * 0.5;
    const ry = @as(f32, @floatFromInt(area.height())) * 0.5;
    const inner_ratio: f32 = 0.38196602;

    for (0..10) |i| {
        const angle: f32 = -std.math.pi * 0.5 + @as(f32, @floatFromInt(i)) * (std.math.pi / 5.0);
        const scale: f32 = if ((i & 1) == 0) 1.0 else inner_ratio;
        out_xy[i * 2] = cx + @cos(angle) * rx * scale;
        out_xy[i * 2 + 1] = cy + @sin(angle) * ry * scale;
    }
}

// Point-in-polygon even-odd ray test for a 10-vertex star outline.
fn point_in_poly10(verts: *const [20]f32, px: f32, py: f32) bool {
    var inside = false;
    var j: usize = 9;
    for (0..10) |i| {
        const xi = verts[i * 2];
        const yi = verts[i * 2 + 1];
        const xj = verts[j * 2];
        const yj = verts[j * 2 + 1];
        if ((yi > py) != (yj > py)) {
            const x_int = xi + (py - yi) * (xj - xi) / (yj - yi);
            if (px < x_int) inside = !inside;
        }
        j = i;
    }
    return inside;
}

// Draw a 5-pointed star supporting outline (0), solid fill (1), and bordered fill (2).
pub fn draw_star(
    surf: *const Surface,
    area: Rect,
    stroke_width: f32,
    fill_color: u32,
    stroke_color: u32,
    alpha: u8,
    fill_mode: u8,
) void {
    if (area.width() < 4 or area.height() < 4 or alpha == 0) return;
    var verts: [20]f32 = undefined;
    star_vertices(area, &verts);

    if (fill_mode == 1 or fill_mode == 2) {
        // Single-pass 4x4 supersampled even-odd polygon fill (zero internal triangle seams).
        const bounds = (Rect{ .left = area.left - 1, .top = area.top - 1, .right = area.right + 1, .bottom = area.bottom + 1 }).intersect(surf.clip);
        if (!bounds.is_empty()) {
            var cov_buf: [MAX_SCAN_WIDTH]u8 = undefined;
            const span_w: usize = @min(@as(usize, @intCast(bounds.right - bounds.left)), MAX_SCAN_WIDTH);
            const sub = [_]f32{ 0.125, 0.375, 0.625, 0.875 };

            var y: i32 = bounds.top;
            while (y < bounds.bottom) : (y += 1) {
                const yf: f32 = @floatFromInt(y);
                for (0..span_w) |i| {
                    const xf: f32 = @floatFromInt(bounds.left + @as(i32, @intCast(i)));
                    var hits: u32 = 0;
                    for (sub) |sy| {
                        for (sub) |sx| {
                            if (point_in_poly10(&verts, xf + sx, yf + sy)) hits += 1;
                        }
                    }
                    cov_buf[i] = @intCast((hits * 255 + 8) >> 4);
                }
                pixel.blend_mask_span(surf.pixel_ptr(bounds.left, y), &cov_buf, span_w, fill_color, alpha);
            }
        }
    }

    if (fill_mode == 0 or fill_mode == 2) {
        var closed: [22]f32 = undefined;
        @memcpy(closed[0..20], &verts);
        closed[20] = verts[0];
        closed[21] = verts[1];
        draw_polyline(surf, &closed, stroke_width, stroke_color, alpha, false);
    }
}

// The destination is an overlay or a separate export image. Always sample
// the frozen original and advance an integer phase instead of dividing per pixel.
pub fn draw_lens(dst: *const Surface, src: *const Surface, sample: Rect, display: Rect, border: i32, color: u32) void {
    if (sample.is_empty() or !sample.intersect(src.clip).equals(sample)) return;
    draw_frame(dst, sample, border, color, 255);
    const clip = display.intersect(dst.clip);
    if (clip.is_empty()) return;
    const first = (clip.left - display.left) * sample.width();
    var y = clip.top;
    while (y < clip.bottom) : (y += 1) {
        const sy = sample.top + @divTrunc((y - display.top) * sample.height(), display.height());
        const in = src.pixel_ptr(sample.left, sy);
        const out = dst.pixel_ptr(clip.left, y);
        var x: usize = @intCast(@divTrunc(first, display.width()));
        var phase = @mod(first, display.width());
        for (0..@intCast(clip.width())) |i| {
            out[i] = in[x] | 0xff000000;
            phase += sample.width();
            if (phase >= display.width()) {
                x += 1;
                phase -= display.width();
            }
        }
    }
    draw_frame(dst, display, border, color, 255);
}

// Dim all pixels inside surface clip except the bright spotlight hole rectangles.
pub fn draw_spotlight(surf: *const Surface, holes: []const Rect) void {
    const c = surf.clip;
    if (c.is_empty()) return;

    var y: i32 = c.top;
    while (y < c.bottom) : (y += 1) {
        // Compute dimmed spans on scanline y by cutting out active holes.
        var intervals: [32][2]i32 = undefined;
        var count: usize = 1;
        intervals[0] = .{ c.left, c.right };

        for (holes) |h| {
            if (y < h.top or y >= h.bottom or h.is_empty()) continue;
            var next: [32][2]i32 = undefined;
            var next_count: usize = 0;
            for (0..count) |i| {
                const a = intervals[i][0];
                const b = intervals[i][1];
                if (h.right <= a or h.left >= b) {
                    if (next_count < next.len) {
                        next[next_count] = .{ a, b };
                        next_count += 1;
                    }
                } else {
                    if (h.left > a and next_count < next.len) {
                        next[next_count] = .{ a, h.left };
                        next_count += 1;
                    }
                    if (h.right < b and next_count < next.len) {
                        next[next_count] = .{ h.right, b };
                        next_count += 1;
                    }
                }
            }
            count = next_count;
            @memcpy(intervals[0..count], next[0..count]);
            if (count == 0) break;
        }

        for (0..count) |i| {
            const x0 = intervals[i][0];
            const x1 = intervals[i][1];
            if (x1 > x0) {
                const row_ptr = surf.pixel_ptr(x0, y);
                pixel.blend_solid_span(row_ptr, @intCast(x1 - x0), 0x000000, 128);
            }
        }
    }
}
