//
// ocr_table.zig
//
// Column-preserving OCR table formatter ported from original sniplite ocr_table.c.
//

const std = @import("std");
const types = @import("types.zig");

const Rect = types.Rect;

// Single recognized OCR line with pixel bounding box and UTF-8 text.
pub const OcrLine = struct {
    rect: Rect,
    text: []const u8,
};

const Span = struct {
    x0: i32,
    x1: i32,
};

// Compute median line height across all OCR lines.
fn median_height(lines: []const OcrLine) i32 {
    if (lines.len == 0) return 1;
    var hist: [256]usize = @splat(0);
    for (lines) |l| {
        const h = @max(0, @min(l.rect.height(), 255));
        hist[@intCast(h)] += 1;
    }
    const half = (lines.len + 1) / 2;
    var seen: usize = 0;
    for (0..256) |h| {
        seen += hist[h];
        if (seen >= half) return @max(@as(i32, @intCast(h)), 1);
    }
    return 1;
}

// Sort spans by left edge x0 using shell sort (zero extra heap allocation).
fn sort_spans(spans: []Span) void {
    var gap = spans.len / 2;
    while (gap > 0) : (gap /= 2) {
        var i = gap;
        while (i < spans.len) : (i += 1) {
            const v = spans[i];
            var j = i;
            while (j >= gap and spans[j - gap].x0 > v.x0) : (j -= gap) {
                spans[j] = spans[j - gap];
            }
            spans[j] = v;
        }
    }
}

// Format OCR lines into tab-separated table rows when column structure is detected.
pub fn format_ocr_output(allocator: std.mem.Allocator, lines: []const OcrLine) ![]u8 {
    var out: std.ArrayList(u8) = .empty;
    errdefer out.deinit(allocator);
    if (lines.len == 0) return out.toOwnedSlice(allocator);

    const tall = median_height(lines);

    // Group lines into visual rows based on vertical midpoint overlap.
    const row_ids = try allocator.alloc(usize, lines.len);
    defer allocator.free(row_ids);
    const order = try allocator.alloc(usize, lines.len);
    defer allocator.free(order);
    for (0..lines.len) |i| order[i] = i;

    // Sort indices top-to-bottom, then left-to-right.
    for (1..order.len) |i| {
        const idx = order[i];
        const ay = @divTrunc(lines[idx].rect.top + lines[idx].rect.bottom, 2);
        var j = i;
        while (j > 0) : (j -= 1) {
            const prev = order[j - 1];
            const by = @divTrunc(lines[prev].rect.top + lines[prev].rect.bottom, 2);
            const same_row = @abs(ay - by) * 2 <= tall;
            if ((!same_row and ay < by) or (same_row and lines[idx].rect.left < lines[prev].rect.left)) {
                order[j] = prev;
            } else {
                break;
            }
        }
        order[j] = idx;
    }

    var row_count: usize = 0;
    var row_mid_y: i32 = 0;
    for (order, 0..) |idx, k| {
        const mid_y = @divTrunc(lines[idx].rect.top + lines[idx].rect.bottom, 2);
        if (k == 0 or @abs(mid_y - row_mid_y) * 2 > tall) {
            row_count += 1;
            row_mid_y = mid_y;
        }
        row_ids[idx] = row_count - 1;
    }

    // A title can span several columns. When most rows have the same
    // number of cells, infer the gutters from those rows first.
    const counts = try allocator.alloc(usize, row_count);
    defer allocator.free(counts);
    @memset(counts, 0);
    for (row_ids) |row| counts[row] += 1;
    var frequencies: [66]usize = @splat(0);
    var common: usize = 0;
    for (counts) |n| {
        if (n < 2 or n >= frequencies.len) continue;
        frequencies[n] += 1;
        if (frequencies[n] > row_count / 2) common = n;
    }
    const spans = try allocator.alloc(Span, lines.len);
    defer allocator.free(spans);
    var used: usize = 0;
    for (lines, row_ids) |l, row| {
        if (common != 0 and counts[row] != common) continue;
        spans[used] = .{ .x0 = l.rect.left, .x1 = l.rect.right };
        used += 1;
    }
    sort_spans(spans[0..used]);

    var cuts: [64]i32 = undefined;
    var cut_count: usize = 0;
    var max_right = spans[0].x1;
    for (spans[1..used]) |sp| {
        if (sp.x0 > max_right) {
            const gap_w = sp.x0 - max_right;
            const cut_x = @divTrunc(sp.x0 + max_right, 2);
            // Count how many distinct rows have text on both sides of cut_x.
            var multi_rows: usize = 0;
            var cursor: usize = 0;
            for (counts) |n| {
                const row = order[cursor..][0..n];
                cursor += n;
                if (n > 1 and lines[row[0]].rect.right <= cut_x and lines[row[n - 1]].rect.left >= cut_x)
                    multi_rows += 1;
            }
            if (multi_rows >= 2 and gap_w * @as(i32, @intCast(multi_rows)) >= tall and cut_count < cuts.len) {
                cuts[cut_count] = cut_x;
                cut_count += 1;
            }
        }
        if (sp.x1 > max_right) max_right = sp.x1;
    }

    // Emit rows separated by '\n'; cells separated by '\t' if table cuts exist, else space.
    var cursor: usize = 0;
    for (counts, 0..) |n, r| {
        if (r > 0) try out.append(allocator, '\n');
        var cur_col: usize = 0;
        var first_in_row = true;
        const row = order[cursor..][0..n];
        cursor += n;
        for (row) |idx| {
            const l = lines[idx];
            if (cut_count > 0) {
                var target_col: usize = 0;
                const mid_x = if (n < common) l.rect.left else @divTrunc(l.rect.left + l.rect.right, 2);
                while (target_col < cut_count and mid_x > cuts[target_col]) : (target_col += 1) {}
                var emitted_tab = false;
                while (cur_col < target_col) : (cur_col += 1) {
                    try out.append(allocator, '\t');
                    emitted_tab = true;
                }
                if (!first_in_row and !emitted_tab) {
                    try out.append(allocator, ' ');
                }
            } else if (!first_in_row) {
                try out.append(allocator, ' ');
            }
            try out.appendSlice(allocator, l.text);
            first_in_row = false;
        }
    }

    return out.toOwnedSlice(allocator);
}

