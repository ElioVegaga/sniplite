//
// stitcher.zig
//
// Bidirectional scrolling long-screenshot stitcher using 8-strip SIMD row hashing.
//

const std = @import("std");
const pixel = @import("pixel.zig");

pub const STRIP_COUNT = 8;
pub const MAX_CANVAS_ROWS = 32000;
pub const MAX_CANVAS_PIXELS = 40_000_000;

const HashSlot = struct {
    key: u32 = 0,
    count: i32 = 0,
    rows: [3]i32 = .{ 0, 0, 0 },
};

// Incremental row-matching stitcher for scrolling captures.
pub const Stitcher = struct {
    allocator: std.mem.Allocator,
    width: usize,
    height: usize,
    max_rows: usize,
    strip_start_x: usize,
    strip_width: usize,
    canvas: []u32,
    canvas_hashes: []u32,
    frame_hashes: []u32,
    prev_hashes: []u32,
    table: []HashSlot,
    votes: []i32,
    origin_row: i32,
    top_row: i32 = 0,
    bottom_row: i32 = 0,
    last_pos: i32 = 0,
    started: bool = false,
    lost: bool = false,
    full: bool = false,

    // Allocate stitcher buffers for frames of (width x height) pixels.
    pub fn init(allocator: std.mem.Allocator, width: usize, height: usize) !Stitcher {
        if (width < 16 or height < 16) return error.FrameTooSmall;

        const cap_rows = @min(MAX_CANVAS_ROWS, MAX_CANVAS_PIXELS / width);
        if (height > cap_rows) return error.FrameTooLarge;

        const strip_x0 = width / 16;
        const strip_w = @max((width - 2 * strip_x0) / STRIP_COUNT, 1);

        var table_size: usize = 1024;
        while (table_size < height * STRIP_COUNT * 6) table_size *= 2;

        const canvas = try allocator.alloc(u32, height * width);
        errdefer allocator.free(canvas);
        const canvas_hashes = try allocator.alloc(u32, height * STRIP_COUNT);
        errdefer allocator.free(canvas_hashes);
        const frame_hashes = try allocator.alloc(u32, height * STRIP_COUNT);
        errdefer allocator.free(frame_hashes);
        const prev_hashes = try allocator.alloc(u32, height * STRIP_COUNT);
        errdefer allocator.free(prev_hashes);
        const table = try allocator.alloc(HashSlot, table_size);
        errdefer allocator.free(table);
        const votes = try allocator.alloc(i32, height * 2 + 1);
        errdefer allocator.free(votes);

        @memset(prev_hashes, 0);

        return .{
            .allocator = allocator,
            .width = width,
            .height = height,
            .max_rows = cap_rows,
            .strip_start_x = strip_x0,
            .strip_width = strip_w,
            .canvas = canvas,
            .canvas_hashes = canvas_hashes,
            .frame_hashes = frame_hashes,
            .prev_hashes = prev_hashes,
            .table = table,
            .votes = votes,
            .origin_row = 0,
        };
    }

    // Release all stitcher buffers.
    pub fn deinit(self: *Stitcher) void {
        self.allocator.free(self.canvas);
        self.allocator.free(self.canvas_hashes);
        self.allocator.free(self.frame_hashes);
        self.allocator.free(self.prev_hashes);
        self.allocator.free(self.table);
        self.allocator.free(self.votes);
    }

    // Return total stitched height in rows so far.
    pub fn total_rows(self: *const Stitcher) usize {
        if (!self.started) return 0;
        return @intCast(self.bottom_row - self.top_row);
    }

    // Return a slice pointing to the stitched canvas rows [top_row..bottom_row).
    pub fn result_pixels(self: *const Stitcher) []const u32 {
        if (!self.started) return &.{};
        const start_row: usize = @intCast(self.origin_row + self.top_row);
        const rows = self.total_rows();
        return self.canvas[start_row * self.width .. (start_row + rows) * self.width];
    }

    // Hash all strips of a captured frame using the active CPU ASM hash kernel.
    fn hash_frame(self: *Stitcher, frame: [*]const u32, stride_pixels: usize) void {
        for (0..self.height) |y| {
            const row = frame + y * stride_pixels + self.strip_start_x;
            const out = self.frame_hashes[y * STRIP_COUNT ..];
            for (0..STRIP_COUNT) |s| {
                out[s] = pixel.row_hash_strip(row + s * self.strip_width, self.strip_width);
            }
        }
    }

    // Write one frame row into canvas row r and record its strip hashes.
    fn store_row(self: *Stitcher, canvas_r: i32, frame_row: [*]const u32, hashes: []const u32) void {
        const phys: usize = @intCast(self.origin_row + canvas_r);
        const dst = self.canvas[phys * self.width .. (phys + 1) * self.width];
        @memcpy(dst, frame_row[0..self.width]);
        const hdst = self.canvas_hashes[phys * STRIP_COUNT .. (phys + 1) * STRIP_COUNT];
        @memcpy(hdst, hashes[0..STRIP_COUNT]);
    }

    // Start with one frame. Grow toward the scrolling direction, leaving the
    // existing result intact if the allocator cannot extend either buffer.
    fn reserve_rows(self: *Stitcher, top: i32, bottom: i32) !void {
        const rows: usize = @intCast(bottom - top);
        if (rows > self.max_rows) return error.CanvasFull;
        const capacity = self.canvas.len / self.width;
        if (self.origin_row + top >= 0 and self.origin_row + bottom <= capacity) return;
        const room = @min(self.max_rows, @max(rows, capacity + capacity / 2));
        if (room > capacity) {
            self.canvas_hashes = try self.allocator.realloc(self.canvas_hashes, room * STRIP_COUNT);
            self.canvas = try self.allocator.realloc(self.canvas, room * self.width);
        }
        const extra: i32 = @intCast(room - rows);
        const origin = -top + if (top < self.top_row) extra else 0;
        if (origin == self.origin_row) return;
        const start: usize = @intCast(self.origin_row + self.top_row);
        const dest: usize = @intCast(origin + self.top_row);
        const len = self.total_rows();
        @memmove(self.canvas[dest * self.width ..][0 .. len * self.width], self.canvas[start * self.width ..][0 .. len * self.width]);
        @memmove(self.canvas_hashes[dest * STRIP_COUNT ..][0 .. len * STRIP_COUNT], self.canvas_hashes[start * STRIP_COUNT ..][0 .. len * STRIP_COUNT]);
        self.origin_row = origin;
    }

    // Feed a new captured frame into the stitcher; returns true if matched and merged.
    pub fn feed_frame(self: *Stitcher, frame: [*]const u32, stride_pixels: usize) bool {
        if (self.full or stride_pixels < self.width) return false;
        self.hash_frame(frame, stride_pixels);

        if (!self.started) {
            for (0..self.height) |y| {
                self.store_row(@intCast(y), frame + y * stride_pixels, self.frame_hashes[y * STRIP_COUNT ..]);
            }
            self.top_row = 0;
            self.bottom_row = @intCast(self.height);
            self.last_pos = 0;
            self.started = true;
            @memcpy(self.prev_hashes, self.frame_hashes);
            return true;
        }

        // Skip duplicate frames where almost every strip hash is unchanged.
        var unchanged: usize = 0;
        const total_strips = self.height * STRIP_COUNT;
        for (0..total_strips) |i| {
            if (self.frame_hashes[i] == self.prev_hashes[i]) unchanged += 1;
        }
        if (unchanged * 100 >= total_strips * 98) {
            self.lost = false;
            return false;
        }

        // Index canvas rows near last_pos in the open-addressed hash table.
        @memset(self.table, .{});
        const h_i32: i32 = @intCast(self.height);
        const search_lo = @max(self.top_row, self.last_pos - h_i32);
        const search_hi = @min(self.bottom_row, self.last_pos + 2 * h_i32);
        const mask = self.table.len - 1;

        var cr: i32 = search_lo;
        while (cr < search_hi) : (cr += 1) {
            const phys: usize = @intCast(self.origin_row + cr);
            const row_h = self.canvas_hashes[phys * STRIP_COUNT ..];
            for (0..STRIP_COUNT) |s| {
                const key = row_h[s];
                var slot_idx = (@as(usize, key) ^ (s * 0x9E3779B9)) & mask;
                while (true) {
                    const slot = &self.table[slot_idx];
                    if (slot.count == 0) {
                        slot.key = key;
                        slot.count = 1;
                        slot.rows[0] = cr;
                        break;
                    }
                    if (slot.key == key) {
                        if (slot.count < 3) {
                            slot.rows[@intCast(slot.count)] = cr;
                        }
                        slot.count += 1;
                        break;
                    }
                    slot_idx = (slot_idx + 1) & mask;
                }
            }
        }

        // Cast offset votes for rare hashes that moved relative to previous frame.
        @memset(self.votes, 0);
        for (0..self.height) |y| {
            const fy_hashes = self.frame_hashes[y * STRIP_COUNT ..];
            const py_hashes = self.prev_hashes[y * STRIP_COUNT ..];
            for (0..STRIP_COUNT) |s| {
                const key = fy_hashes[s];
                if (key == py_hashes[s]) continue; // Ignore static headers/sidebars.
                var slot_idx = (@as(usize, key) ^ (s * 0x9E3779B9)) & mask;
                while (true) {
                    const slot = &self.table[slot_idx];
                    if (slot.count == 0) break;
                    if (slot.key == key) {
                        if (slot.count <= 3) {
                            var k: usize = 0;
                            while (k < @as(usize, @intCast(slot.count))) : (k += 1) {
                                const delta = (slot.rows[k] - @as(i32, @intCast(y))) - self.last_pos;
                                if (delta >= -h_i32 and delta <= h_i32) {
                                    self.votes[@intCast(delta + h_i32)] += 1;
                                }
                            }
                        }
                        break;
                    }
                    slot_idx = (slot_idx + 1) & mask;
                }
            }
        }

        // Pick winning offset if it clearly beats the runner-up.
        var best_votes: i32 = 0;
        var second_votes: i32 = 0;
        var best_delta: i32 = 0;
        for (self.votes, 0..) |v, idx| {
            if (v > best_votes) {
                second_votes = best_votes;
                best_votes = v;
                best_delta = @as(i32, @intCast(idx)) - h_i32;
            } else if (v > second_votes) {
                second_votes = v;
            }
        }

        if (best_votes < 4 or best_votes < second_votes * 2) {
            self.lost = true;
            return false;
        }

        self.lost = false;
        const new_pos = self.last_pos + best_delta;
        const new_top = @min(self.top_row, new_pos);
        const new_bottom = @max(self.bottom_row, new_pos + h_i32);

        self.reserve_rows(new_top, new_bottom) catch {
            self.full = true;
            return false;
        };

        // Append newly revealed rows below bottom_row or prepend above top_row.
        for (0..self.height) |y| {
            const target_r = new_pos + @as(i32, @intCast(y));
            if (target_r < self.top_row or target_r >= self.bottom_row) {
                self.store_row(target_r, frame + y * stride_pixels, self.frame_hashes[y * STRIP_COUNT ..]);
            }
        }

        self.top_row = new_top;
        self.bottom_row = new_bottom;
        self.last_pos = new_pos;
        @memcpy(self.prev_hashes, self.frame_hashes);
        return true;
    }
};
