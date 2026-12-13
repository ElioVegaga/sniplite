//
// annotation.zig
//
// Full 12-tool annotation model, styles, hit-testing, endpoint grabbing,
// and operation-based undo/redo history matching original sniplite.
//

const std = @import("std");
const types = @import("types.zig");
const draw = @import("draw.zig");

const Point = types.Point;
const Rect = types.Rect;

// All 12 annotation tools from original sniplite (T_RECT .. T_STAR).
pub const ToolKind = enum(u8) {
    none = 0,
    rect = 1,
    ellipse = 2,
    line = 3,
    arrow = 4,
    pen = 5,
    marker = 6,
    mosaic = 7,
    text = 8,
    number = 9,
    spot = 10,
    lens = 11,
    star = 12,
};

// Fill mode for closed shapes (Rect, Ellipse, Star).
pub const FillStyle = enum(u8) {
    outline = 0,
    solid = 1,
    bordered = 2,
};

// Stroke pattern for Line tool.
pub const LineStyle = enum(u8) {
    solid = 0,
    dashed = 1,
    dotted = 2,
};

// Text style bitflags matching original sniplite TEXT_BOLD / ITALIC / SHADOW.
pub const TEXT_BOLD: u8 = 1 << 0;
pub const TEXT_ITALIC: u8 = 1 << 1;
pub const TEXT_SHADOW: u8 = 1 << 2;
pub const TEXT_OUTLINE: u8 = 1 << 3;

pub const DEFAULT_PALETTE = [types.PALETTE_SIZE]u32{
    0xE53935, // Red
    0xFB8C00, // Orange
    0xFDD835, // Yellow
    0x43A047, // Green
    0x1E88E5, // Blue
    0x8E24AA, // Purple
    0x000000, // Black
    0xFFFFFF, // White
};

pub const STROKE_SIZES = [3]f32{ 2.0, 4.0, 8.0 };
pub const MARKER_SIZES = [3]f32{ 10.0, 16.0, 26.0 };
pub const MOSAIC_BLOCKS = [3]i32{ 6, 10, 16 };
pub const FONT_SIZES = [3]f32{ 16.0, 24.0, 36.0 };
pub const NUMBER_RADII = [3]f32{ 10.0, 13.0, 18.0 };

// Grabbed endpoint identifier for picked line/arrow annotations.
pub const GrabPart = enum(u8) {
    body = 0,
    start_point = 1,
    end_point = 2,
};

// Shared positions for the selection and picked shape handles.
pub fn box_handles(r: Rect) [8]Point {
    const x = @divTrunc(r.left + r.right, 2);
    const y = @divTrunc(r.top + r.bottom, 2);
    return .{ .{ .x = r.left, .y = r.top }, .{ .x = x, .y = r.top }, .{ .x = r.right, .y = r.top }, .{ .x = r.left, .y = y }, .{ .x = r.right, .y = y }, .{ .x = r.left, .y = r.bottom }, .{ .x = x, .y = r.bottom }, .{ .x = r.right, .y = r.bottom } };
}

