//
// stitch_pages.zig
//
// Reserve address space in both directions. Only rows we write need backing.
//

const std = @import("std");
const os = @import("builtin").os.tag;
const windows = struct {
    const reserve = 0x2000;
    const commit = 0x1000;
    const release = 0x8000;
    const read_write = 0x04;

    extern "kernel32" fn VirtualAlloc(address: ?[*]u32, bytes: usize, flags: u32, access: u32) callconv(.winapi) ?[*]u32;
    extern "kernel32" fn VirtualFree(address: [*]u32, bytes: usize, flags: u32) callconv(.winapi) i32;
};

fn reserve(words: usize) ?[]u32 {
    const bytes = words * @sizeOf(u32);
    const ptr: [*]u32 = switch (os) {
        .windows => windows.VirtualAlloc(null, bytes, windows.reserve, windows.read_write) orelse return null,
        .macos, .linux => @ptrCast((std.posix.mmap(null, bytes, .{ .READ = true, .WRITE = true }, .{ .TYPE = .PRIVATE, .ANONYMOUS = true }, -1, 0) catch return null).ptr),
        else => return std.heap.page_allocator.alloc(u32, words) catch null,
    };
    return ptr[0..words];
}

pub fn release(memory: []u32) void {
    if (memory.len == 0) return;
    switch (os) {
        .windows => _ = windows.VirtualFree(memory.ptr, 0, windows.release),
        .macos, .linux => std.posix.munmap(@alignCast(std.mem.sliceAsBytes(memory))),
        else => std.heap.page_allocator.free(memory),
    }
}

fn commit(memory: []u32) bool {
    if (os != .windows) return true; // Anonymous mappings fault in on first write.
    return windows.VirtualAlloc(memory.ptr, memory.len * @sizeOf(u32), windows.commit, windows.read_write) != null;
}

pub const Pages = struct {
    pixels: []u32,
    hashes: []u32,
    offset: usize,

    // Retry with less headroom if the full virtual range is unavailable.
    // A failed commit during a scroll must leave all older rows untouched.
    pub fn init(width: usize, strips: usize, height: usize, capacity: usize) !Pages {
        var head = capacity - height;
        while (true) : (head /= 2) {
            if (try_range(width, strips, height, head)) |pages| return pages;
            if (head == 0) return error.OutOfMemory;
        }
    }

    fn try_range(width: usize, strips: usize, height: usize, head: usize) ?Pages {
        const rows = 2 * head + height;
        const pixels = reserve(rows * width) orelse return null;
        const hashes = reserve(rows * strips) orelse {
            release(pixels);
            return null;
        };
        const pages = Pages{ .pixels = pixels, .hashes = hashes, .offset = head };
        if (pages.extend(width, strips, head, height)) return pages;
        pages.deinit();
        return null;
    }

    pub fn deinit(self: Pages) void {
        release(self.pixels);
        release(self.hashes);
    }

    pub fn extend(self: Pages, width: usize, strips: usize, start: usize, count: usize) bool {
        return commit(self.hashes[start * strips ..][0 .. count * strips]) and
            commit(self.pixels[start * width ..][0 .. count * width]);
    }
};
