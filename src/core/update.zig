//
// update.zig
//
// Release policy shared by the native downloaders. Only the UI thread owns State.
//

const std = @import("std");
const config = @import("config.zig");
const Locale = @import("i18n.zig").Locale;

pub const Status = enum(u32) {
    idle,
    checking,
    available,
    latest,
    downloading,
    network_error,
    invalid,
    busy,
    install_error,
};

const tag_prefix = "https://github.com/MrTangLuyao/sniplite/releases/tag/";

// Reject prereleases, trailing paths and oversized version components.
fn parse(text: []const u8) ?u64 {
    var value: u64 = 0;
    var parts = std.mem.splitScalar(u8, text, '.');
    for (0..3) |index| {
        const field = parts.next() orelse return if (index == 2) value << 16 else null;
        if (field.len == 0 or field.len > 5 or (field.len > 1 and field[0] == '0')) return null;
        var n: u32 = 0;
        for (field) |c| {
            if (!std.ascii.isDigit(c)) return null;
            n = n * 10 + (c - '0');
        }
        if (n > 65535) return null;
        value = (value << 16) | n;
    }
    return if (parts.next() == null) value else null;
}

// The console can check the same release without opening a profile or
// initializing a GUI. Only validated tags are returned to either host.
pub fn check_release(location: []const u8, result: *[24]u8) Status {
    result[0] = 0;
    if (!std.mem.startsWith(u8, location, tag_prefix ++ "v")) return .invalid;
    const tag = location[tag_prefix.len..];
    const remote = parse(tag[1..]) orelse return .invalid;
    @memcpy(result[0..tag.len], tag);
    result[tag.len] = 0;
    return if (remote <= comptime parse(config.version).?) .latest else .available;
}

pub const State = struct {
    status: Status = .idle,
    tag: [24]u8 = @splat(0),
    line: [128]u8 = undefined,

    pub fn running(self: *const State) bool {
        return self.status == .checking or self.status == .downloading;
    }

    pub fn ready(self: *const State) bool {
        return self.tag[0] != 0 and !self.running();
    }

    pub fn begin(self: *State, install: bool, tag: *[24]u8) bool {
        if (self.running() or (install and !self.ready())) return false;
        if (!install) self.tag[0] = 0;
        tag.* = self.tag;
        self.status = if (install) .downloading else .checking;
        return true;
    }

    pub fn checked(self: *State, location: []const u8) Status {
        const status = check_release(location, &self.tag);
        if (status != .available) self.tag[0] = 0;
        return status;
    }

    pub fn description(self: *State, l: Locale) []const u8 {
        return switch (self.status) {
            .idle => l.tr(.save_your_pins_before_updating),
            .checking => l.tr(.checking_for_updates),
            .available => std.fmt.bufPrint(&self.line, "{s}  {s}", .{ l.tr(.new_version_available), std.mem.sliceTo(&self.tag, 0) }) catch unreachable,
            .latest => l.tr(.you_re_up_to_date),
            .downloading => l.tr(.downloading_and_verifying),
            .network_error => l.tr(.update_unavailable_check_your_connection),
            .invalid => l.tr(.missing_or_invalid_update_try),
            .busy => l.tr(.finish_capture_or_recording_and),
            .install_error => l.tr(.cannot_install_check_folder_permissions),
        };
    }
};

// Require strings and integer sizes exactly as GitHub sends them. General
// coercions from arrays of numbers or floating point pull in f128 helpers.
const Text = struct {
    bytes: []const u8,

    pub fn jsonParse(allocator: std.mem.Allocator, source: anytype, _: std.json.ParseOptions) !Text {
        return switch (try source.nextAlloc(allocator, .alloc_if_needed)) {
            inline .string, .allocated_string => |s| .{ .bytes = s },
            else => error.UnexpectedToken,
        };
    }
};

const Size = struct {
    bytes: u32,

    pub fn jsonParse(_: std.mem.Allocator, source: anytype, _: std.json.ParseOptions) !Size {
        return switch (try source.next()) {
            .number => |n| .{ .bytes = try std.fmt.parseInt(u32, n, 10) },
            else => error.UnexpectedToken,
        };
    }
};

// Only use GitHub's digest for the exact tag and platform. Download locations
// are constructed locally, never taken from release notes or JSON links.
pub fn asset(json: []const u8, tag: []const u8, name: []const u8, sha: *[32]u8) u32 {
    const Asset = struct { name: Text, size: Size, digest: ?Text = null };
    const Release = struct { tag_name: Text, draft: bool, prerelease: bool, assets: []const Asset };
    var scratch: [16384]u8 = undefined;
    var buf = std.heap.FixedBufferAllocator.init(&scratch);
    const release = std.json.parseFromSliceLeaky(Release, buf.allocator(), json, .{ .ignore_unknown_fields = true }) catch return 0;
    if (!std.mem.eql(u8, tag, release.tag_name.bytes) or release.draft or release.prerelease) return 0;
    var size: u32 = 0;
    for (release.assets) |a| {
        if (!std.mem.eql(u8, name, a.name.bytes)) continue;
        const digest = (a.digest orelse return 0).bytes;
        if (size != 0 or a.size.bytes < 32768 or a.size.bytes > 16 * 1024 * 1024) return 0;
        if (digest.len != 71 or !std.mem.startsWith(u8, digest, "sha256:")) return 0;
        _ = std.fmt.hexToBytes(sha, digest[7..]) catch return 0;
        size = a.size.bytes;
    }
    return size;
}