// Single editable annotation stored in the capture canvas.
pub const Annotation = struct {
    tool: ToolKind,
    color_rgb: u32,
    stroke_color_rgb: u32 = 0x000000,
    size_index: u8 = 1,
    custom_size: i32 = 0,
    alpha: u8 = 255,
    fill_style: FillStyle = .outline,
    line_style: LineStyle = .solid,
    uniform_arrow: bool = false,
    text_style: u8 = 0,
    lens_zoom_milli: i32 = 3000,
    lens_at: ?Point = null,
    start: Point = .{},
    end: Point = .{},
    number_value: u32 = 0,
    mosaic_seed: u32 = 0,
    stroke_points: std.ArrayList(f32) = .empty,
    text_utf8: std.ArrayList(u8) = .empty,

    // Release owned dynamic buffers for this annotation.
    pub fn deinit(self: *Annotation, allocator: std.mem.Allocator) void {
        self.stroke_points.deinit(allocator);
        self.text_utf8.deinit(allocator);
    }

    // Create a deep copy suitable for undo/redo snapshots.
    pub fn clone(self: *const Annotation, allocator: std.mem.Allocator) !Annotation {
        var copy = self.*;
        copy.stroke_points = .empty;
        copy.text_utf8 = .empty;
        errdefer copy.deinit(allocator);
        if (self.stroke_points.items.len > 0) {
            try copy.stroke_points.appendSlice(allocator, self.stroke_points.items);
        }
        if (self.text_utf8.items.len > 0) {
            try copy.text_utf8.appendSlice(allocator, self.text_utf8.items);
        }
        return copy;
    }

    // Compute effective stroke/pixel size accounting for custom wheel sizes and DPI.
    pub fn effective_stroke_px(self: *const Annotation, scale: f32) f32 {
        if (self.custom_size > 0) {
            return @as(f32, @floatFromInt(self.custom_size)) * scale;
        }
        const idx = @min(self.size_index, 2);
        return switch (self.tool) {
            .marker => MARKER_SIZES[idx] * scale,
            .text => FONT_SIZES[idx] * scale,
            .number => NUMBER_RADII[idx] * scale,
            .mosaic => @as(f32, @floatFromInt(MOSAIC_BLOCKS[idx])) * scale,
            else => STROKE_SIZES[idx] * scale,
        };
    }

    fn text_font(self: *const Annotation, scale: f32) types.Font {
        return .{
            .pixel_size = self.effective_stroke_px(scale),
            .bold = self.text_style & TEXT_BOLD != 0,
            .italic = self.text_style & TEXT_ITALIC != 0,
        };
    }

    // Text uses end as its exclusive bottom-right corner. Measure on edits,
    // so hover, dragging, shadow and undo all share the same native extent.
    pub fn measure_text(self: *Annotation, platform: *const types.Platform, scale: f32) void {
        if (self.tool != .text) return;
        self.end = self.start;
        const bytes = self.text_utf8.items;
        if (bytes.len == 0) return;
        const measure = platform.text_measure orelse return;
        const font = self.text_font(scale);
        const size = measure(platform.context, &font, bytes.ptr, bytes.len);
        self.end.x += size.width;
        self.end.y += size.height;
    }

    fn text_box(self: *const Annotation) Rect {
        return .{ .left = self.start.x, .top = self.start.y, .right = self.end.x, .bottom = self.end.y };
    }

    // Measure the prefix in the same face, weight and scale as the annotation.
    pub fn text_x(self: *const Annotation, platform: *const types.Platform, scale: f32, offset: usize) i32 {
        if (offset == 0) return self.start.x;
        if (offset >= self.text_utf8.items.len) return self.end.x;
        const measure = platform.text_measure orelse return self.start.x;
        const font = self.text_font(scale);
        return self.start.x + measure(platform.context, &font, self.text_utf8.items.ptr, offset).width;
    }

    // Keep freehand bounds as points arrive. Hovering outside a long stroke
    // can then skip all its segments, even with no drawing tool selected.
    pub fn append_point(self: *Annotation, allocator: std.mem.Allocator, p: Point) void {
        self.stroke_points.appendSlice(allocator, &.{ @floatFromInt(p.x), @floatFromInt(p.y) }) catch return;
        self.start.x = @min(self.start.x, p.x);
        self.start.y = @min(self.start.y, p.y);
        self.end.x = @max(self.end.x, p.x);
        self.end.y = @max(self.end.y, p.y);
    }

    // Compute the tight pixel bounding box used for hit-testing and selection outline.
    pub fn bounds(self: *const Annotation, scale: f32) Rect {
        const sw = self.effective_stroke_px(scale);
        const pad: i32 = @intFromFloat(@ceil(sw * 1.5) + 4.0);

        switch (self.tool) {
            // Tapered wings extend farther than the shaft on heavy arrows.
            .arrow => return Rect.from_corners(self.start, self.end).inflate(pad + @as(i32, @intFromFloat(@ceil(sw)))),
            .pen, .marker => {
                if (self.stroke_points.items.len < 2) return .{};
                return Rect.from_corners(self.start, self.end).inflate(pad);
            },
            .number => {
                const rad: i32 = @intFromFloat(@ceil(sw) + 2.0);
                return .{
                    .left = self.start.x - rad,
                    .top = self.start.y - rad,
                    .right = self.start.x + rad,
                    .bottom = self.start.y + rad,
                };
            },
            .text => {
                var box = self.text_box();
                if (box.is_empty()) {
                    box.right = box.left + 1;
                    box.bottom = box.top + @as(i32, @intFromFloat(@ceil(sw * 1.25)));
                }
                return box.inflate(@intFromFloat(@round(3 * scale)));
            },
            else => {
                return Rect.from_corners(self.start, self.end).inflate(pad);
            },
        }
    }

    pub const Lens = struct {
        sample: Rect,
        display: Rect = .{},
        limit: i32 = 1000,

        fn fit(space: Rect, sample: Rect) i32 {
            return @min(@divTrunc(space.width() * 1000, sample.width()), @divTrunc(space.height() * 1000, sample.height()));
        }

        fn place(space: Rect, x: i32, y: i32, w: i32, h: i32) Rect {
            const l = std.math.clamp(x, space.left, space.right - w);
            const t = std.math.clamp(y, space.top, space.bottom - h);
            return .{ .left = l, .top = t, .right = l + w, .bottom = t + h };
        }
    };

    // Share one layout between zoom limits, hit tests, preview and export.
    // Only an explicit drag may cover the sampled rectangle.
    pub fn lens(self: *const Annotation, area: Rect) Lens {
        const src = Rect.from_corners(self.start, self.end).intersect(area);
        var result = Lens{ .sample = src };
        if (src.is_empty()) return result;
        var spaces: [4]Rect = undefined;
        var best = area;
        if (self.lens_at == null) {
            for ([_]i32{ 6, 0 }) |gap| {
                spaces = @splat(area);
                spaces[0].left = src.right + gap;
                spaces[1].right = src.left - gap;
                spaces[2].top = src.bottom + gap;
                spaces[3].bottom = src.top - gap;
                best = .{};
                for (spaces) |r| {
                    if (Lens.fit(r, src) > Lens.fit(best, src)) best = r;
                }
                if (Lens.fit(best, src) >= 1000) break;
            }
        }
        const limit = Lens.fit(best, src);
        if (limit < 1000) return result;
        result.limit = limit;
        const zoom = std.math.clamp(self.lens_zoom_milli, 1000, limit);
        var w = @divTrunc(src.width() * zoom + 500, 1000);
        var h = @divTrunc(src.height() * zoom + 500, 1000);
        if (zoom == limit and zoom > 1000) {
            if (best.width() * src.height() <= best.height() * src.width()) {
                w = best.width();
                h = @divTrunc(src.height() * w + @divTrunc(src.width(), 2), src.width());
            } else {
                h = best.height();
                w = @divTrunc(src.width() * h + @divTrunc(src.height(), 2), src.height());
            }
        }
        if (self.lens_at) |pt| {
            result.display = Lens.place(area, pt.x, pt.y, w, h);
        } else {
            for (spaces, 0..) |space, i| {
                if (w > space.width() or h > space.height()) continue;
                result.display = Lens.place(space, if (i == 1) space.right - w else src.left, if (i == 3) space.bottom - h else src.top, w, h);
                break;
            }
        }
        return result;
    }

    pub fn drag_lens(self: *Annotation, origin: *const Annotation, area: Rect, anchor: Point, cursor: Point) void {
        const layout = origin.lens(area);
        const dst = layout.display;
        const move_copy = dst.contains(anchor.x, anchor.y) and !layout.sample.contains(anchor.x, anchor.y);
        const part = if (move_copy) dst else layout.sample;
        if (part.is_empty()) return;
        const dx = std.math.clamp(cursor.x - anchor.x, area.left - part.left, area.right - part.right);
        const dy = std.math.clamp(cursor.y - anchor.y, area.top - part.top, area.bottom - part.bottom);
        self.start = origin.start;
        self.end = origin.end;
        self.lens_at = origin.lens_at;
        self.lens_zoom_milli = origin.lens_zoom_milli;
        if (dx == 0 and dy == 0) return;
        if (!move_copy) self.translate(dx, dy);
        if (!dst.is_empty()) {
            self.lens_at = .{ .x = dst.left + if (move_copy) dx else 0, .y = dst.top + if (move_copy) dy else 0 };
            self.lens_zoom_milli = @min(self.lens_zoom_milli, layout.limit);
        }
    }

    // Offset all coordinates of this annotation by (dx, dy) pixels.
    pub fn translate(self: *Annotation, dx: i32, dy: i32) void {
        self.start.x += dx;
        self.start.y += dy;
        self.end.x += dx;
        self.end.y += dy;
        const dxf: f32 = @floatFromInt(dx);
        const dyf: f32 = @floatFromInt(dy);
        var i: usize = 0;
        while (i + 1 < self.stroke_points.items.len) : (i += 2) {
            self.stroke_points.items[i] += dxf;
            self.stroke_points.items[i + 1] += dyf;
        }
    }

    // Leave room to grab the body of a small shape or a short line.
    pub fn grab_radius(self: *const Annotation, limit: u32) u32 {
        const w = @abs(self.end.x - self.start.x);
        const h = @abs(self.end.y - self.start.y);
        const span = if (self.tool == .line or self.tool == .arrow) @max(w, h) else @min(w, h);
        return @min(limit, @max(1, span / 6));
    }

    // Test whether (px, py) grabs the start or end handle of a picked line/arrow.
    pub fn hit_endpoint(self: *const Annotation, px: i32, py: i32, limit: u32) GrabPart {
        if (self.tool != .line and self.tool != .arrow) return .body;
        const tol = self.grab_radius(limit);
        if (@abs(px - self.start.x) <= tol and @abs(py - self.start.y) <= tol) return .start_point;
        if (@abs(px - self.end.x) <= tol and @abs(py - self.end.y) <= tol) return .end_point;
        return .body;
    }

    // Return true if (px, py) hits this annotation within hit tolerance pixels.
    pub fn hit_test(self: *const Annotation, px: i32, py: i32, scale: f32) bool {
        const tol: f32 = @max(6.0 * scale, 6.0);
        const tol_i: i32 = @intFromFloat(@ceil(tol));
        const box = self.bounds(scale).inflate(tol_i);
        if (!box.contains(px, py)) return false;

        const pxf: f32 = @floatFromInt(px);
        const pyf: f32 = @floatFromInt(py);

        switch (self.tool) {
            .rect => {
                const r = Rect.from_corners(self.start, self.end);
                // The border is painted inwards. Keep the inclusive tolerance
                // on thin outlines and cover the entire border on thick ones.
                const width: i32 = @intFromFloat(@round(self.effective_stroke_px(scale)));
                const inset = @max(tol_i + 1, width);
                return r.inflate(tol_i).contains(px, py) and
                    (self.fill_style != .outline or !r.inflate(-inset).contains(px, py));
            },
            .mosaic, .spot, .lens, .star => {
                return Rect.from_corners(self.start, self.end).inflate(tol_i).contains(px, py);
            },
            .ellipse => {
                const r = Rect.from_corners(self.start, self.end);
                const rx = @as(f32, @floatFromInt(r.width())) * 0.5;
                const ry = @as(f32, @floatFromInt(r.height())) * 0.5;
                if (rx < 1.0 or ry < 1.0) return false;
                const cx = @as(f32, @floatFromInt(r.left)) + rx;
                const cy = @as(f32, @floatFromInt(r.top)) + ry;
                // Match draw_ellipse's distance at the center of this pixel.
                const dx = pxf + 0.5 - cx;
                const dy = pyf + 0.5 - cy;
                const ix = 1 / (rx * rx);
                const iy = 1 / (ry * ry);
                const f = dx * dx * ix + dy * dy * iy - 1;
                if (self.fill_style == .solid) return f <= 1.05 * 1.05 - 1;
                if (f <= 0 and (self.fill_style == .bordered or @min(rx, ry) <= tol)) return true;
                const half = @max(0.5, self.effective_stroke_px(scale) * 0.5);
                const pad: i32 = @intFromFloat(@ceil(@max(tol, half + 1.5)));
                if (!r.inflate(pad).contains(px, py)) return false;
                const gx = 2 * dx * ix;
                const gy = 2 * dy * iy;
                return @abs(f) <= @max(tol, half + 0.5) * @sqrt(gx * gx + gy * gy);
            },
            .arrow => {
                const dx: f32 = @floatFromInt(self.end.x - self.start.x);
                const dy: f32 = @floatFromInt(self.end.y - self.start.y);
                const len = @sqrt(dx * dx + dy * dy);
                if (len < 1) return false;
                const shape = draw.ArrowShape.init(len, self.effective_stroke_px(scale), self.uniform_arrow, @backingInt(self.line_style));
                const rx = pxf + 0.5 - @as(f32, @floatFromInt(self.start.x));
                const ry = pyf + 0.5 - @as(f32, @floatFromInt(self.start.y));
                const along = (dx * rx + dy * ry) / len;
                const side = @abs(dx * ry - dy * rx) / len;
                return side <= shape.pad + tol and shape.coverage_px(along, side) >= -tol;
            },
            .line => {
                const d2 = draw.point_to_segment_dist_sq(
                    pxf,
                    pyf,
                    @floatFromInt(self.start.x),
                    @floatFromInt(self.start.y),
                    @floatFromInt(self.end.x),
                    @floatFromInt(self.end.y),
                );
                const reach = tol + self.effective_stroke_px(scale) * 0.5;
                return d2 <= reach * reach;
            },
            .pen, .marker => {
                const pts = self.stroke_points.items;
                if (pts.len < 2) return false;
                const thresh = tol + self.effective_stroke_px(scale) * 0.6;
                const thresh2 = thresh * thresh;
                if (pts.len == 2) {
                    const dx = pxf - pts[0];
                    const dy = pyf - pts[1];
                    return dx * dx + dy * dy <= thresh2;
                }
                var i: usize = 0;
                while (i + 3 < pts.len) : (i += 2) {
                    const ax = pts[i];
                    const ay = pts[i + 1];
                    const bx = pts[i + 2];
                    const by = pts[i + 3];
                    if (pxf < @min(ax, bx) - thresh or pxf > @max(ax, bx) + thresh) continue;
                    if (pyf < @min(ay, by) - thresh or pyf > @max(ay, by) + thresh) continue;
                    if (draw.point_to_segment_dist_sq(pxf, pyf, ax, ay, bx, by) <= thresh2) {
                        return true;
                    }
                }
                return false;
            },
            .number => {
                const dx = pxf - @as(f32, @floatFromInt(self.start.x));
                const dy = pyf - @as(f32, @floatFromInt(self.start.y));
                const r = self.effective_stroke_px(scale) + tol * 0.5;
                return dx * dx + dy * dy <= r * r;
            },
            .text => {
                // Let the ends of a short word be grabbed from the side without
                // stealing the line below it from the I-beam.
                const pad: i32 = @intFromFloat(@round(3 * scale));
                const r = self.text_box();
                return !r.is_empty() and py >= r.top and py < r.bottom and px >= r.left - pad and px < r.right + pad;
            },
            .none => return false,
        }
    }

    // Rasterize this annotation onto dst (with optional src_bg for mosaic & lens).
    pub fn render(
        self: *const Annotation,
        dst: *const draw.Surface,
        src_bg: ?*const draw.Surface,
        scale: f32,
        platform: ?*const types.Platform,
    ) void {
        // Wide strokes still use the bounded scanline buffer. Split the
        // destination clip, never the source path or the layer's opacity.
        if (dst.clip.width() > draw.MAX_SCAN_WIDTH) switch (self.tool) {
            .pen, .marker, .line, .ellipse, .star => {
                var tile = dst.*;
                while (tile.clip.left < dst.clip.right) {
                    tile.clip.right = @min(dst.clip.right, tile.clip.left + draw.MAX_SCAN_WIDTH);
                    self.render_clipped(&tile, src_bg, scale, platform);
                    tile.clip.left = tile.clip.right;
                }
                return;
            },
            else => {},
        };
        self.render_clipped(dst, src_bg, scale, platform);
    }

    fn render_clipped(self: *const Annotation, dst: *const draw.Surface, src_bg: ?*const draw.Surface, scale: f32, platform: ?*const types.Platform) void {
        const sw = self.effective_stroke_px(scale);
        const stroke_col = if (self.fill_style == .bordered) self.stroke_color_rgb else self.color_rgb;

        switch (self.tool) {
            .rect => {
                const r = Rect.from_corners(self.start, self.end);
                const t: i32 = @max(@as(i32, @intFromFloat(@round(sw))), 1);
                switch (self.fill_style) {
                    .outline => draw.draw_frame(dst, r, t, self.color_rgb, self.alpha),
                    .solid => draw.fill_rect_alpha(dst, r, self.color_rgb, self.alpha),
                    .bordered => {
                        draw.fill_rect_alpha(dst, r, self.color_rgb, self.alpha);
                        draw.draw_frame(dst, r, t, stroke_col, self.alpha);
                    },
                }
            },
            .ellipse => {
                const r = Rect.from_corners(self.start, self.end);
                const rx = @as(f32, @floatFromInt(r.width())) * 0.5;
                const ry = @as(f32, @floatFromInt(r.height())) * 0.5;
                const cx = @as(f32, @floatFromInt(r.left)) + rx;
                const cy = @as(f32, @floatFromInt(r.top)) + ry;
                switch (self.fill_style) {
                    .outline => draw.draw_ellipse(dst, cx, cy, rx, ry, sw, self.color_rgb, self.alpha),
                    .solid => draw.fill_ellipse(dst, cx, cy, rx, ry, self.color_rgb, self.alpha),
                    .bordered => {
                        draw.fill_ellipse(dst, cx, cy, rx, ry, self.color_rgb, self.alpha);
                        draw.draw_ellipse(dst, cx, cy, rx, ry, sw, stroke_col, self.alpha);
                    },
                }
            },
            .star => {
                const r = Rect.from_corners(self.start, self.end);
                draw.draw_star(dst, r, sw, self.color_rgb, stroke_col, self.alpha, @backingInt(self.fill_style));
            },
            .line => {
                draw.draw_styled_line(
                    dst,
                    @floatFromInt(self.start.x),
                    @floatFromInt(self.start.y),
                    @floatFromInt(self.end.x),
                    @floatFromInt(self.end.y),
                    sw,
                    self.color_rgb,
                    self.alpha,
                    @backingInt(self.line_style),
                );
            },
            .arrow => {
                draw.draw_arrow(
                    dst,
                    @floatFromInt(self.start.x),
                    @floatFromInt(self.start.y),
                    @floatFromInt(self.end.x),
                    @floatFromInt(self.end.y),
                    sw,
                    self.color_rgb,
                    self.alpha,
                    self.uniform_arrow,
                    @backingInt(self.line_style),
                );
            },
            .pen => {
                draw.draw_polyline(dst, self.stroke_points.items, sw, self.color_rgb, self.alpha, false);
            },
            .marker => {
                const marker_a = self.alpha;
                draw.draw_polyline(dst, self.stroke_points.items, sw, self.color_rgb, marker_a, true);
            },
            .mosaic => {
                const r = Rect.from_corners(self.start, self.end);
                const block: i32 = @max(@as(i32, @intFromFloat(@round(sw))), 2);
                if (self.mosaic_seed != 0) {
                    draw.draw_random_mosaic(dst, r, block, self.mosaic_seed);
                } else if (src_bg) |bg| {
                    draw.draw_mosaic(dst, bg, r, block);
                } else {
                    draw.draw_mosaic(dst, dst, r, block);
                }
            },
            .lens => {
                const layout = self.lens(dst.clip);
                draw.draw_lens(dst, src_bg orelse return, layout.sample, layout.display, @max(@as(i32, @intFromFloat(@round(2.0 * scale))), 2), self.color_rgb);
            },
            .number => {
                const rad = sw;
                draw.draw_disc(dst, @floatFromInt(self.start.x), @floatFromInt(self.start.y), rad, self.color_rgb, self.alpha);
                var num_buf: [16]u8 = undefined;
                const label = std.fmt.bufPrint(&num_buf, "{d}", .{self.number_value}) catch return;
                render_native_text(dst, platform, self.start.x, self.start.y, rad * 1.15, true, label, 0xFFFFFF, self.alpha, true);
            },
            .text => {
                if (self.text_utf8.items.len == 0) return;
                const font = self.text_font(scale);
                const box = self.text_box();
                const size = types.Size{ .width = box.width(), .height = box.height() };
                const effects = TextEffects{
                    .shadow = if (self.text_style & TEXT_SHADOW != 0) @max(@as(i32, @intFromFloat(@round(1.5 * scale))), 1) else 0,
                    .radius = if (self.text_style & TEXT_OUTLINE != 0) std.math.clamp(@as(i32, @intFromFloat(@round(font.pixel_size / 18))), 1, 6) else 0,
                    .color = self.stroke_color_rgb,
                };
                render_styled_text(dst, platform, self.start.x, self.start.y, &font, size, self.text_utf8.items, self.color_rgb, self.alpha, false, effects);
            },
            .spot, .none => {},
        }
    }

    pub fn has_box_handles(self: *const Annotation) bool {
        return switch (self.tool) {
            .rect, .ellipse, .star, .spot, .lens, .mosaic => true,
            else => false,
        };
    }

    // Draw picked annotation selection handles (endpoint circles or corner box).
    pub fn render_pick_handles(self: *const Annotation, dst: *const draw.Surface, scale: f32) void {
        const rad = @max(4.0 * scale, 4.0);
        if (self.tool == .line or self.tool == .arrow) {
            draw.draw_disc(dst, @floatFromInt(self.start.x), @floatFromInt(self.start.y), rad + 1.0, 0xFFFFFF, 255);
            draw.draw_disc(dst, @floatFromInt(self.start.x), @floatFromInt(self.start.y), rad - 1.0, 0x1A8CFF, 255);
            draw.draw_disc(dst, @floatFromInt(self.end.x), @floatFromInt(self.end.y), rad + 1.0, 0xFFFFFF, 255);
            draw.draw_disc(dst, @floatFromInt(self.end.x), @floatFromInt(self.end.y), rad - 1.0, 0x1A8CFF, 255);
        } else if (self.has_box_handles()) {
            for (box_handles(Rect.from_corners(self.start, self.end))) |p| {
                draw.draw_disc(dst, @floatFromInt(p.x), @floatFromInt(p.y), rad, 0xffffff, 255);
                draw.draw_disc(dst, @floatFromInt(p.x), @floatFromInt(p.y), rad - 1, 0x1a8cff, 255);
            }
        } else {
            const box = self.bounds(scale);
            draw.draw_frame(dst, box, 1, 0x1A8CFF, 200);
        }
    }
};

