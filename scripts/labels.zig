//
// labels.zig
//
// Build one catalog for the editor and the selected native host.
//

const std = @import("std");
const mem = std.mem;
const Io = std.Io;
const columns = 8;

const Row = struct {
    key: []const u8,
    text: [columns][]const u8,

    fn less_than(_: void, a: Row, b: Row) bool {
        return mem.lessThan(u8, a.key, b.key);
    }
};

// The native formatters consume the same arguments in every language.
// A literal percent in a label such as "Reset zoom (100%)" is ordinary text.
fn next_format(rest: *[]const u8) []const u8 {
    while (mem.indexOfScalar(u8, rest.*, '%')) |pos| {
        const start = rest.*[pos..];
        rest.* = start[1..];
        var tail = mem.trimStart(u8, rest.*, "-+0123456789.");
        if (mem.startsWith(u8, tail, "ll")) {
            tail = tail[2..];
        } else if (tail.len > 0 and mem.indexOfScalar(u8, "lzh", tail[0]) != null) {
            tail = tail[1..];
        }
        if (tail.len == 0 or mem.indexOfScalar(u8, "diuUvxXfsSc@%", tail[0]) == null) continue;
        rest.* = tail[1..];
        return start[0 .. start.len - rest.len];
    }
    return "";
}

fn check_formats(english: []const u8, translation: []const u8) !void {
    var a = english;
    var b = translation;
    while (true) {
        const spec = next_format(&a);
        if (!mem.eql(u8, spec, next_format(&b))) return error.MismatchedFormatArguments;
        if (spec.len == 0) break;
    }
}

fn parse_row(arena: mem.Allocator, line: []const u8, keyed: bool) !Row {
    if (mem.indexOfScalar(u8, line, 0) != null or !std.unicode.utf8ValidateSlice(line))
        return error.InvalidText;
    var fields = mem.splitScalar(u8, line, '\t');
    var row: Row = undefined;
    if (keyed) {
        row.key = fields.next() orelse return error.MissingIdentifier;
        if (row.key.len == 0 or !std.ascii.isLower(row.key[0]) or !std.zig.isValidId(row.key))
            return error.InvalidIdentifier;
        for (row.key) |c| if (std.ascii.isUpper(c)) return error.InvalidIdentifier;
    }
    for (&row.text, 0..) |*text, col| {
        const value = fields.next() orelse return error.ExpectedEightTranslations;
        if (value.len == 0) return error.EmptyTranslation;
        text.* = value;
        if (mem.indexOfScalar(u8, value, '\\') != null) {
            const lines = try mem.replaceOwned(u8, arena, value, "\\n", "\n");
            text.* = try mem.replaceOwned(u8, arena, lines, "\\t", "\t");
        }
        if (!keyed and col != 0) try check_formats(row.text[0], text.*);
    }
    if (fields.next() != null) return error.ExpectedEightTranslations;
    if (!keyed) row.key = row.text[0];
    return row;
}

fn read_table(io: Io, arena: mem.Allocator, path: []const u8, keyed: bool) ![]Row {
    const data = try Io.Dir.cwd().readFileAlloc(io, path, arena, .limited(1024 * 1024));
    var lines = mem.splitScalar(u8, data, '\n');
    var rows: std.ArrayList(Row) = .empty;
    var keys: std.StringHashMapUnmanaged(void) = .empty;
    var number: usize = 0;
    while (lines.next()) |raw| {
        number += 1;
        const line = mem.trimEnd(u8, raw, "\r");
        if (line.len == 0 or mem.startsWith(u8, line, "# ")) continue;
        errdefer std.log.err("{s}:{d}: invalid translation row", .{ path, number });
        const row = try parse_row(arena, line, keyed);
        if ((try keys.getOrPut(arena, row.key)).found_existing) return error.DuplicateKey;
        try rows.append(arena, row);
    }
    // The editor uses the original row IDs. Native callers search by English text.
    if (!keyed) mem.sort(Row, rows.items, {}, Row.less_than);
    return rows.items;
}

pub fn main(init: std.process.Init) !void {
    const arena = init.arena.allocator();
    const args = try init.minimal.args.toSlice(arena);
    if (args.len != 5 and args.len != 6) return error.ExpectedSharedNativeAndOutputPaths;
    const shared = try read_table(init.io, arena, args[1], true);
    const native = try read_table(init.io, arena, args[2], false);

    // Windows C callers refer directly to the same sorted native rows.
    // Punctuation delimits words. Duplicate identifiers fail the C build.
    if (args.len == 6) {
        var header: Io.Writer.Allocating = .init(arena);
        try header.writer.writeAll("#pragma once\nenum {\n");
        for (native) |row| {
            try header.writer.writeAll("    WL");
            var sep = true;
            for (row.key) |byte| {
                if (!std.ascii.isAlphanumeric(byte)) {
                    sep = true;
                    continue;
                }
                if (sep) try header.writer.writeByte('_');
                try header.writer.writeByte(std.ascii.toUpper(byte));
                sep = false;
            }
            try header.writer.writeAll(",\n");
        }
        try header.writer.writeAll("};\n");
        try Io.Dir.cwd().writeFile(init.io, .{ .sub_path = args[5], .data = header.written() });
    }

    const flate = std.compress.flate;
    var compressed = try Io.Writer.Allocating.initCapacity(arena, 32 * 1024);
    var window: [flate.max_window_len]u8 = undefined;
    var encoder = try flate.Compress.init(&compressed.writer, &window, .zlib, .best);
    var size: usize = 0;
    for (0..columns) |col| {
        const base = size;
        for ([_][]const Row{ shared, native }) |table| {
            for (table) |row| {
                size += row.text[col].len + 1;
                if (size - base > std.math.maxInt(u16)) return error.CatalogTooLarge;
                try encoder.writer.writeAll(row.text[col]);
                try encoder.writer.writeByte(0);
            }
        }
        // Start a new Huffman table when the script changes. Keep the same
        // dictionary across English, Chinese/Japanese, Korean and Latin text.
        if (col == 0 or col == 3 or col == 4) try encoder.writer.flush();
    }
    try encoder.finish();

    var output: Io.Writer.Allocating = .init(arena);
    try output.writer.writeAll("pub const Id = enum(u16) {\n");
    for (shared) |row| try output.writer.print("    {s},\n", .{row.key});
    try output.writer.print(
        \\}};
        \\pub const shared = {d};
        \\pub const total = {d};
        \\pub const size = {d};
        \\pub const packed_text = @embedFile("labels.zlib");
        \\
    , .{ shared.len, shared.len + native.len, size });
    try Io.Dir.cwd().writeFile(init.io, .{ .sub_path = args[3], .data = output.written() });
    try Io.Dir.cwd().writeFile(init.io, .{ .sub_path = args[4], .data = compressed.written() });
}
