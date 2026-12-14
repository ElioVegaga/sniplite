// Zlib stream for HDR PNG. A single previous match per hash, bounded
// Huffman codes and a stored-block fallback keep the working set small.
const std = @import("std");
const Deflate = @This();
const block_size = std.compress.flate.history_len;

window: [block_size * 2]u8 = undefined,
heads: [1 << 14]u16 = @splat(0),
matches: [block_size / 4]Match = undefined,
used: usize = 0,
base: u16 = 0,
history: usize = 0,
pitch: usize = 0,
carry: u8 = 0,
pending: u3 = 0,
adler: std.hash.Adler32 = .{},
writer: *std.Io.Writer,

pub fn init(self: *Deflate, w: *std.Io.Writer) !void {
    self.* = .{ .writer = w };
    try w.writeAll("\x78\x01");
}

pub fn write(self: *Deflate, row: []const u8) !void {
    self.pitch = row.len;
    var data = row;
    while (data.len != 0) {
        if (self.used == block_size) try self.block(false);
        const n = @min(data.len, block_size - self.used);
        @memcpy(self.window[block_size + self.used ..][0..n], data[0..n]);
        self.used += n;
        data = data[n..];
    }
}

pub fn finish(self: *Deflate) !void {
    try self.block(true);
    if (self.pending != 0) try self.writer.writeByte(self.carry);
    try self.writer.writeInt(u32, self.adler.adler, .big);
}

const Bits = struct {
    data: []u8,
    pos: usize = 0,
    carry: u8,
    pending: u3,

    fn emit(b: *Bits, bits: u32, width: u5) void {
        const value = (@as(u64, bits) << b.pending) | b.carry;
        const n = @as(u6, width) + b.pending;
        std.mem.writeInt(u64, b.data[b.pos..][0..8], value, .little);
        b.pos += n / 8;
        b.carry = @truncate(value >> (n & 56));
        b.pending = @truncate(n);
    }

    fn symbol(b: *Bits, code: u16) void {
        b.emit(code >> 4, @as(u4, @truncate(code)));
    }
};

const Match = struct { offset: u16, back: u16, len: u8 };

// RFC 1951 lengths use four base codes per extra bit, distances two.
// Keep both alphabets in one array: distances begin at offset 286.
fn pair(x: u16, comptime shift: u4) struct { u16, u4 } {
    if (shift == 2 and x == 255) return .{ 285, 0 };
    const n: u4 = @intCast((15 -| @clz(x)) -| shift);
    return .{ (if (shift == 2) @as(u16, 257) else 286) + (@as(u16, n) << shift) + (x >> n), n };
}

// Merge two sorted queues, then visit parents before children. Rescale
// only when the resulting lengths exceed our 12-bit code representation.
fn tree(freq: []u16, codes: []u16) void {
    var symbols: [286]u16 = undefined;
    var queue: [572]u16 = undefined;
    var count: usize = 0;
    @memset(codes, 0);
    for (freq, 0..) |n, i| {
        if (n == 0) continue;
        var pos = count;
        while (pos > 0 and freq[symbols[pos - 1]] > n) : (pos -= 1) symbols[pos] = symbols[pos - 1];
        symbols[pos] = @intCast(i);
        count += 1;
    }
    if (count <= 1) {
        codes[if (count == 0) 0 else symbols[0]] = 1;
        return;
    }
    var bins: [13]u16 = undefined;
    while (true) {
        @memset(&bins, 0);
        for (symbols[0..count], 0..) |sym, i| queue[i] = freq[sym];
        var leaf: usize = 0;
        var branch = count;
        const root = count * 2 - 2;
        for (count..root + 1) |i| {
            var sum: u16 = 0;
            for (0..2) |_| {
                const take_leaf = leaf < count and (branch == i or queue[leaf] <= queue[branch]);
                const next = if (take_leaf) leaf else branch;
                if (take_leaf) leaf += 1 else branch += 1;
                sum += queue[next];
                queue[next] = @intCast(i);
            }
            queue[i] = sum;
        }
        queue[root] = 0;
        var i = root;
        while (i > 0) {
            i -= 1;
            queue[i] = 1 + queue[queue[i]];
            if (i < count) {
                if (queue[i] > 12) break;
                bins[queue[i]] += 1;
                codes[symbols[i]] = queue[i];
            }
        } else break;
        for (freq) |*n| n.* = (n.* + 1) >> 1;
    }
    var base: u16 = 0;
    for (bins[1..]) |*n| {
        const end = base + n.*;
        n.* = base;
        base = end * 2;
    }
    for (codes) |*code| {
        const n = code.*;
        if (n == 0) continue;
        code.* = (@bitReverse(bins[n]) >> @intCast(16 - n)) << 4 | n;
        bins[n] += 1;
    }
}

