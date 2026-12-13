//
// archive.zig
//
// Extend the pinned OCR ZIP without recompressing the models. All offsets
// stay relative to the ZIP, even when the portable executable precedes it.
//

const std = @import("std");
const Io = std.Io;
const mem = std.mem;
const zip = std.zip;
const flate = std.compress.flate;
const Archive = @This();

data: Io.Writer.Allocating,
directory: Io.Writer.Allocating,
end: zip.EndRecord,

pub fn init(arena: mem.Allocator, bytes: []const u8) !Archive {
    const n = @sizeOf(zip.EndRecord);
    if (bytes.len < n) return error.InvalidArchive;
    const end = mem.bytesToValue(zip.EndRecord, bytes[bytes.len - n ..][0..n]);
    const offset: usize = end.central_directory_offset;
    if (!mem.eql(u8, &end.signature, &zip.end_record_sig) or end.need_zip64() or
        end.comment_len != 0 or end.disk_number != 0 or end.central_directory_disk_number != 0 or
        end.record_count_disk != end.record_count_total or offset + end.central_directory_size != bytes.len - n)
        return error.InvalidArchive;

    var result = Archive{
        .data = try .initCapacity(arena, bytes.len + 512 * 1024),
        .directory = .init(arena),
        .end = end,
    };
    try result.data.writer.writeAll(bytes[0..offset]);
    try result.directory.writer.writeAll(bytes[offset .. bytes.len - n]);
    return result;
}

// Only the module, its license and the offline host are new entries.
// Fixed DOS timestamps make the generated manifest reproducible.
pub fn add(self: *Archive, name: []const u8, raw: []const u8) !void {
    const start = self.data.written().len;
    try self.data.writer.splatByteAll(0, @sizeOf(zip.LocalFileHeader));
    try self.data.writer.writeAll(name);
    const offset = self.data.written().len;
    var window: [flate.max_window_len]u8 = undefined;
    var encoder = try flate.Compress.init(&self.data.writer, &window, .raw, .best);
    try encoder.writer.writeAll(raw);
    try encoder.finish();

    const header = mem.zeroInit(zip.LocalFileHeader, .{
        .signature = zip.local_file_header_sig,
        .version_needed_to_extract = 20,
        .compression_method = .deflate,
        .last_modification_date = 0x21,
        .crc32 = std.hash.Crc32.hash(raw),
        .compressed_size = @as(u32, @intCast(self.data.written().len - offset)),
        .uncompressed_size = @as(u32, @intCast(raw.len)),
        .filename_len = @as(u16, @intCast(name.len)),
    });
    @memcpy(self.data.written()[start..][0..@sizeOf(zip.LocalFileHeader)], mem.asBytes(&header));
    const entry = mem.zeroInit(zip.CentralDirectoryFileHeader, .{
        .signature = zip.central_file_header_sig,
        .version_made_by = 20,
        .version_needed_to_extract = header.version_needed_to_extract,
        .compression_method = header.compression_method,
        .last_modification_date = header.last_modification_date,
        .crc32 = header.crc32,
        .compressed_size = header.compressed_size,
        .uncompressed_size = header.uncompressed_size,
        .filename_len = header.filename_len,
        .local_file_header_offset = @as(u32, @intCast(start)),
    });
    try self.directory.writer.writeAll(mem.asBytes(&entry));
    try self.directory.writer.writeAll(name);
    self.end.record_count_total = try std.math.add(u16, self.end.record_count_total, 1);
    self.end.record_count_disk = self.end.record_count_total;
}

pub fn finish(self: *Archive) ![]const u8 {
    self.end.central_directory_offset = @intCast(self.data.written().len);
    self.end.central_directory_size = @intCast(self.directory.written().len);
    try self.data.writer.writeAll(self.directory.written());
    try self.data.writer.writeAll(mem.asBytes(&self.end));
    return self.data.written();
}

pub fn digest(data: []const u8) [32]u8 {
    var hash: [32]u8 = undefined;
    std.crypto.hash.sha2.Sha256.hash(data, &hash, .{});
    return hash;
}