// Rasterize UTF-8 text via the platform font callback and blit with SIMD blend.
pub fn render_native_text(
    dst: *const draw.Surface,
    platform_opt: ?*const types.Platform,
    x: i32,
    y: i32,
    pixel_size: f32,
    bold: bool,
    text: []const u8,
    color_rgb: u32,
    alpha: u8,
    centered: bool,
) void {
    const font = types.Font{ .pixel_size = pixel_size, .bold = bold };
    render_styled_text(dst, platform_opt, x, y, &font, .{}, text, color_rgb, alpha, centered, .{});
}

const TextEffects = struct { shadow: i32 = 0, radius: i32 = 0, color: u32 = 0 };

pub fn render_styled_text(
    dst: *const draw.Surface,
    platform_opt: ?*const types.Platform,
    x: i32,
    y: i32,
    font: *const types.Font,
    measured: types.Size,
    text: []const u8,
    color_rgb: u32,
    alpha: u8,
    centered: bool,
    effects: TextEffects,
) void {
    const plat = platform_opt orelse return;
    const measure_fn = plat.text_measure orelse return;
    const raster_fn = plat.text_rasterize orelse return;
    if (text.len == 0) return;

    const sz = if (measured.width > 0 and measured.height > 0) measured else measure_fn(plat.context, font, text.ptr, text.len);
    if (sz.width <= 0 or sz.height <= 0) return;

    const w_u: usize = @intCast(@min(sz.width, @max(1, if (centered) dst.clip.width() else dst.clip.right - x + effects.radius)));
    const h_u: usize = @intCast(@min(sz.height, @max(1, if (centered) dst.clip.height() else dst.clip.bottom - y + effects.radius)));
    if (w_u > 32768 or h_u > 4096) return;
    var local: [128 * 64]u8 = undefined;
    const count = w_u * h_u;
    const mask = if (count <= local.len) local[0..count] else std.heap.c_allocator.alloc(u8, count) catch return;
    defer if (count > local.len) std.heap.c_allocator.free(mask);
    @memset(mask, 0);

    raster_fn(plat.context, font, text.ptr, text.len, mask.ptr, @intCast(w_u), @intCast(h_u), @intCast(w_u));
    const draw_x = if (centered) x - @divTrunc(@as(i32, @intCast(w_u)), 2) else x;
    const draw_y = if (centered) y - @divTrunc(@as(i32, @intCast(h_u)), 2) else y;
    const width: i32 = @intCast(w_u);
    const height: i32 = @intCast(h_u);
    if (effects.shadow > 0) {
        const offset = effects.shadow + effects.radius;
        draw.draw_alpha_mask(dst, draw_x + offset, draw_y + offset, mask.ptr, width, height, width, 0, 170);
    }
    if (effects.radius > 0) draw.draw_text_outline(dst, draw_x, draw_y, mask.ptr, width, height, effects.radius, effects.color, alpha);
    draw.draw_alpha_mask(dst, draw_x, draw_y, mask.ptr, width, height, width, color_rgb, alpha);
}

