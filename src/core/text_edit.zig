// Selection offsets are UTF-8 byte boundaries in the current text annotation.
const std = @import("std");
const types = @import("types.zig");
const annotation = @import("annotation.zig");

fn previous(text: []const u8, at: usize) usize {
    var i = at -| 1;
    while (i > 0 and text[i] & 0xc0 == 0x80) i -= 1;
    return i;
}

fn next(text: []const u8, at: usize) usize {
    if (at == text.len) return at;
    var i = at + 1;
    while (i < text.len and text[i] & 0xc0 == 0x80) i += 1;
    return i;
}

pub const Cursor = struct {
    anchor: usize = 0,
    offset: usize = 0,
    dragging: bool = false,
    // Group typing until another operation (e.g. a style change) intervenes.
    undo_len: ?usize = null,

    pub fn move(self: *Cursor, to: usize, extend: bool) void {
        self.offset = to;
        if (!extend) self.anchor = to;
    }

    // Find the nearest insertion point without measuring every character.
    pub fn hit(a: *const annotation.Annotation, platform: *const types.Platform, scale: f32, x: i32) usize {
        if (x <= a.start.x) return 0;
        const text = a.text_utf8.items;
        if (x >= a.end.x) return text.len;
        var lo: usize = 0;
        var hi = text.len;
        while (lo < hi) {
            var mid = previous(text, lo + (hi - lo) / 2 + 1);
            if (mid == lo) mid = next(text, lo);
            if (mid == hi) break;
            if (x < a.text_x(platform, scale, mid)) hi = mid else lo = mid;
        }
        return if (x - a.text_x(platform, scale, lo) < a.text_x(platform, scale, hi) - x) lo else hi;
    }

    pub fn replace(self: *Cursor, list: *annotation.AnnotationList, idx: usize, allocator: std.mem.Allocator, bytes: []const u8) bool {
        const first = @min(self.anchor, self.offset);
        const last = @max(self.anchor, self.offset);
        if (first == last and bytes.len == 0) return false;
        const a = &list.items.items[idx];
        const text = &a.text_utf8;
        const removed = last - first;
        text.ensureUnusedCapacity(allocator, bytes.len -| removed) catch return false;
        if (self.undo_len != list.undo_ops.items.len) {
            const before = a.clone(allocator) catch return false;
            list.record_edit(allocator, idx, before) catch return false;
            self.undo_len = list.undo_ops.items.len;
        }
        text.replaceRangeAssumeCapacity(first, removed, bytes);
        // Both native renderers lay out a single line. Keep words separated
        // when a pasted fragment contains tabs or line breaks.
        var end = first;
        for (bytes, 0..) |c, i| {
            if (c == '\n' and i != 0 and bytes[i - 1] == '\r') continue;
            text.items[end] = if (c < ' ') ' ' else c;
            end += 1;
        }
        if (end < first + bytes.len) text.replaceRangeAssumeCapacity(end, first + bytes.len - end, "");
        self.move(end, false);
        return true;
    }

    pub const Action = enum { none, move, delete };

    pub fn key(self: *Cursor, text: []const u8, event: *const types.KeyEvent, platform: *const types.Platform) Action {
        const shift = event.modifiers & types.MOD_SHIFT != 0;
        const cmd = event.modifiers & types.MOD_SUPER != 0;
        const shortcut = (cmd or event.modifiers & types.MOD_CTRL != 0) and event.modifiers & types.MOD_ALT == 0;
        const first = @min(self.anchor, self.offset);
        const last = @max(self.anchor, self.offset);
        if (shortcut and (event.key == .a or event.virtual_key == 'A')) {
            self.anchor = 0;
            self.offset = text.len;
        } else if (shortcut and (event.key == .c or event.virtual_key == 'C' or event.virtual_key == 'X')) {
            if (first == last) return .none;
            const copy = platform.clipboard_write_text orelse return .none;
            if (copy(platform.context, text[first..].ptr, last - first) and event.virtual_key == 'X') return .delete;
            return .none;
        } else switch (event.key) {
            .backspace, .delete => {
                if (first == last) self.anchor = if (event.key == .backspace) previous(text, first) else next(text, first);
                return .delete;
            },
            .left => self.move(if (cmd) 0 else if (!shift and first != last) first else previous(text, self.offset), shift),
            .right => self.move(if (cmd) text.len else if (!shift and first != last) last else next(text, self.offset), shift),
            .up => self.move(0, shift),
            .down => self.move(text.len, shift),
            else => switch (event.virtual_key) {
                36 => self.move(0, shift), // Home
                35 => self.move(text.len, shift), // End
                else => return .none,
            },
        }
        return .move;
    }
};
