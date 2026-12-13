//
// hdr_png.zig
//
// Export linear scRGB as RGB16 PNG with full-range BT.2020 / ST 2084.
// Only the HDR export path allocates a transfer table and a deflate window.
//

const std = @import("std");
const Rotation = @import("rotation.zig").Rotation;
const types = @import("types.zig");
const flate = std.compress.flate;
const Buffer = std.Io.Writer.Allocating;
const Rgb = @Vector(3, f32);

// Use the top eight mantissa bits and interpolate the remaining fraction.
// A linear table undersamples the dark end of the PQ curve.
const Pq = struct {
    const low = 127 - 34;
    const high = 127 + 7;
    values: [(high - low) * 256 + 1]f32,

    fn init(self: *Pq) void {
        for (&self.values, 0..) |*value, i| {
            const bits: u32 = @intCast((low * 256 + i) << 15);
            const linear: f32 = @bitCast(bits);
            const l = @exp2(@log2(@as(f64, linear) / 125.0) * (2610.0 / 16384.0));
            const e = (3424.0 / 4096.0 + 2413.0 / 128.0 * l) / (1.0 + 2392.0 / 128.0 * l);
            value.* = @floatCast(65535.0 * @exp2(@log2(e) * (2523.0 / 32.0)));
        }
    }

    inline fn encode(self: *const Pq, linear: f32) u16 {
        if (!(linear >= 0x1p-34)) return 0;
        if (linear >= 125.0) return 65535;
        const bits: u32 = @bitCast(linear);
        const idx = (bits >> 15) - low * 256;
        const t = @as(f32, @floatFromInt(bits & 32767)) / 32768.0;
        const a = self.values[idx];
        return @intFromFloat(a + t * (self.values[idx + 1] - a) + 0.5);
    }
};

fn linearize(v: f32) f32 {
    if (v <= 0.04045) return v / 12.92;
    return @exp2(@log2((v + 0.055) / 1.055) * 2.4);
}

// Source is premultiplied sRGB. Composite in linear light at SDR reference white.
fn composite(bg: Rgb, px: u32) Rgb {
    const alpha = px >> 24;
    if (alpha == 0) return bg;
    const a: f32 = @floatFromInt(alpha);
    var rgb: Rgb = undefined;
    inline for (0..3) |c| {
        const channel: f32 = @floatFromInt((px >> (16 - c * 8)) & 255);
        rgb[c] = linearize(@min(1, channel / a));
    }
    const fg = rgb * @as(Rgb, @splat((203.0 / 80.0) * (a / 255.0)));
    if (alpha == 255) return fg;
    return bg * @as(Rgb, @splat(1.0 - a / 255.0)) + fg;
}

inline fn convert(rgb: Rgb) Rgb {
    // Preserve negative channels until after the primary conversion.
    return @as(Rgb, @splat(rgb[0])) * Rgb{ 0.6274039, 0.0690973, 0.0163914 } +
        @as(Rgb, @splat(rgb[1])) * Rgb{ 0.3292830, 0.9195404, 0.0880133 } +
        @as(Rgb, @splat(rgb[2])) * Rgb{ 0.0433131, 0.0113623, 0.8955953 };
}

fn finish_chunk(out: *Buffer, offset: usize) !void {
    const bytes = out.written()[offset..];
    if (bytes.len - 8 > 0x7fffffff) return error.TooLarge;
    std.mem.writeInt(u32, bytes[0..4], @intCast(bytes.len - 8), .big);
    try out.writer.writeInt(u32, std.hash.Crc32.hash(bytes[4..]), .big);
}

pub fn encode(alloc: std.mem.Allocator, disp: *const types.Display, rect: types.Rect, rotation: Rotation, overlay: ?[]const u32) ![]u8 {
    const pixels = disp.hdr_rgba16f orelse return error.NoHdr;
    if (rect.left < 0 or rect.top < 0 or rect.right > disp.pixel_width or rect.bottom > disp.pixel_height or
        rect.is_empty() or disp.hdr_stride_pixels < disp.pixel_width) return error.InvalidCrop;
    const width: usize = @intCast(rect.width());
    const height: usize = @intCast(rect.height());
    if (overlay) |layer| if (layer.len != width * height) return error.InvalidLayer;

    var out: Buffer = .init(alloc);
    defer out.deinit();
    const w = &out.writer;
    try w.writeAll("\x89PNG\r\n\x1a\n");
    try w.writeAll("\x00\x00\x00\x00IHDR");
    try w.writeInt(u32, @intCast(width), .big);
    try w.writeInt(u32, @intCast(height), .big);
    try w.writeAll(&.{ 16, 2, 0, 0, 0 });
    try finish_chunk(&out, 8);
    const cicp = out.written().len;
    try w.writeAll("\x00\x00\x00\x00cICP\x09\x10\x00\x01");
    try finish_chunk(&out, cicp);
    const idat = out.written().len;
    try w.writeAll("\x00\x00\x00\x00IDAT");

    const table = try alloc.create(Pq);
    defer alloc.destroy(table);
    table.init();
    const row = try alloc.alloc(u8, width * 6 + 1);
    defer alloc.free(row);
    const window = try alloc.alloc(u8, flate.max_window_len);
    defer alloc.free(window);
    const compressor = try alloc.create(flate.Compress);
    defer alloc.destroy(compressor);
    compressor.* = try flate.Compress.init(w, window, .zlib, .fastest);
    const pitch: usize = @intCast(disp.hdr_stride_pixels);
    const first = @as(usize, @intCast(rect.top)) * pitch + @as(usize, @intCast(rect.left));

    const full = types.Rect{ .right = disp.pixel_width, .bottom = disp.pixel_height };
    row[0] = 1; // PNG Sub, bytewise even for 16-bit samples.
    for (0..height) |y| {
        const src = pixels[(first + y * pitch) * 4 ..];
        var previous: [6]u8 = @splat(0);
        for (0..width) |x| {
            var rgb: Rgb = undefined;
            if (rotation.radians == 0) {
                inline for (0..3) |c| rgb[c] = @floatCast(@as(f16, @bitCast(src[x * 4 + c])));
            } else {
                const p = rotation.sample(rect, full, @intCast(x), @intCast(y));
                const idx = p.indices(pitch);
                inline for (0..3) |c| {
                    var v: [4]f32 = undefined;
                    inline for (0..4) |k| v[k] = @floatCast(@as(f16, @bitCast(pixels[idx[k] * 4 + c])));
                    rgb[c] = p.interpolate(v);
                }
            }
            if (overlay) |layer| rgb = composite(rgb, layer[y * width + x]);
            const wide = convert(rgb);
            var sample: [6]u8 = undefined;
            inline for (0..3) |c| std.mem.writeInt(u16, sample[2 * c ..][0..2], table.encode(wide[c]), .big);
            inline for (0..6) |c| row[1 + x * 6 + c] = sample[c] -% previous[c];
            previous = sample;
        }
        try compressor.writer.writeAll(row);
    }
    try compressor.finish();
    try finish_chunk(&out, idat);
    try w.writeAll("\x00\x00\x00\x00IEND\xae\x42\x60\x82");
    return out.toOwnedSlice();
}
