// Conservative damage regions for live annotation previews.
const std = @import("std");
const annotation = @import("annotation.zig");
const draw = @import("draw.zig");
const types = @import("types.zig");
const Point = types.Point;
const Rect = types.Rect;

// A moving frame changes only its perimeter. Keep the four strips
// separate through rasterization and upload, even on a 4K selection.
pub const Damage = struct {
    outer: Rect,
    inner: Rect = .{},
    shape: ?Shape = null,
    previous: ?Shape = null,

    pub fn combine(before: Damage, after: Damage) Damage {
        return .{ .outer = before.outer.unite(after.outer), .inner = before.inner.intersect(after.inner), .shape = after.shape, .previous = before.shape };
    }

    pub fn of(a: *const annotation.Annotation, scale: f32, live: bool, area: Rect) Damage {
        const box = Rect.from_corners(a.start, a.end);
        const pad: i32 = if (live) 0 else @intFromFloat(@ceil(6 * scale + 1));
        if (a.tool == .spot or a.tool == .rect or (live and a.tool == .lens)) {
            const stroke: i32 = if (a.tool == .spot or (a.tool == .rect and a.fill_style == .solid)) 0 else if (a.tool == .lens) @intFromFloat(@max(2, @round(2 * scale))) else @intFromFloat(@ceil(a.effective_stroke_px(scale)));
            return .{ .outer = box.inflate(pad), .inner = box.inflate(-@max(pad, stroke)) };
        }
        if (a.tool == .lens) return .{ .outer = box.unite(a.lens(area).display).inflate(pad) };
        if (live and a.tool == .mosaic) {
            // Noise cells are anchored to the top left, so the interior
            // is stable only while that corner stays at the press point.
            if (a.mosaic_seed != 0) return .{ .outer = box, .inner = if (box.left == a.start.x and box.top == a.start.y) box else .{} };
            // Complete cells sample the same frozen pixels on both frames.
            const block: i32 = @max(2, @as(i32, @intFromFloat(@round(a.effective_stroke_px(scale)))));
            return .{ .outer = box, .inner = box.inflate(-block) };
        }
        if (a.tool == .text) return .{ .outer = if (a.line_height == 0) area else a.bounds(scale).inflate(@max(8, pad)) };
        if (a.tool == .line or a.tool == .arrow or
            ((a.tool == .star or a.tool == .ellipse) and a.fill_style == .outline))
        {
            const sw = a.effective_stroke_px(scale);
            const radius = if (a.tool == .arrow) @max(10, sw * 2.1 + 2) else sw + 3;
            return .{ .outer = a.bounds(scale).inflate(pad), .shape = .{ .tool = a.tool, .a = a.start, .b = a.end, .pad = @max(pad, @as(i32, @intFromFloat(@ceil(radius)))), .handles = !live and (a.tool == .star or a.tool == .ellipse) } };
        }
        const xy = a.stroke_points.items;
        if (live and xy.len >= 2) {
            const x: i32 = @intFromFloat(xy[xy.len - 2]);
            const y: i32 = @intFromFloat(xy[xy.len - 1]);
            const radius: i32 = @intFromFloat(@ceil(a.effective_stroke_px(scale) * 0.5 + 2));
            return .{ .outer = (Rect{ .left = x, .top = y, .right = x + 1, .bottom = y + 1 }).inflate(radius) };
        }
        return .{ .outer = a.bounds(scale).inflate(pad) };
    }

    pub const Patches = [96]Rect;

    pub fn patches(self: Damage, area: Rect, out: *Patches) []const Rect {
        const r = self.outer.intersect(area);
        if (r.is_empty()) return out[0..0];
        if (self.shape != null and self.previous != null and r.width() * r.height() >= 256 * 1024) {
            var grid = Grid{ .box = r, .w = @divTrunc(r.width() + 31, 32), .h = @divTrunc(r.height() + 15, 16) };
            grid.mark(self.previous.?);
            grid.mark(self.shape.?);
            if (grid.spans(out)) |patches_out| return patches_out;
        }
        const i = self.inner.intersect(r);
        if (i.is_empty()) {
            out[0] = r;
            return out[0..1];
        }
        out[0] = .{ .left = r.left, .top = r.top, .right = r.right, .bottom = i.top };
        out[1] = .{ .left = r.left, .top = i.bottom, .right = r.right, .bottom = r.bottom };
        out[2] = .{ .left = r.left, .top = i.top, .right = i.left, .bottom = i.bottom };
        out[3] = .{ .left = i.right, .top = i.top, .right = r.right, .bottom = i.bottom };
        return out[0..4];
    }
};

