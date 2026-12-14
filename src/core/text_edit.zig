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
    preferred_x: ?i32 = null,
    group: enum { none, typing, deleting, cut } = .none,
    undo_len: usize = 0,

    pub fn move(self: *Cursor, to: usize, extend: bool) void {
        self.offset = to;
        if (!extend) self.anchor = to;
        self.preferred_x = null;
        self.group = .none;
    }

    // Find the nearest insertion point without measuring every character.
    pub fn hit(a: *const annotation.Annotation, platform: *const types.Platform, scale: f32, x: i32, y: i32) usize {
        const text = a.text_utf8.items;
        const line = @divFloor(y - a.start.y, a.row_height(scale));
        var lo: usize = 0;
        var hi = a.line_end(0);
        var i: i32 = 0;
        while (i < line and hi < text.len) : (i += 1) {
            lo = hi + 1;
            hi = a.line_end(lo);
        }
        if (x <= a.start.x) return lo;
        if (x >= a.end.x) return hi;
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
        // Start a new undo step when typing turns into deletion. Keep a run
        // of erases and the replacement typed immediately after it together.
        const cut = self.group == .cut;
        if (list.draft) {
            list.finish_text(allocator, true);
        } else if (self.group == .none or cut or self.undo_len != list.undo_ops.items.len or
            (self.group == .typing and bytes.len == 0))
        {
            const before = a.clone(allocator) catch return false;
            const count = list.undo_ops.items.len;
            list.record_edit(allocator, idx, before) catch return false;
            if (list.undo_ops.items.len > count) list.undo_ops.items[count].caret = self.offset;
        }
        text.replaceRangeAssumeCapacity(first, removed, bytes);
        // Unify CRLF, CR and Unicode line/paragraph separators as LF.
        var end = first;
        var i: usize = 0;
        while (i < bytes.len) : (i += 1) {
            var c = bytes[i];
            if (c == '\r') {
                if (i + 1 < bytes.len and bytes[i + 1] == '\n') i += 1;
                c = '\n';
            } else if (c == 0xe2 and i + 2 < bytes.len and bytes[i + 1] == 0x80 and
                (bytes[i + 2] == 0xa8 or bytes[i + 2] == 0xa9))
            {
                i += 2;
                c = '\n';
            } else if (c < ' ' and c != '\n') c = ' ';
            text.items[end] = c;
            end += 1;
        }
        if (end < first + bytes.len) text.replaceRangeAssumeCapacity(end, first + bytes.len - end, "");
        self.move(end, false);
        self.undo_len = list.undo_ops.items.len;
        self.group = if (bytes.len > 0) .typing else if (cut and text.items.len > 0) .none else .deleting;
        return true;
    }

    pub const Action = enum { none, move, delete };

    pub fn key(self: *Cursor, a: *const annotation.Annotation, event: *const types.KeyEvent, platform: *const types.Platform, scale: f32) Action {
        const text = a.text_utf8.items;
        const shift = event.modifiers & types.MOD_SHIFT != 0;
        const cmd = event.modifiers & types.MOD_SUPER != 0;
        const shortcut = (cmd or event.modifiers & types.MOD_CTRL != 0) and event.modifiers & types.MOD_ALT == 0;
        const first = @min(self.anchor, self.offset);
        const last = @max(self.anchor, self.offset);
        if (shortcut and (event.key == .a or event.virtual_key == 'A')) {
            self.move(text.len, true);
            self.anchor = 0;
        } else if (shortcut and (event.key == .c or event.virtual_key == 'C' or event.virtual_key == 'X')) {
            if (first == last) return .none;
            const copy = platform.clipboard_write_text orelse return .none;
            if (copy(platform.context, text[first..].ptr, last - first) and event.virtual_key == 'X') {
                self.group = .cut;
                return .delete;
            }
            return .none;
        } else switch (event.key) {
            .backspace, .delete => {
                if (first == last) self.anchor = if (event.key == .backspace) previous(text, first) else next(text, first);
                return .delete;
            },
            .left => self.move(if (cmd) a.line_start(self.offset) else if (!shift and first != last) first else previous(text, self.offset), shift),
            .right => self.move(if (cmd) a.line_end(self.offset) else if (!shift and first != last) last else next(text, self.offset), shift),
            .up, .down => {
                const up = event.key == .up;
                const y = a.line_y(scale, self.offset);
                const dy = a.row_height(scale);
                const x = self.preferred_x orelse a.text_x(platform, scale, self.offset);
                self.move(if (up and y == a.start.y) 0 else if (!up and y + dy >= a.end.y) text.len else hit(a, platform, scale, x, if (up) y - dy else y + dy), shift);
                self.preferred_x = x;
            },
            else => switch (event.virtual_key) {
                36 => self.move(if (shortcut) 0 else a.line_start(self.offset), shift), // Home
                35 => self.move(if (shortcut) text.len else a.line_end(self.offset), shift), // End
                else => return .none,
            },
        }
        return .move;
    }
};