// Operation types recorded on the full undo/redo history stack.
const OpKind = enum(u8) {
    add,
    delete,
    edit,
    reorder,
};

const HistoryOp = struct {
    kind: OpKind,
    index: usize,
    target_index: usize = 0,
    snapshot: ?Annotation = null,

    fn deinit(self: *HistoryOp, allocator: std.mem.Allocator) void {
        if (self.snapshot) |*s| s.deinit(allocator);
    }
};

// Ordered annotation list with complete operation-based undo/redo (add, del, edit, z-order).
pub const AnnotationList = struct {
    items: std.ArrayList(Annotation) = .empty,
    undo_ops: std.ArrayList(HistoryOp) = .empty,
    redo_ops: std.ArrayList(HistoryOp) = .empty,
    next_number: u32 = 1,

    // Release all annotations and undo/redo history snapshots.
    pub fn deinit(self: *AnnotationList, allocator: std.mem.Allocator) void {
        self.clear(allocator);
        self.items.deinit(allocator);
        self.undo_ops.deinit(allocator);
        self.redo_ops.deinit(allocator);
    }

    // Remove all annotations and clear history.
    pub fn clear(self: *AnnotationList, allocator: std.mem.Allocator) void {
        for (self.items.items) |*item| item.deinit(allocator);
        self.items.clearRetainingCapacity();
        for (self.undo_ops.items) |*op| op.deinit(allocator);
        self.undo_ops.clearRetainingCapacity();
        self.clear_redo(allocator);
        self.next_number = 1;
    }

    // Clear redo history when a new edit happens.
    fn clear_redo(self: *AnnotationList, allocator: std.mem.Allocator) void {
        for (self.redo_ops.items) |*op| op.deinit(allocator);
        self.redo_ops.clearRetainingCapacity();
    }

    // Reserve before mutating either stack. If memory is tight a failed
    // operation must not consume a snapshot or destroy the redo history.
    pub fn push(self: *AnnotationList, allocator: std.mem.Allocator, anno: Annotation) !void {
        try self.undo_ops.ensureUnusedCapacity(allocator, 1);
        try self.items.ensureUnusedCapacity(allocator, 1);
        self.clear_redo(allocator);
        self.undo_ops.appendAssumeCapacity(.{ .kind = .add, .index = self.items.items.len });
        self.items.appendAssumeCapacity(anno);
    }

    pub fn remove_at(self: *AnnotationList, allocator: std.mem.Allocator, idx: usize) !void {
        if (idx >= self.items.items.len) return;
        try self.undo_ops.ensureUnusedCapacity(allocator, 1);
        self.clear_redo(allocator);
        self.undo_ops.appendAssumeCapacity(.{ .kind = .delete, .index = idx, .snapshot = self.items.orderedRemove(idx) });
    }

    // Takes ownership of before, restoring it if the edit cannot be committed.
    pub fn record_edit(self: *AnnotationList, allocator: std.mem.Allocator, idx: usize, before: Annotation) !void {
        if (idx >= self.items.items.len) {
            var unused = before;
            unused.deinit(allocator);
            return;
        }
        errdefer {
            self.items.items[idx].deinit(allocator);
            self.items.items[idx] = before;
        }
        try self.undo_ops.ensureUnusedCapacity(allocator, 1);
        self.clear_redo(allocator);
        self.undo_ops.appendAssumeCapacity(.{ .kind = .edit, .index = idx, .snapshot = before });
    }

    pub fn reorder(self: *AnnotationList, allocator: std.mem.Allocator, idx: usize, to_front: bool) !usize {
        if (self.items.items.len <= 1 or idx >= self.items.items.len) return idx;
        const target: usize = if (to_front) self.items.items.len - 1 else 0;
        if (idx == target) return idx;
        try self.undo_ops.ensureUnusedCapacity(allocator, 1);
        self.clear_redo(allocator);
        self.move_layer(idx, target);
        self.undo_ops.appendAssumeCapacity(.{ .kind = .reorder, .index = idx, .target_index = target });
        return target;
    }

    // Keep the list length stable. Only the layers between the two positions
    // need to shift, including when undo restores a layer to the middle.
    fn move_layer(self: *AnnotationList, from: usize, to: usize) void {
        const items = self.items.items;
        const moved = items[from];
        if (from < to) {
            @memmove(items[from..to], items[from + 1 .. to + 1]);
        } else {
            @memmove(items[to + 1 .. from + 1], items[to..from]);
        }
        items[to] = moved;
    }

    pub fn can_undo(self: *const AnnotationList) bool {
        return self.undo_ops.items.len > 0;
    }

    pub fn can_redo(self: *const AnnotationList) bool {
        return self.redo_ops.items.len > 0;
    }

    pub fn undo(self: *AnnotationList, allocator: std.mem.Allocator) bool {
        return self.transfer(allocator, &self.undo_ops, &self.redo_ops, true);
    }

    pub fn redo(self: *AnnotationList, allocator: std.mem.Allocator) bool {
        return self.transfer(allocator, &self.redo_ops, &self.undo_ops, false);
    }

    // The same reversible operation moves between stacks without a deep copy.
    fn transfer(self: *AnnotationList, allocator: std.mem.Allocator, src: *std.ArrayList(HistoryOp), dst: *std.ArrayList(HistoryOp), reverse: bool) bool {
        if (src.items.len == 0) return false;
        dst.ensureUnusedCapacity(allocator, 1) catch return false;
        var op = src.pop().?;
        switch (op.kind) {
            .add, .delete => {
                if (op.snapshot) |item| {
                    // orderedRemove retained the original storage.
                    self.items.insertAssumeCapacity(op.index, item);
                    op.snapshot = null;
                } else op.snapshot = self.items.orderedRemove(op.index);
            },
            .edit => std.mem.swap(Annotation, &op.snapshot.?, &self.items.items[op.index]),
            .reorder => if (reverse) self.move_layer(op.target_index, op.index) else self.move_layer(op.index, op.target_index),
        }
        dst.appendAssumeCapacity(op);
        return true;
    }

    // Most previews only paint the transparent annotation layer. Multiply,
    // mosaic and lens also sample the original display behind it.
    pub fn needs_background(self: *const AnnotationList, live: ?*const Annotation) bool {
        for (0..self.items.items.len + @as(usize, @intFromBool(live != null))) |i| {
            const a = if (i < self.items.items.len) &self.items.items[i] else live.?;
            switch (a.tool) {
                .marker, .mosaic, .lens => return true,
                else => {},
            }
        }
        return false;
    }

    // Keep ordinary strokes local. Only spotlights and magnifiers use the
    // entire selection as part of their drawing geometry.
    pub fn preview_bounds(self: *const AnnotationList, live: ?*const Annotation, selection: Rect, scale: f32) Rect {
        var area = Rect{};
        const extra: i32 = @intFromFloat(@ceil(8 * scale));
        for (0..self.items.items.len + @as(usize, @intFromBool(live != null))) |i| {
            const a = if (i < self.items.items.len) &self.items.items[i] else live.?;
            if (a.tool == .spot or a.tool == .lens) return selection;
            var bounds = a.bounds(scale);
            if (a.tool == .text and a.text_utf8.items.len != 0 and a.text_box().is_empty()) {
                // Unmeasured text falls back to the native rasterizer.
                bounds.right = selection.right;
                bounds.bottom = @max(bounds.bottom, a.start.y + @as(i32, @intFromFloat(@ceil(a.effective_stroke_px(scale) * 2))));
            }
            area = area.unite(bounds.inflate(extra));
        }
        if (area.is_empty()) return .{};
        // Round outward to avoid reallocating on every one-pixel drag.
        area.left &= ~@as(i32, 31);
        area.top &= ~@as(i32, 31);
        area.right = (area.right + 31) & ~@as(i32, 31);
        area.bottom = (area.bottom + 31) & ~@as(i32, 31);
        return area.intersect(selection);
    }

    // Drawing over older shapes must not move them. Text and lens tools can
    // reselect their own objects without testing unrelated freehand paths.
    pub fn pick(self: *const AnnotationList, px: i32, py: i32, scale: f32, area: Rect, tool: ToolKind, picked: ?usize) ?usize {
        if (tool != .none and tool != .text and tool != .lens) {
            const i = picked orelse return null;
            if (i >= self.items.items.len) return null;
            return if (self.items.items[i].hit_test(px, py, scale)) i else null;
        }
        var spot: ?usize = null;
        var idx = self.items.items.len;
        while (idx > 0) {
            idx -= 1;
            const a = &self.items.items[idx];
            if (tool != .none and a.tool != tool) continue;
            if (a.tool == .lens and a.lens(area).display.contains(px, py)) return idx;
            if (!a.hit_test(px, py, scale)) continue;
            // A spotlight is transparent inside. Leave the annotations there editable.
            if (a.tool == .spot and Rect.from_corners(a.start, a.end).inflate(-4).contains(px, py)) {
                if (spot == null) spot = idx;
            } else return idx;
        }
        return spot;
    }

    const Spotlights = struct {
        items: []const Annotation,
        live: ?*const Annotation,

        pub fn next(self: *Spotlights) ?Rect {
            while (self.items.len > 0) {
                const a = &self.items[0];
                self.items = self.items[1..];
                if (a.tool == .spot) return Rect.from_corners(a.start, a.end);
            }
            const live = self.live orelse return null;
            self.live = null;
            return if (live.tool == .spot) Rect.from_corners(live.start, live.end) else null;
        }
    };

    // Render all annotations (applying spotlight holes first if any exist) onto dst.
    pub fn render_all(
        self: *const AnnotationList,
        live_anno: ?*const Annotation,
        dst: *const draw.Surface,
        src_bg: ?*const draw.Surface,
        scale: f32,
        platform: ?*const types.Platform,
    ) void {
        const holes = Spotlights{ .items = self.items.items, .live = live_anno };
        var scan = holes;
        if (scan.next() != null) draw.draw_spotlight(dst, holes);

        for (self.items.items) |*anno| {
            if (anno.tool != .spot) {
                anno.render(dst, src_bg, scale, platform);
            }
        }
        if (live_anno) |live| {
            if (live.tool == .lens) {
                draw.draw_frame(dst, Rect.from_corners(live.start, live.end), @intFromFloat(@max(2, @round(2 * scale))), live.color_rgb, 255);
            } else if (live.tool != .spot) {
                live.render(dst, src_bg, scale, platform);
            }
        }
    }
};
