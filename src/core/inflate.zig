// Raw DEFLATE for the embedded catalog and verified OCR archive. Both
// inputs and their exact destination sizes are known before decoding.
const std = @import("std");

const Bits = struct {
    bytes: []const u8,
    at: usize = 0,

    // A Huffman code crosses at most three input bytes. Zero padding is
    // for lookahead only. Consuming bits past the input always fails.
    fn peek(self: *Bits) u16 {
        const p = self.bytes[self.at / 8 ..];
        const word = if (p.len >= 4) std.mem.readInt(u32, p[0..4], .little) else blk: {
            var tail: u32 = 0;
            @memcpy(std.mem.asBytes(&tail)[0..p.len], p);
            break :blk std.mem.littleToNative(u32, tail);
        };
        return @truncate(word >> @as(u3, @truncate(self.at)));
    }

    fn read(self: *Bits, count: u4) ?u16 {
        if (count > self.bytes.len * 8 - self.at) return null;
        const value = self.peek() & ((@as(u16, 1) << count) - 1);
        self.at += count;
        return value;
    }
};

// Most codes fit in the small direct table. Retain canonical code ranges
// for the less frequent long symbols without a 32K-entry lookup table.
const Tree = struct {
    const width = 10;
    const size = 1 << width;
    fast: [size]u16,
    first: [16]u16,
    count: [16]u16,
    base: [16]u16,
    symbols: [288]u16,

    fn init(self: *Tree, lengths: []const u8) bool {
        @memset(&self.fast, 0);
        @memset(&self.count, 0);
        for (lengths) |n| self.count[n] += 1;
        self.base[0] = 0;
        var code: u16 = 0;
        var total: u16 = 0;
        for (1..16) |n| {
            self.first[n] = code;
            self.base[n] = total;
            total += self.count[n];
            const end = code + self.count[n];
            if (end > @as(u16, 1) << @intCast(n)) return false;
            code = end << 1;
        }
        // A single code (or an unused distance tree) can be incomplete.
        if (total > 1 and self.first[15] + self.count[15] != 1 << 15) return false;
        if (total == 1 and self.count[1] != 1) return false;
        var pos = self.base;
        for (lengths, 0..) |len, i| {
            if (len == 0) continue;
            const symbol: u16 = @intCast(i);
            self.symbols[pos[len]] = symbol;
            if (len <= width) {
                const rank = self.first[len] + (pos[len] - self.base[len]);
                const stride = @as(usize, 1) << @intCast(len);
                var key: usize = @bitReverse(rank) >> @intCast(16 - len);
                while (key < size) : (key += stride) self.fast[key] = symbol << 4 | len;
            }
            pos[len] += 1;
        }
        return true;
    }

    fn next(self: *Tree, bits: *Bits) ?u16 {
        const v = bits.peek();
        const entry = self.fast[v & (size - 1)];
        if (entry != 0) {
            if (entry & 15 > bits.bytes.len * 8 - bits.at) return null;
            bits.at += entry & 15;
            return entry >> 4;
        }
        const reversed = @bitReverse(v);
        for (width + 1..16) |n| {
            const rank = (reversed >> @intCast(16 - n)) -% self.first[n];
            if (rank >= self.count[n]) continue;
            if (n > bits.bytes.len * 8 - bits.at) return null;
            bits.at += n;
            return self.symbols[self.base[n] + rank];
        }
        return null;
    }
};

fn tables(bits: *Bits, fixed: bool, lit: *Tree, dist: *Tree) bool {
    var lengths: [320]u8 = undefined;
    if (fixed) {
        @memset(lengths[0..144], 8);
        @memset(lengths[144..256], 9);
        @memset(lengths[256..280], 7);
        @memset(lengths[280..288], 8);
        @memset(lengths[288..], 5);
        return lit.init(lengths[0..288]) and dist.init(lengths[288..]);
    }

    const literals: usize = (bits.read(5) orelse return false) + 257;
    const total: usize = literals + (bits.read(5) orelse return false) + 1;
    const count: usize = (bits.read(4) orelse return false) + 4;
    if (literals > 286 or total > literals + 30) return false;
    const order = [_]u8{ 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    var codes: [19]u8 = @splat(0);
    for (order[0..count]) |i| codes[i] = @intCast(bits.read(3) orelse return false);
    if (!lit.init(&codes)) return false;

    var at: usize = 0;
    while (at < total) {
        const v = lit.next(bits) orelse return false;
        if (v < 16) {
            lengths[at] = @intCast(v);
            at += 1;
        } else {
            if (v == 16 and at == 0) return false;
            const extra: u4 = if (v == 16) 2 else if (v == 17) 3 else 7;
            const repeat: usize = (bits.read(extra) orelse return false) + @as(usize, if (v == 18) 11 else 3);
            if (repeat > total - at) return false;
            @memset(lengths[at..][0..repeat], if (v == 16) lengths[at - 1] else 0);
            at += repeat;
        }
    }
    return lengths[256] != 0 and lit.init(lengths[0..literals]) and dist.init(lengths[literals..total]);
}

// Lengths have four base codes per extra bit and distances have two.
// Return their zero-based value before the respective +3 and +1 bias.
fn expand(bits: *Bits, code: u16, comptime shift: u4) ?usize {
    const extra: u4 = @intCast((code >> shift) -| 1);
    const base: usize = (@as(usize, 1) << shift) + (code & ((1 << shift) - 1));
    return if (extra == 0) code else (base << extra) + (bits.read(extra) orelse return null);
}

pub fn inflate(input: []const u8, out: []u8) bool {
    if (input.len > std.math.maxInt(usize) / 8) return false;
    var bits = Bits{ .bytes = input };
    var at: usize = 0;
    var final = false;
    while (!final) {
        const header = bits.read(3) orelse return false;
        final = header & 1 != 0;
        const kind = header >> 1;
        if (kind == 3) return false;
        if (kind == 0) {
            const p = (bits.at + 7) / 8;
            if (input.len - p < 4) return false;
            const n = std.mem.readInt(u16, input[p..][0..2], .little);
            if (n != ~std.mem.readInt(u16, input[p + 2 ..][0..2], .little) or
                n > input.len - p - 4 or n > out.len - at) return false;
            @memcpy(out[at..][0..n], input[p + 4 ..][0..n]);
            at += n;
            bits.at = (p + 4 + n) * 8;
            continue;
        }

        var lit: Tree = undefined;
        var dist: Tree = undefined;
        if (!tables(&bits, kind == 1, &lit, &dist)) return false;
        while (true) {
            const code = lit.next(&bits) orelse return false;
            if (code == 256) break;
            if (code < 256) {
                if (at == out.len) return false;
                out[at] = @intCast(code);
                at += 1;
                continue;
            }
            if (code > 285) return false;
            const n: usize = if (code == 285) 258 else 3 + (expand(&bits, code - 257, 2) orelse return false);
            const d = dist.next(&bits) orelse return false;
            if (d > 29) return false;
            const back = 1 + (expand(&bits, d, 1) orelse return false);
            if (back > at or n > out.len - at) return false;
            if (back >= n) {
                @memcpy(out[at..][0..n], out[at - back ..][0..n]);
            } else if (back == 1) {
                @memset(out[at..][0..n], out[at - 1]);
            } else {
                for (0..n) |i| out[at + i] = out[at - back + i];
            }
            at += n;
        }
    }
    return at == out.len and (bits.at + 7) / 8 == input.len;
}
