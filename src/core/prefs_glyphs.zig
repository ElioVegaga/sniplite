//
// prefs_glyphs.zig
//
// Pixel-exact port of original sniplite's Preferences glyphs (24x24 geometric icons),
// 4x4 supersampled monochrome checkbox/radio marks, and clipped rounded-rect ink ripple.
//

const std = @import("std");
const draw = @import("draw.zig");
const pixel = @import("pixel.zig");
const types = @import("types.zig");

const Rect = types.Rect;

pub const NavGlyph = enum(u8) {
    general = 0,
    capture = 1,
    pin = 2,
    record = 3,
    picker = 4,
    ocr = 5,
    hotkeys = 6,
    permissions = 7,
    update = 8,
    about = 9,
    help = 10,
};

// Blend color a toward color b by alpha in 0..255 (exact match to preferences_style.inc tone()).
pub inline fn tone_rgb(a: u32, b: u32, alpha: u32) u32 {
    const inv = 255 - alpha;
    const ar = (a >> 16) & 0xFF;
    const ag = (a >> 8) & 0xFF;
    const ab = a & 0xFF;
    const br = (b >> 16) & 0xFF;
    const bg = (b >> 8) & 0xFF;
    const bb = b & 0xFF;
    const r = (ar * inv + br * alpha) / 255;
    const g = (ag * inv + bg * alpha) / 255;
    const bl = (ab * inv + bb * alpha) / 255;
    return (r << 16) | (g << 8) | bl;
}

// Compute signed distance to an axis-aligned rounded rectangle (negative = inside).
inline fn sdf_round_rect(px: f32, py: f32, box: Rect, rad: f32) f32 {
    const cx = @as(f32, @floatFromInt(box.left + box.right)) * 0.5;
    const cy = @as(f32, @floatFromInt(box.top + box.bottom)) * 0.5;
    const hw = @max(@as(f32, @floatFromInt(box.width())) * 0.5 - rad, 0.0);
    const hh = @max(@as(f32, @floatFromInt(box.height())) * 0.5 - rad, 0.0);
    const dx = @max(@abs(px - cx) - hw, 0.0);
    const dy = @max(@abs(py - cy) - hh, 0.0);
    return @sqrt(dx * dx + dy * dy) - rad;
}

// Draw an anti-aliased clipped ink ripple circle inside a rounded button box (ripple.c).
pub fn draw_clipped_ripple(
    surf: *const draw.Surface,
    box: Rect,
    inset: i32,
    corner_radius: f32,
    cx: f32,
    cy: f32,
    radius: f32,
    color_rgb: u32,
    alpha: u8,
) void {
    if (alpha == 0 or radius <= 0.5) return;
    const inner = (Rect{
        .left = box.left + inset,
        .top = box.top + inset,
        .right = box.right - inset,
        .bottom = box.bottom - inset,
    }).intersect(surf.clip);
    if (inner.is_empty()) return;

    const rbox = (Rect{
        .left = @max(inner.left, @as(i32, @intFromFloat(@floor(cx - radius - 1.0)))),
        .top = @max(inner.top, @as(i32, @intFromFloat(@floor(cy - radius - 1.0)))),
        .right = @min(inner.right, @as(i32, @intFromFloat(@ceil(cx + radius + 1.0)))),
        .bottom = @min(inner.bottom, @as(i32, @intFromFloat(@ceil(cy + radius + 1.0)))),
    });
    if (rbox.is_empty()) return;

    const span_w: usize = @min(@as(usize, @intCast(rbox.right - rbox.left)), 4096);
    var cov_buf: [4096]u8 = undefined;
    const rad = @min(corner_radius, @as(f32, @floatFromInt(@min(inner.width(), inner.height()))) * 0.5);

    var y: i32 = rbox.top;
    while (y < rbox.bottom) : (y += 1) {
        const py = @as(f32, @floatFromInt(y)) + 0.5;
        const dy = py - cy;
        for (0..span_w) |i| {
            const px = @as(f32, @floatFromInt(rbox.left + @as(i32, @intCast(i)))) + 0.5;
            const d_rect = sdf_round_rect(px, py, inner, rad);
            if (d_rect >= 0.75) {
                cov_buf[i] = 0;
                continue;
            }
            const dx = px - cx;
            const d_circ = @sqrt(dx * dx + dy * dy) - radius;
            const d = @max(d_rect, d_circ);
            if (d <= -0.5) {
                cov_buf[i] = 255;
            } else if (d >= 0.5) {
                cov_buf[i] = 0;
            } else {
                cov_buf[i] = @intFromFloat(@round((0.5 - d) * 255.0));
            }
        }
        pixel.blend_mask_span(surf.pixel_ptr(rbox.left, y), &cov_buf, span_w, color_rgb, alpha);
    }
}