fn write_hash(w: *Io.Writer, hash: [32]u8) !void {
    try w.writeByte('{');
    for (hash) |byte| try w.print("0x{x:0>2},", .{byte});
    try w.writeByte('}');
}

// Generate the host's read-only file table. After adding the executable,
// walk the final ZIP again and compare every entry with the installer files.
pub fn manifest(io: Io, arena: mem.Allocator, file: Io.File, prefix: []const u8, ocr: Io.Dir, app: ?[]const u8) ![]const u8 {
    var buffer: [16384]u8 = undefined;
    var reader = file.reader(io, &buffer);
    var it = try zip.Iterator.init(&reader);
    var names: std.StringHashMapUnmanaged(void) = .empty;
    var header: Io.Writer.Allocating = .init(arena);
    var rows: Io.Writer.Allocating = .init(arena);
    const hash = digest(prefix);
    try header.writer.print(
        \\/* Generated from the verified offline package. */
        \\#define PACK_LENGTH {d}u
        \\#define PACK_FOLDER L"sniplite-ocr-{x}"
        \\static const BYTE packed_hash[32] =
    , .{ prefix.len, hash[0..6] });
    try write_hash(&header.writer, hash);
    try header.writer.writeAll(";\nstatic const ocr_file_t files[] = {\n");

    var found_app = false;
    const module = "sniplite-ocr.dll";
    while (try it.next()) |entry| {
        var path_buf: [128]u8 = undefined;
        const path = try entry.getFilename(&reader, &path_buf, .{});
        if (entry.compression_method != .deflate or entry.uncompressed_size > 32 * 1024 * 1024)
            return error.InvalidEntry;
        // Model buffers can be larger than the entire compressed bundle.
        const raw = try std.heap.page_allocator.alloc(u8, entry.uncompressed_size);
        defer std.heap.page_allocator.free(raw);
        var output = Io.Writer.fixed(raw);
        try entry.extractTo(&reader, &output);
        if (output.end != raw.len or std.hash.Crc32.hash(raw) != entry.crc32) return error.BadChecksum;
        if (mem.eql(u8, path, "sniplite.exe")) {
            if (found_app or entry.file_offset != prefix.len or !mem.eql(u8, app orelse return error.UnexpectedHost, raw))
                return error.InvalidHost;
            found_app = true;
            continue;
        }

        if (!mem.startsWith(u8, path, "ocr/") or path.len == 4) return error.InvalidName;
        const name = try arena.dupe(u8, path[4..]);
        for (name) |c| if (!std.ascii.isAlphanumeric(c) and mem.indexOfScalar(u8, "_.-", c) == null)
            return error.InvalidName;
        if (name[0] == '.' or (try names.getOrPut(arena, name)).found_existing) return error.InvalidName;
        try reader.seekTo(entry.file_offset);
        const local = try reader.interface.takeStruct(zip.LocalFileHeader, .little);
        const offset = entry.file_offset + @sizeOf(zip.LocalFileHeader) + local.filename_len + local.extra_len;
        if (offset + entry.compressed_size > prefix.len) return error.InvalidRange;
        if (app == null) {
            try ocr.writeFile(io, .{ .sub_path = name, .data = raw });
        } else {
            const installed = try ocr.readFileAlloc(io, name, std.heap.page_allocator, .limited(raw.len + 1));
            defer std.heap.page_allocator.free(installed);
            if (!mem.eql(u8, raw, installed)) return error.MismatchedInstallerFile;
        }

        // The loader opens files[0] as the OCR module.
        const w = if (mem.eql(u8, name, module)) &header.writer else &rows.writer;
        try w.print("    {{L\"{s}\", {d}, {d}, {d}, ", .{ name, offset, entry.compressed_size, raw.len });
        try write_hash(w, digest(raw));
        try w.writeAll("},\n");
    }
    if (!names.contains(module) or found_app != (app != null)) return error.MissingEntry;
    var files = ocr.iterate();
    while (try files.next(io)) |item| {
        if (item.kind != .file or !names.remove(item.name)) return error.UnexpectedOcrFile;
    }
    if (names.count() != 0) return error.MissingOcrFile;
    try header.writer.writeAll(rows.written());
    try header.writer.writeAll("};\n");
    return header.written();
}
