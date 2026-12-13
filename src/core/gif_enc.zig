//
// gif_enc.zig
//
// Compact, zero-dependency GIF89a animated screen-recording encoder in Zig.
// Uses a 6x6x6 RGB cube + 32-level grayscale global palette and standard LZW.
//

const std = @import("std");

const CLEAR_CODE: u16 = 256;
const EOI_CODE: u16 = 257;
const FIRST_FREE_CODE: u16 = 258;
const MAX_CODE: u16 = 4095;
const HASH_SIZE: usize = 8192;

// Streaming animated GIF89a encoder accumulating frames into a byte buffer.
pub const GifEncoder = struct {
    allocator: std.mem.Allocator,
    width: u16,
    height: u16,
    delay_cs: u16,
    out: std.ArrayList(u8) = .empty,
    frame_count: usize = 0,
    finished: bool = false,

    // Initialize GIF89a header, global 256-color palette, and NETSCAPE2.0 loop block.
    pub fn init(allocator: std.mem.Allocator, width: u16, height: u16, fps: u16) !GifEncoder {
        if (width == 0 or height == 0) return error.InvalidSize;
        var enc = GifEncoder{
            .allocator = allocator,
            .width = width,
            .height = height,
            .delay_cs = @max(@as(u16, 2), @divTrunc(@as(u16, 100), @max(fps, 1))),
        };
        errdefer enc.deinit();

        // Header + Logical Screen Descriptor (Global Color Table = 256 entries -> 0xF7).
        try enc.out.appendSlice(allocator, "GIF89a");
        try enc.write_u16(width);
        try enc.write_u16(height);
        try enc.out.appendSlice(allocator, &.{ 0xF7, 0x00, 0x00 });

        // 256-entry Global Color Table: 0..215 = 6x6x6 RGB cube, 216..247 = 32 grays, 248..255 = black.
        for (0..6) |r| {
            for (0..6) |g| {
                for (0..6) |b| {
                    try enc.out.appendSlice(allocator, &.{
                        @intCast(r * 51),
                        @intCast(g * 51),
                        @intCast(b * 51),
                    });
                }
            }
        }
        for (0..32) |i| {
            const v: u8 = @intCast((i * 255 + 15) / 31);
            try enc.out.appendSlice(allocator, &.{ v, v, v });
        }
        for (0..8) |_| {
            try enc.out.appendSlice(allocator, &.{ 0, 0, 0 });
        }

        // NETSCAPE2.0 infinite loop application extension.
        try enc.out.appendSlice(allocator, &.{
            0x21, 0xFF, 0x0B,
            'N',  'E',  'T',
            'S',  'C',  'A',
            'P',  'E',  '2',
            '.',  '0',  0x03,
            0x01, 0x00, 0x00,
            0x00,
        });
        return enc;
    }

    // Release internal byte buffer.
    pub fn deinit(self: *GifEncoder) void {
        self.out.deinit(self.allocator);
    }

    fn write_u16(self: *GifEncoder, v: u16) !void {
        try self.out.append(self.allocator, @truncate(v));
        try self.out.append(self.allocator, @truncate(v >> 8));
    }

    // Map one 32-bit BGRA pixel to its nearest global palette index (branchless fast path).
    inline fn quantize_bgra(px: u32) u8 {
        const b: u32 = px & 0xFF;
        const g: u32 = (px >> 8) & 0xFF;
        const r: u32 = (px >> 16) & 0xFF;
        // Prefer the 32-level grayscale ramp for near-neutral pixels (crisp UI & text!).
        const max_c = @max(r, @max(g, b));
        const min_c = @min(r, @min(g, b));
        if (max_c - min_c <= 10) {
            const lum = (r * 77 + g * 150 + b * 29) >> 8;
            return @intCast(216 + ((lum * 31 + 128) >> 8));
        }
        const rq = (r * 5 + 128) >> 8;
        const gq = (g * 5 + 128) >> 8;
        const bq = (b * 5 + 128) >> 8;
        return @intCast(rq * 36 + gq * 6 + bq);
    }

    // Append one top-down BGRA frame using standard LZW compression.
    pub fn add_frame(self: *GifEncoder, bgra: [*]const u32, stride_pixels: usize) !void {
        if (self.finished) return;

        // Graphic Control Extension (delay in centiseconds).
        try self.out.appendSlice(self.allocator, &.{ 0x21, 0xF9, 0x04, 0x04 });
        try self.write_u16(self.delay_cs);
        try self.out.appendSlice(self.allocator, &.{ 0x00, 0x00 });

        // Image Descriptor (full frame).
        try self.out.append(self.allocator, 0x2C);
        try self.write_u16(0);
        try self.write_u16(0);
        try self.write_u16(self.width);
        try self.write_u16(self.height);
        try self.out.append(self.allocator, 0x00);

        // LZW Minimum Code Size = 8.
        try self.out.append(self.allocator, 0x08);

        var hash_keys: [HASH_SIZE]u32 = @splat(0xFFFF_FFFF);
        var hash_vals: [HASH_SIZE]u16 = @splat(0);
        var next_code: u16 = FIRST_FREE_CODE;
        var code_bits: u5 = 9;

        var bit_buf: u32 = 0;
        var bit_cnt: u5 = 0;
        var sub_block: [255]u8 = undefined;
        var sub_len: usize = 0;

        const emit = struct {
            fn put(
                alloc: std.mem.Allocator,
                out: *std.ArrayList(u8),
                bb: *u32,
                bc: *u5,
                sb: *[255]u8,
                sl: *usize,
                code: u16,
                bits: u5,
            ) !void {
                bb.* |= @as(u32, code) << bc.*;
                bc.* += bits;
                while (bc.* >= 8) {
                    sb.*[sl.*] = @truncate(bb.*);
                    sl.* += 1;
                    bb.* >>= 8;
                    bc.* -= 8;
                    if (sl.* == 255) {
                        try out.append(alloc, 255);
                        try out.appendSlice(alloc, sb[0..255]);
                        sl.* = 0;
                    }
                }
            }
        }.put;

        try emit(self.allocator, &self.out, &bit_buf, &bit_cnt, &sub_block, &sub_len, CLEAR_CODE, code_bits);

        const w_u: usize = self.width;
        const h_u: usize = self.height;
        var prefix: u16 = quantize_bgra(bgra[0]);

        var y: usize = 0;
        while (y < h_u) : (y += 1) {
            const row = bgra + y * stride_pixels;
            var x: usize = if (y == 0) 1 else 0;
            while (x < w_u) : (x += 1) {
                const k: u8 = quantize_bgra(row[x]);
                const key: u32 = (@as(u32, prefix) << 8) | @as(u32, k);
                var slot: usize = ((key *% 2654435761) >> 19) & (HASH_SIZE - 1);
                var found: ?u16 = null;

                while (hash_keys[slot] != 0xFFFF_FFFF) {
                    if (hash_keys[slot] == key) {
                        found = hash_vals[slot];
                        break;
                    }
                    slot = (slot + 1) & (HASH_SIZE - 1);
                }

                if (found) |code| {
                    prefix = code;
                } else {
                    try emit(self.allocator, &self.out, &bit_buf, &bit_cnt, &sub_block, &sub_len, prefix, code_bits);
                    if (next_code <= MAX_CODE) {
                        hash_keys[slot] = key;
                        hash_vals[slot] = next_code;
                        next_code += 1;
                        if (next_code > (@as(u16, 1) << @intCast(code_bits)) and code_bits < 12) {
                            code_bits += 1;
                        }
                    } else {
                        try emit(self.allocator, &self.out, &bit_buf, &bit_cnt, &sub_block, &sub_len, CLEAR_CODE, code_bits);
                        @memset(&hash_keys, 0xFFFF_FFFF);
                        next_code = FIRST_FREE_CODE;
                        code_bits = 9;
                    }
                    prefix = k;
                }
            }
        }

        try emit(self.allocator, &self.out, &bit_buf, &bit_cnt, &sub_block, &sub_len, prefix, code_bits);
        try emit(self.allocator, &self.out, &bit_buf, &bit_cnt, &sub_block, &sub_len, EOI_CODE, code_bits);

        if (bit_cnt > 0) {
            sub_block[sub_len] = @truncate(bit_buf);
            sub_len += 1;
        }
        if (sub_len > 0) {
            try self.out.append(self.allocator, @intCast(sub_len));
            try self.out.appendSlice(self.allocator, sub_block[0..sub_len]);
        }
        try self.out.append(self.allocator, 0x00); // Block Terminator
        self.frame_count += 1;
    }

    // Finalize the GIF trailer byte (0x3B) and return the complete encoded bytes.
    pub fn finish(self: *GifEncoder) ![]const u8 {
        if (!self.finished) {
            try self.out.append(self.allocator, 0x3B);
            self.finished = true;
        }
        return self.out.items;
    }
};