// Point-to-segment distance squared helper for supersampled checkbox tick mark.
inline fn inside_check_segment(x: f32, y: f32, ax: f32, ay: f32, bx: f32, by: f32) bool {
    const dx = bx - ax;
    const dy = by - ay;
    const t = std.math.clamp(((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy), 0.0, 1.0);
    const rx = x - (ax + t * dx);
    const ry = y - (ay + t * dy);
    return rx * rx + ry * ry <= 0.85 * 0.85;
}

// Draw original sniplite's 4x4 supersampled monochrome checkbox or radio mark (preferences_style.inc).
pub fn draw_selection_mark(
    surf: *const draw.Surface,
    box: Rect,
    is_radio: bool,
    checked: bool,
    fg_rgb: u32,
    muted_rgb: u32,
    tick_bg_rgb: u32,
) void {
    const clipped = box.intersect(surf.clip);
    if (clipped.is_empty()) return;
    const side_f: f32 = @floatFromInt(@max(box.width(), 1));
    const stroke_rgb = if (checked) fg_rgb else muted_rgb;

    var y: i32 = clipped.top;
    while (y < clipped.bottom) : (y += 1) {
        const ly: f32 = @floatFromInt(y - box.top);
        const row = surf.pixel_ptr(clipped.left, y);
        var x: i32 = clipped.left;
        while (x < clipped.right) : (x += 1) {
            const lx: f32 = @floatFromInt(x - box.left);
            var edge_hits: u32 = 0;
            var tick_hits: u32 = 0;

            for (0..4) |j| {
                const sy = (4.0 * ly + @as(f32, @floatFromInt(j)) + 0.5) * 4.0 / side_f;
                for (0..4) |i| {
                    const sx = (4.0 * lx + @as(f32, @floatFromInt(i)) + 0.5) * 4.0 / side_f;
                    const dx0 = @abs(sx - 8.0);
                    const dy0 = @abs(sy - 8.0);
                    if (is_radio) {
                        const r2 = dx0 * dx0 + dy0 * dy0;
                        const ring = (r2 <= 7.5 * 7.5 and r2 > 6.2 * 6.2);
                        if (checked) {
                            if (ring or r2 <= 3.65 * 3.65) edge_hits += 1;
                        } else {
                            if (ring) edge_hits += 1;
                        }
                    } else {
                        const dx = @max(dx0 - 4.4, 0.0);
                        const dy = @max(dy0 - 4.4, 0.0);
                        const corner = dx * dx + dy * dy;
                        const square = (corner <= 3.1 * 3.1);
                        if (checked) {
                            if (square) edge_hits += 1;
                            if (inside_check_segment(sx, sy, 4.1, 8.1, 6.9, 10.8) or
                                inside_check_segment(sx, sy, 6.9, 10.8, 12.1, 5.2))
                            {
                                tick_hits += 1;
                            }
                        } else {
                            if (square and corner > 1.85 * 1.85) edge_hits += 1;
                        }
                    }
                }
            }

            if (edge_hits > 0) {
                const idx: usize = @intCast(x - clipped.left);
                const ea: u32 = (edge_hits * 255 + 8) / 16;
                const ta: u32 = (tick_hits * 255 + 8) / 16;
                const under = row[idx] & 0x00FFFFFF;
                var c = tone_rgb(under, stroke_rgb, ea);
                if (ta > 0) c = tone_rgb(c, tick_bg_rgb, ta);
                row[idx] = 0xFF000000 | c;
            }
        }
    }
}

// Helper drawing a scaled polyline on the 24-unit glyph grid.
fn draw_gpoly(surf: *const draw.Surface, ox: f32, oy: f32, u: f32, sw: f32, pts: []const f32, color: u32) void {
    var scaled: [32]f32 = undefined;
    const n = @min(pts.len, scaled.len);
    var i: usize = 0;
    while (i + 1 < n) : (i += 2) {
        scaled[i] = ox + pts[i] * u;
        scaled[i + 1] = oy + pts[i + 1] * u;
    }
    draw.draw_polyline(surf, scaled[0..n], sw, color, 255, false);
}

// Helper drawing a cubic Bezier stroke sampled into 10 smooth line segments.
fn draw_gbezier(
    surf: *const draw.Surface,
    ox: f32,
    oy: f32,
    u: f32,
    sw: f32,
    p0x: f32,
    p0y: f32,
    p1x: f32,
    p1y: f32,
    p2x: f32,
    p2y: f32,
    p3x: f32,
    p3y: f32,
    color: u32,
) void {
    var pts: [22]f32 = undefined;
    for (0..11) |i| {
        const t = @as(f32, @floatFromInt(i)) / 10.0;
        const mt = 1.0 - t;
        const mt2 = mt * mt;
        const t2 = t * t;
        const x = mt2 * mt * p0x + 3.0 * mt2 * t * p1x + 3.0 * mt * t2 * p2x + t2 * t * p3x;
        const y = mt2 * mt * p0y + 3.0 * mt2 * t * p1y + 3.0 * mt * t2 * p2y + t2 * t * p3y;
        pts[i * 2] = ox + x * u;
        pts[i * 2 + 1] = oy + y * u;
    }
    draw.draw_polyline(surf, &pts, sw, color, 255, false);
}

// Helper drawing a rounded rectangle outline on the 24-unit glyph grid.
fn draw_ground_outline(
    surf: *const draw.Surface,
    ox: f32,
    oy: f32,
    u: f32,
    sw: f32,
    x0: f32,
    y0: f32,
    x1: f32,
    y1: f32,
    rad: f32,
    color: u32,
) void {
    const r = rad;
    const pts = [_]f32{
        x0 + r,        y0,
        x1 - r,        y0,
        x1 - r * 0.29, y0 + r * 0.29,
        x1,            y0 + r,
        x1,            y1 - r,
        x1 - r * 0.29, y1 - r * 0.29,
        x1 - r,        y1,
        x0 + r,        y1,
        x0 + r * 0.29, y1 - r * 0.29,
        x0,            y1 - r,
        x0,            y0 + r,
        x0 + r * 0.29, y0 + r * 0.29,
        x0 + r,        y0,
    };
    draw_gpoly(surf, ox, oy, u, sw, &pts, color);
}

// Draw original sniplite's exact 24x24 Preferences nav & help icon centered in box.
pub fn draw_nav_glyph(surf: *const draw.Surface, glyph: NavGlyph, box: Rect, color_rgb: u32) void {
    const w: f32 = @floatFromInt(box.width());
    const h: f32 = @floatFromInt(box.height());
    const side = @min(w, h);
    if (side < 8.0) return;

    const u = side / 24.0;
    const ox = @as(f32, @floatFromInt(box.left)) + (w - side) * 0.5;
    const oy = @as(f32, @floatFromInt(box.top)) + (h - side) * 0.5;
    // Exact 17 / 240 stroke ratio from preferences_style.inc ExtCreatePen(..., 17).
    const sw = @max(1.7 * u, 1.3);

    switch (glyph) {
        .general => {
            draw_gpoly(surf, ox, oy, u, sw, &.{ 3, 5, 8, 5 }, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, &.{ 12, 5, 21, 5 }, color_rgb);
            draw.draw_ellipse(surf, ox + 10 * u, oy + 5 * u, 2 * u, 2 * u, sw, color_rgb, 255);

            draw_gpoly(surf, ox, oy, u, sw, &.{ 3, 12, 14, 12 }, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, &.{ 18, 12, 21, 12 }, color_rgb);
            draw.draw_ellipse(surf, ox + 16 * u, oy + 12 * u, 2 * u, 2 * u, sw, color_rgb, 255);

            draw_gpoly(surf, ox, oy, u, sw, &.{ 3, 19, 6, 19 }, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, &.{ 10, 19, 21, 19 }, color_rgb);
            draw.draw_ellipse(surf, ox + 8 * u, oy + 19 * u, 2 * u, 2 * u, sw, color_rgb, 255);
        },
        .capture => {
            draw_gpoly(surf, ox, oy, u, sw, &.{ 3, 9, 3, 4, 8, 4 }, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, &.{ 16, 4, 21, 4, 21, 9 }, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, &.{ 21, 15, 21, 20, 16, 20 }, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, &.{ 8, 20, 3, 20, 3, 15 }, color_rgb);
        },
        .pin => {
            draw_gpoly(surf, ox, oy, u, sw, &.{ 7, 4, 17, 4, 16, 6, 16, 10, 19, 13, 19, 15, 5, 15, 5, 13, 8, 10, 8, 6, 7, 4 }, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, &.{ 12, 15, 12, 21 }, color_rgb);
        },
        .record => {
            draw_ground_outline(surf, ox, oy, u, sw, 2.5, 6.0, 15.0, 18.2, 1.5, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, &.{ 15, 10, 21, 7, 21, 17, 15, 14 }, color_rgb);
        },
        .picker => {
            draw_gpoly(surf, ox, oy, u, sw, &.{ 4, 16, 13, 7, 17, 11, 8, 20, 3, 21, 4, 16 }, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, &.{ 12, 5, 19, 12 }, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, &.{ 14, 7, 17, 4, 19, 3, 21, 5, 20, 7, 17, 10 }, color_rgb);
        },
        .ocr => {
            draw_gpoly(surf, ox, oy, u, sw, &.{ 3, 8, 3, 4, 7, 4 }, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, &.{ 17, 4, 21, 4, 21, 8 }, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, &.{ 3, 16, 3, 20, 7, 20 }, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, &.{ 17, 20, 21, 20, 21, 16 }, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, &.{ 8, 9, 16, 9 }, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, &.{ 12, 9, 12, 16 }, color_rgb);
        },
        .hotkeys => {
            draw_ground_outline(surf, ox, oy, u, sw, 2.0, 5.5, 22.0, 18.7, 1.6, color_rgb);
            var kx: f32 = 6.0;
            while (kx <= 18.0) : (kx += 4.0) {
                draw_gpoly(surf, ox, oy, u, sw, &.{ kx, 10, kx + 1, 10 }, color_rgb);
            }
            draw_gpoly(surf, ox, oy, u, sw, &.{ 6, 14, 7, 14 }, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, &.{ 10, 14, 17, 14 }, color_rgb);
        },
        .permissions => {
            // Matching 24x24 monochrome geometric shield + inner check for macOS Permissions.
            draw_gpoly(surf, ox, oy, u, sw, &.{ 12, 3, 20, 6, 20, 12.2, 17, 17.5, 12, 21, 7, 17.5, 4, 12.2, 4, 6, 12, 3 }, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, &.{ 8.6, 12.2, 11.0, 14.6, 15.6, 9.8 }, color_rgb);
        },
        .update => {
            draw_gbezier(surf, ox, oy, u, sw, 19.9, 10.0, 18.6, 5.4, 14.6, 3.1, 10.3, 4.2, color_rgb);
            draw_gbezier(surf, ox, oy, u, sw, 10.3, 4.2, 6.2, 5.1, 3.6, 8.7, 3.9, 13.0, color_rgb);
            draw_gbezier(surf, ox, oy, u, sw, 3.9, 13.0, 4.4, 17.9, 7.9, 20.7, 12.3, 20.7, color_rgb);
            draw_gbezier(surf, ox, oy, u, sw, 12.3, 20.7, 14.9, 20.7, 17.0, 19.6, 18.5, 17.9, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, &.{ 15, 10, 20, 10, 20, 5 }, color_rgb);
        },
        .about => {
            draw.draw_ellipse(surf, ox + 12.05 * u, oy + 12.05 * u, 8.95 * u, 8.95 * u, sw, color_rgb, 255);
            draw_gpoly(surf, ox, oy, u, sw, &.{ 12, 11, 12, 17 }, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, &.{ 12, 7, 12, 7.8 }, color_rgb);
        },
        .help => {
            draw.draw_ellipse(surf, ox + 12.05 * u, oy + 12.05 * u, 9.45 * u, 9.45 * u, sw, color_rgb, 255);
            draw_gbezier(surf, ox, oy, u, sw, 8.6, 10.0, 8.8, 7.8, 10.3, 7.0, 12.2, 7.0, color_rgb);
            draw_gbezier(surf, ox, oy, u, sw, 12.2, 7.0, 14.4, 7.0, 15.5, 8.2, 15.5, 9.8, color_rgb);
            draw_gbezier(surf, ox, oy, u, sw, 15.5, 9.8, 15.5, 11.9, 12.1, 12.4, 12.1, 14.6, color_rgb);
            draw_gpoly(surf, ox, oy, u, sw, &.{ 12.1, 17.0, 12.1, 17.3 }, color_rgb);
        },
    }
}