// Convert tab-separated OCR table text into a GitHub-flavored Markdown table.
pub fn format_markdown_from_tsv(allocator: std.mem.Allocator, tsv: []const u8) ![]u8 {
    var out: std.ArrayList(u8) = .empty;
    errdefer out.deinit(allocator);

    var max_cols: usize = 1;
    var rows: usize = 0;
    var line_it = std.mem.splitScalar(u8, tsv, '\n');
    while (line_it.next()) |line| {
        if (line.len == 0) continue;
        rows += 1;
        var cols: usize = 1;
        for (line) |ch| {
            if (ch == '\t') cols += 1;
        }
        if (cols > max_cols) max_cols = cols;
    }

    if (max_cols <= 1) {
        try out.appendSlice(allocator, tsv);
        return out.toOwnedSlice(allocator);
    }

    // A single very wide line must not expand every sparse line without limit.
    if (rows > 1_000_000 / max_cols) return error.TableTooLarge;
    var row_idx: usize = 0;
    var it2 = std.mem.splitScalar(u8, tsv, '\n');
    while (it2.next()) |raw| {
        const line = std.mem.trimEnd(u8, raw, "\r");
        if (line.len == 0) continue;
        if (row_idx > 0) try out.append(allocator, '\n');

        var col_i: usize = 0;
        var cell_it = std.mem.splitScalar(u8, line, '\t');
        try out.appendSlice(allocator, "| ");
        while (cell_it.next()) |cell| {
            if (col_i > 0) try out.appendSlice(allocator, " | ");
            for (cell) |ch| {
                if (ch == '|' or ch == '\\') try out.append(allocator, '\\');
                try out.append(allocator, ch);
            }
            col_i += 1;
        }
        while (col_i < max_cols) : (col_i += 1) {
            try out.appendSlice(allocator, " | ");
        }
        try out.appendSlice(allocator, " |");

        if (row_idx == 0) {
            try out.appendSlice(allocator, "\n|");
            for (0..max_cols) |_| {
                try out.appendSlice(allocator, " --- |");
            }
        }
        row_idx += 1;
    }
    return out.toOwnedSlice(allocator);
}
