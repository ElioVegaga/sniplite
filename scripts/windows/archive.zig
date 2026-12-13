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
