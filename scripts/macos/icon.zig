//
// icon.zig
//
// Wrap the original 32 and 256 pixel PNGs in ICNS without resampling.
//

const std = @import("std");
const Io = std.Io;
const mem = std.mem;

pub fn main(init: std.process.Init) !void {
    const arena = init.arena.allocator();
    const args = try init.minimal.args.toSlice(arena);
    if (args.len != 3) return error.ExpectedIconAndOutputPaths;
    const ico = try Io.Dir.cwd().readFileAlloc(init.io, args[1], arena, .limited(16 * 1024 * 1024));
    if (ico.len < 6 or !mem.eql(u8, ico[0..4], "\x00\x00\x01\x00")) return error.InvalidIcon;
    const count = mem.readInt(u16, ico[4..6], .little);
    const header_size = 6 + @as(usize, count) * 16;
    if (header_size > ico.len) return error.InvalidDirectory;

    var out: Io.Writer.Allocating = .init(arena);
    try out.writer.writeAll("icns\x00\x00\x00\x00");
    var entries = mem.window(u8, ico[6..header_size], 16, 16);
    while (entries.next()) |entry| {
        if (entry[0] != entry[1]) continue;
        const kind = switch (entry[0]) {
            32 => "icp5",
            0 => "ic08",
            else => continue,
        };
        const size = mem.readInt(u32, entry[8..12], .little);
        const start = mem.readInt(u32, entry[12..16], .little);
        if (start < header_size or start > ico.len or size > ico.len - start) return error.InvalidOffset;
        const png = ico[start..][0..size];
        if (!mem.startsWith(u8, png, "\x89PNG\r\n\x1a\n")) continue;
        try out.writer.writeAll(kind);
        try out.writer.writeInt(u32, size + 8, .big);
        try out.writer.writeAll(png);
    }
    const data = out.written();
    if (data.len == 8) return error.MissingPngIcon;
    mem.writeInt(u32, data[4..8], @intCast(data.len), .big);
    try Io.Dir.cwd().writeFile(init.io, .{ .sub_path = args[2], .data = data });
}
