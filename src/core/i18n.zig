//
// i18n.zig
//
// One immutable catalog for the editor and the native menus. IDs index
// directly into the table, only host strings need a binary search.
//

const std = @import("std");
const config = @import("config.zig");
const catalog = @import("labels");
pub const StringId = catalog.Id;

pub fn language(value: anytype) config.Language {
    return if (value > 0 and value <= @backingInt(config.Language.es)) @fromBackingInt(@intCast(value)) else .system;
}

pub const Locale = struct {
    language: config.Language,

    pub fn from_id(id: u32) Locale {
        return .{ .language = language(id) };
    }

    pub fn tr(self: Locale, id: StringId) [:0]const u8 {
        return lookup(@backingInt(id), self.language);
    }

    // One name per editor action for both shortcuts and hover descriptions.
    pub fn editor_name(self: Locale, action: config.EditorAction) []const u8 {
        return switch (action) {
            .none => "",
            .copy => self.tr(.copy),
            .save => self.tr(.save),
            .pin => self.tr(.page_pin),
            .ocr => self.tr(.recognize_text),
            .ocr_copy => self.tr(.recognize_and_copy),
            .long => self.tr(.long_screenshot_other),
            .record => self.tr(.record_screen_other),
            .gif => self.tr(.record_gif),
            .size => self.tr(.selection_position_and_size),
            .undo => self.tr(.undo),
            .redo => self.tr(.redo),
            .all => self.tr(.select_whole_screen),
            .rect => self.tr(.rectangle),
            .ellipse => self.tr(.ellipse),
            .line => self.tr(.line),
            .arrow => self.tr(.arrow),
            .pen => self.tr(.pen),
            .marker => self.tr(.highlighter),
            .mosaic => self.tr(.mosaic),
            .text => self.tr(.text),
            .number => self.tr(.number),
            .spot => self.tr(.spotlight),
            .lens => self.tr(.magnifier),
            .color => self.tr(.copy_color),
        };
    }
};

const columns = 8;
// Keep compact offsets relative to each language, even beyond 64 KiB total.
var bases: [columns]usize = undefined;
// One past the final label, so a lookup never scans for its terminator.
var offsets: [columns][catalog.total + 1]u16 = undefined;
var strings: [catalog.size]u8 = undefined;
var ready = std.atomic.Value(u8).init(0);

extern "c" fn uncompress(dst: [*]u8, len: *usize, src: [*]const u8, n: usize) c_int;

// Windows shares the raw DEFLATE decoder with the optional OCR bundle.
fn unpack() bool {
    const bytes = catalog.packed_text;
    if (@import("builtin").os.tag == .macos) {
        var n: usize = strings.len;
        return uncompress(&strings, &n, bytes, bytes.len) == 0 and n == strings.len;
    }
    return snip_inflate(bytes[2..].ptr, bytes.len - 6, &strings, strings.len);
}

fn ensure_catalog() void {
    if (ready.load(.acquire) == 2) return;
    if (ready.cmpxchgStrong(0, 1, .acquire, .acquire) != null) {
        while (ready.load(.acquire) == 1) std.atomic.spinLoopHint();
        return;
    }
    if (!unpack()) unreachable;
    var i: usize = 0;
    for (&bases, &offsets) |*base, *column| {
        base.* = i;
        for (column[0..catalog.total]) |*offset| {
            offset.* = @intCast(i - base.*);
            i += (std.mem.indexOfScalar(u8, strings[i..], 0) orelse unreachable) + 1;
        }
        column[catalog.total] = @intCast(i - base.*);
    }
    std.debug.assert(i == strings.len);
    ready.store(2, .release);
}

fn lookup(row: usize, lang: config.Language) [:0]const u8 {
    ensure_catalog();
    const col: usize = @intCast(@max(0, @backingInt(lang) - 1));
    const start = bases[col] + offsets[col][row];
    const end = bases[col] + offsets[col][row + 1] - 1;
    return strings[start..end :0];
}

pub fn text(lang: config.Language, id: StringId) [*:0]const u8 {
    return (Locale{ .language = lang }).tr(id).ptr;
}

pub export fn snip_core_win_label(lang: u32, id: u32) callconv(.c) [*:0]const u8 {
    if (id >= catalog.total - catalog.shared) return "";
    return lookup(catalog.shared + id, language(lang)).ptr;
}

pub fn native(lang: config.Language, key: [*:0]const u8) [*:0]const u8 {
    if (lang == .en or lang == .system) return key;
    var left: usize = catalog.shared;
    var right: usize = catalog.total;
    const english = std.mem.span(key);
    while (left < right) {
        const i = (left + right) / 2;
        switch (std.mem.order(u8, lookup(i, .en), english)) {
            .eq => return lookup(i, lang).ptr,
            .lt => left = i + 1,
            .gt => right = i,
        }
    }
    return key;
}

export fn snip_inflate(src: [*]const u8, len: usize, dst: [*]u8, capacity: usize) bool {
    return @import("inflate.zig").inflate(src[0..len], dst[0..capacity]);
}