const Shape = struct { tool: annotation.ToolKind, a: Point, b: Point, pad: i32, handles: bool };

fn f(v: i32) f32 {
    return @floatFromInt(v);
}

// A diagonal or hollow shape can fill a monitor's bounding box with
// almost no ink. Track coverage in 64 bytes and coalesce adjacent cells.
const Grid = struct {
    box: Rect,
    w: i32,
    h: i32,
    rows: [16]u32 = @splat(0),

    fn span(self: *Grid, row: usize, x0: f32, x1: f32, pad: i32) void {
        const left = @max(0, @as(i32, @intFromFloat(@floor(x0))) - pad - self.box.left);
        const right = @min(self.box.width(), @as(i32, @intFromFloat(@ceil(x1))) + pad + 1 - self.box.left);
        if (left >= right) return;
        const first: u5 = @intCast(@divTrunc(left, self.w));
        const last: u5 = @intCast(@divTrunc(right - 1, self.w));
        self.rows[row] |= (@as(u32, 0xffffffff) << first) & (@as(u32, 0xffffffff) >> (31 - last));
    }

    fn edge(self: *Grid, ax: f32, ay: f32, bx: f32, by: f32, pad: i32) void {
        const dy = by - ay;
        for (0..self.rows.len) |i| {
            const top = self.box.top + @as(i32, @intCast(i)) * self.h;
            if (top >= self.box.bottom) break;
            const y0 = @max(@min(ay, by), f(top - pad));
            const y1 = @min(@max(ay, by), f(top + self.h + pad));
            if (y0 > y1) continue;
            const x0 = if (dy == 0) ax else ax + (bx - ax) * ((y0 - ay) / dy);
            const x1 = if (dy == 0) bx else ax + (bx - ax) * ((y1 - ay) / dy);
            self.span(i, @min(x0, x1), @max(x0, x1), pad);
        }
    }

    fn mark(self: *Grid, shape: Shape) void {
        const r = Rect.from_corners(shape.a, shape.b);
        const pad = shape.pad;
        if (shape.handles) for (annotation.box_handles(r)) |p| self.edge(f(p.x), f(p.y), f(p.x), f(p.y), pad);
        switch (shape.tool) {
            .star => {
                var xy: [20]f32 = undefined;
                draw.star_vertices(r, &xy);
                var j: usize = 18;
                for (0..10) |k| {
                    const i = k * 2;
                    self.edge(xy[j], xy[j + 1], xy[i], xy[i + 1], pad);
                    j = i;
                }
            },
            .ellipse => {
                const cx = f(r.left + r.right) * 0.5;
                const cy = f(r.top + r.bottom) * 0.5;
                const rx = f(r.width()) * 0.5;
                const ry = f(r.height()) * 0.5;
                for (0..self.rows.len) |i| {
                    const top = self.box.top + @as(i32, @intCast(i)) * self.h;
                    if (top >= self.box.bottom) break;
                    const y0 = (f(top - pad) - cy) / ry;
                    const y1 = (f(top + self.h + pad) - cy) / ry;
                    if (y0 > 1 or y1 < -1) continue;
                    const near = @max(y0, -y1, 0);
                    const far = @max(-y0, y1);
                    const inner = rx * @sqrt(@max(0, 1 - far * far));
                    const outer = rx * @sqrt(@max(0, 1 - near * near));
                    self.span(i, cx - outer, cx - inner, pad);
                    self.span(i, cx + inner, cx + outer, pad);
                }
            },
            else => self.edge(f(shape.a.x), f(shape.a.y), f(shape.b.x), f(shape.b.y), pad),
        }
    }

    fn spans(self: *const Grid, out: *Damage.Patches) ?[]const Rect {
        var n: usize = 0;
        for (self.rows, 0..) |mask, i| {
            var bits = mask;
            const top = self.box.top + @as(i32, @intCast(i)) * self.h;
            while (bits != 0) {
                if (n == out.len) return null;
                const start: u5 = @intCast(@ctz(bits));
                const end = @as(i32, start) + @ctz(~(bits >> start));
                out[n] = .{ .left = self.box.left + @as(i32, start) * self.w, .top = top, .right = @min(self.box.right, self.box.left + end * self.w), .bottom = @min(self.box.bottom, top + self.h) };
                n += 1;
                bits &= bits +% (@as(u32, 1) << start);
            }
        }
        return out[0..n];
    }
};