// Code lengths 0..12 and the three run symbols all use four bits.
fn header(b: *Bits, codes: []const u16, final: bool) void {
    // Dynamic block with 286 length symbols, 30 distances and all 19 codes.
    b.emit(4 | @as(u32, @intFromBool(final)) | (29 << 3) | (29 << 8) | (15 << 13), 17);
    for ([_]u8{ 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 }) |sym| b.emit(if (sym >= 13 and sym <= 15) 0 else 4, 3);
    var i: usize = 0;
    while (i < codes.len) {
        const len: u4 = @truncate(codes[i]);
        var n: usize = 1;
        while (n < 138 and i + n < codes.len and codes[i + n] & 15 == len) n += 1;
        if (len == 0 and n >= 3) {
            b.emit(if (n >= 11) 15 else 7, 4);
            b.emit(@intCast(n - (if (n >= 11) @as(usize, 11) else 3)), if (n >= 11) 7 else 3);
        } else {
            b.emit(@bitReverse(len), 4);
            if (n >= 4) {
                n = @min(n, 7);
                b.emit(11, 4);
                b.emit(@intCast(n - 4), 2);
            } else n = 1;
        }
        i += n;
    }
}

fn block(self: *Deflate, final: bool) !void {
    const row = self.window[block_size..][0..self.used];
    self.adler.update(row);

    var freq: [316]u16 = @splat(0);
    var count: usize = 0;
    var i: usize = 0;
    while (i < row.len) {
        if (i + 4 <= row.len) {
            const key = std.mem.readInt(u32, row[i..][0..4], .little);
            const hash = (key *% 2654435761) >> 18;
            // Positions wrap every two blocks. Always validate the distance
            // and bytes before using an old entry in the single-slot table.
            const pos = self.base +% @as(u16, @intCast(i));
            const available = @min(block_size, self.history + i);
            var back = pos -% self.heads[hash];
            self.heads[hash] = pos;
            // Compare the preceding scanline before accepting a hash collision.
            if (i > 0 and row[i - 1] == row[i] and key == @as(u32, row[i]) * 0x01010101) {
                back = 1;
            } else if (self.pitch <= available and i + 8 <= row.len and
                std.mem.readInt(u64, row[i..][0..8], .little) ==
                    std.mem.readInt(u64, self.window[block_size + i - self.pitch ..][0..8], .little))
            {
                back = @intCast(self.pitch);
            }
            if (back != 0 and back <= available) {
                const prev = self.window[block_size + i - back ..];
                if (std.mem.readInt(u32, prev[0..4], .little) == key) {
                    const limit = @min(258, row.len - i);
                    var n: usize = 4;
                    while (n + 8 <= limit and std.mem.readInt(u64, prev[n..][0..8], .little) == std.mem.readInt(u64, row[i + n ..][0..8], .little)) n += 8;
                    while (n < limit and prev[n] == row[i + n]) n += 1;
                    const len: u8 = @intCast(n - 3);
                    self.matches[count] = .{ .offset = @intCast(i), .back = back - 1, .len = len };
                    count += 1;
                    freq[pair(len, 2)[0]] += 1;
                    freq[pair(back - 1, 1)[0]] += 1;
                    i += n;
                    continue;
                }
            }
        }
        freq[row[i]] += 1;
        i += 1;
    }
    freq[256] = 1; // End of block.

    var codes: [316]u16 = undefined;
    tree(freq[0..286], codes[0..286]);
    tree(freq[286..], codes[286..]);

    // Each literal fits in 12 bits, each four-byte or longer match in 42.
    const data = try self.writer.writableSliceGreedy(self.used * 3 / 2 + 256);
    var b = Bits{ .data = data, .carry = self.carry, .pending = self.pending };
    header(&b, &codes, final);
    i = 0;
    for (self.matches[0..count]) |m| {
        while (i < m.offset) : (i += 1) b.symbol(codes[row[i]]);
        const length = pair(m.len, 2);
        b.symbol(codes[length[0]]);
        b.emit(@as(u16, m.len) & ((@as(u16, 1) << length[1]) - 1), length[1]);
        const distance = pair(m.back, 1);
        b.symbol(codes[distance[0]]);
        b.emit(m.back & ((@as(u16, 1) << distance[1]) - 1), distance[1]);
        i += @as(usize, m.len) + 3;
    }
    while (i < row.len) : (i += 1) b.symbol(codes[row[i]]);
    b.symbol(codes[256]);

    // Incompressible pixels are smaller in a byte-aligned stored block.
    if (b.pos >= row.len + 4) {
        b = .{ .data = data, .carry = self.carry, .pending = self.pending };
        b.emit(@intFromBool(final), 3);
        const offset = b.pos + @as(usize, @intFromBool(b.pending != 0));
        const n: u16 = @intCast(row.len);
        std.mem.writeInt(u16, data[offset..][0..2], n, .little);
        std.mem.writeInt(u16, data[offset + 2 ..][0..2], ~n, .little);
        @memcpy(data[offset + 4 ..][0..row.len], row);
        b.pos = offset + 4 + row.len;
        b.carry = 0;
        b.pending = 0;
    }

    self.writer.advance(b.pos);
    self.carry = b.carry;
    self.pending = b.pending;
    if (!final) {
        @memcpy(self.window[0..block_size], row);
        self.history = block_size;
        self.base +%= block_size;
        self.used = 0;
    }
}
