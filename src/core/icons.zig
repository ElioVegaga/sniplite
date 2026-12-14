//
// icons.zig
//
// Pixel-exact 20x20 vector toolbar and recording icons ported directly from
// original sniplite's draw_icons.inc float programs.
//

const std = @import("std");
const draw = @import("draw.zig");
const types = @import("types.zig");

pub const IconKind = enum(u8) {
    rect,
    ellipse,
    line,
    arrow,
    pen,
    marker,
    mosaic,
    text,
    number,
    spot,
    lens,
    star,
    undo,
    redo,
    long_shot,
    ocr,
    ocr_copy,
    rec,
    gif,
    pin,
    save,
    close,
    ok,
    front,
    back,
    sampler,
    fill_outline,
    fill_solid,
    fill_bordered,
    arrow_uniform,
    random_mosaic,
    more,
    play,
    pause,
    stop,
    trash,
    cursor,
    volume,
    volume_off,
    mic,
    mic_off,
};

const OpKind = enum(u3) {
    bezier,
    rounded,
    polyline,
    polygon,
    ellipse,
};

const WidthMode = enum(u2) {
    normal,
    wide15,
    wide10,
    marker5u,
};

pub const IconOp = struct {
    kind: OpKind = .polyline,
    width: WidthMode = .normal,
    alpha: u8 = 255,
    pts: []const f32,
};

const PROG_RECT = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{ 3.0, 4.5, 17.0, 4.5, 17.0, 15.5, 3.0, 15.5, 3.0, 4.5 } },
};

const PROG_ELLIPSE = [_]IconOp{
    .{ .kind = .ellipse, .pts = &.{ 10.0, 10.0, 7.0, 5.5 } },
};

const PROG_LINE = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{ 4.5, 15.5, 15.5, 4.5 } },
};

const PROG_ARROW = [_]IconOp{
    .{ .kind = .polygon, .pts = &.{ 3.0, 17.0, 11.25, 5.75, 14.25, 8.75 } },
    .{ .kind = .polygon, .pts = &.{ 17.0, 3.0, 9.0, 5.0, 15.0, 11.0 } },
};

const PROG_ARROW_UNIFORM = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{ 4.5, 15.5, 12.5, 7.5 } },
    .{ .kind = .polygon, .pts = &.{ 16.5, 3.5, 9.8, 5.8, 14.2, 10.2 } },
};

const PROG_PEN = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{ 3.0, 13.0, 5.0, 10.5, 7.0, 9.6, 9.0, 11.0, 11.0, 13.0, 13.0, 12.6, 15.0, 9.6, 17.0, 7.0 } },
};

const PROG_MARKER = [_]IconOp{
    .{ .kind = .polyline, .width = .marker5u, .alpha = 110, .pts = &.{ 5.5, 13.5, 14.5, 4.5 } },
    .{ .kind = .polyline, .pts = &.{ 3.0, 17.2, 17.0, 17.2 } },
};

const PROG_TEXT = [_]IconOp{
    .{ .kind = .polyline, .width = .wide15, .pts = &.{ 4.5, 4.2, 15.5, 4.2 } },
    .{ .kind = .polyline, .width = .wide15, .pts = &.{ 10.0, 4.2, 10.0, 16.5 } },
};

const PROG_NUMBER = [_]IconOp{
    .{ .kind = .ellipse, .pts = &.{ 10.0, 10.0, 7.4, 7.4 } },
    .{ .kind = .polyline, .pts = &.{ 8.2, 7.6, 10.6, 5.9, 10.6, 14.3 } },
};

const PROG_SPOT = [_]IconOp{
    .{ .kind = .polyline, .width = .marker5u, .alpha = 110, .pts = &.{ 3.5, 3.5, 16.5, 3.5, 16.5, 16.5, 3.5, 16.5, 3.5, 3.5 } },
    .{ .kind = .polyline, .pts = &.{ 6.5, 6.5, 13.5, 6.5, 13.5, 13.5, 6.5, 13.5, 6.5, 6.5 } },
};

const PROG_LENS = [_]IconOp{
    .{ .kind = .ellipse, .pts = &.{ 8.5, 8.5, 5.5, 5.5 } },
    .{ .kind = .polyline, .width = .wide15, .pts = &.{ 12.6, 12.6, 17.0, 17.0 } },
};

const PROG_STAR = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{
        10.0, 2.1,  12.3, 7.5,  18.1, 8.0,  13.7, 11.9, 15.0, 17.6,
        10.0, 14.6, 5.0,  17.6, 6.3,  11.9, 1.9,  8.0,  7.7,  7.5,
        10.0, 2.1,
    } },
};

const PROG_UNDO = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{
        6.5,   7.0,   12.0,  7.0,   13.63, 7.324, 15.01, 8.245,
        15.93, 9.624, 16.25, 11.25, 15.93, 12.88, 15.01, 14.26,
        13.63, 15.18, 12.0,  15.5,  7.0,   15.5,
    } },
    .{ .kind = .polygon, .pts = &.{ 3.0, 7.0, 7.0, 3.6, 7.0, 10.4 } },
};

const PROG_REDO = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{
        13.5,  7.0,   8.0,  7.0,   6.374, 7.324, 4.995, 8.245,
        4.074, 9.624, 3.75, 11.25, 4.074, 12.88, 4.995, 14.26,
        6.374, 15.18, 8.0,  15.5,  13.0,  15.5,
    } },
    .{ .kind = .polygon, .pts = &.{ 17.0, 7.0, 13.0, 3.6, 13.0, 10.4 } },
};

const PROG_LONG = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{ 4.0, 9.0, 4.0, 3.0, 16.0, 3.0, 16.0, 9.0 } },
    .{ .kind = .polyline, .pts = &.{ 10.0, 7.5, 10.0, 17.0 } },
    .{ .kind = .polyline, .pts = &.{ 6.5, 13.5, 10.0, 17.0, 13.5, 13.5 } },
};

const PROG_OCR = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{ 3.0, 7.5, 3.0, 3.0, 7.5, 3.0 } },
    .{ .kind = .polyline, .pts = &.{ 12.5, 3.0, 17.0, 3.0, 17.0, 7.5 } },
    .{ .kind = .polyline, .pts = &.{ 17.0, 12.5, 17.0, 17.0, 12.5, 17.0 } },
    .{ .kind = .polyline, .pts = &.{ 7.5, 17.0, 3.0, 17.0, 3.0, 12.5 } },
    .{ .kind = .polyline, .pts = &.{ 7.0, 7.5, 13.0, 7.5 } },
    .{ .kind = .polyline, .pts = &.{ 10.0, 7.5, 10.0, 13.5 } },
};

const PROG_OCR_COPY = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{ 2.0, 3.0, 9.0, 3.0 } },
    .{ .kind = .polyline, .pts = &.{ 5.5, 3.0, 5.5, 11.5 } },
    .{ .kind = .polyline, .pts = &.{ 9.0, 8.5, 17.5, 8.5, 17.5, 17.5, 9.0, 17.5, 9.0, 8.5 } },
    .{ .kind = .polygon, .pts = &.{ 11.25, 6.5, 15.25, 6.5, 15.25, 10.0, 11.25, 10.0 } },
};

const PROG_REC = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{ 3.5, 5.0, 11.5, 5.0, 12.5, 6.0, 12.5, 14.0, 11.5, 15.0, 3.5, 15.0, 2.5, 14.0, 2.5, 6.0, 3.5, 5.0 } },
    .{ .kind = .polyline, .pts = &.{ 12.5, 8.5, 17.75, 5.5, 17.75, 14.5, 12.5, 11.5 } },
};

const PROG_GIF = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{ 7.5, 6.8, 6.7, 6.0, 3.0, 6.0, 2.0, 7.0, 2.0, 13.0, 3.0, 14.0, 6.5, 14.0, 7.5, 13.0, 7.5, 10.2, 5.0, 10.2 } },
    .{ .kind = .polyline, .pts = &.{ 10.2, 6.0, 10.2, 14.0 } },
    .{ .kind = .polyline, .pts = &.{ 18.0, 6.0, 13.0, 6.0, 13.0, 14.0 } },
    .{ .kind = .polyline, .pts = &.{ 13.0, 10.0, 17.2, 10.0 } },
};

const PROG_PIN = [_]IconOp{
    .{ .kind = .polygon, .pts = &.{ 7.0, 2.5, 13.0, 2.5, 13.0, 4.6, 7.0, 4.6 } },
    .{ .kind = .polygon, .pts = &.{ 8.2, 4.6, 11.8, 4.6, 12.8, 10.6, 7.2, 10.6 } },
    .{ .kind = .polygon, .pts = &.{ 4.5, 10.6, 15.5, 10.6, 15.5, 12.4, 4.5, 12.4 } },
    .{ .kind = .polyline, .pts = &.{ 10.0, 12.4, 10.0, 17.8 } },
};

const PROG_SAVE = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{ 3.5, 3.5, 13.5, 3.5, 16.5, 6.5, 16.5, 16.5, 3.5, 16.5, 3.5, 3.5 } },
    .{ .kind = .polyline, .pts = &.{ 6.5, 3.5, 6.5, 7.5, 12.5, 7.5, 12.5, 3.5 } },
    .{ .kind = .polyline, .pts = &.{ 6.0, 16.5, 6.0, 11.5, 14.0, 11.5, 14.0, 16.5 } },
};

const PROG_CLOSE = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{ 5.5, 5.5, 14.5, 14.5 } },
    .{ .kind = .polyline, .pts = &.{ 14.5, 5.5, 5.5, 14.5 } },
};

const PROG_OK = [_]IconOp{
    .{ .kind = .polyline, .width = .wide10, .pts = &.{ 4.0, 10.5, 8.2, 14.7, 16.0, 5.8 } },
};

const PROG_FRONT = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{ 4.0, 4.5, 16.0, 4.5 } },
    .{ .kind = .polyline, .pts = &.{ 10.0, 16.5, 10.0, 8.5 } },
    .{ .kind = .polyline, .pts = &.{ 6.0, 12.5, 10.0, 8.5, 14.0, 12.5 } },
};

const PROG_BACK = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{ 4.0, 15.5, 16.0, 15.5 } },
    .{ .kind = .polyline, .pts = &.{ 10.0, 3.5, 10.0, 11.5 } },
    .{ .kind = .polyline, .pts = &.{ 6.0, 7.5, 10.0, 11.5, 14.0, 7.5 } },
};

const PROG_SAMPLER = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{ 9.7, 6.6, 4.6, 11.7, 4.35, 13.0, 4.8, 14.2, 5.8, 15.2, 7.2, 15.05, 13.35, 8.9 } },
    .{ .kind = .polyline, .pts = &.{ 5.2, 14.8, 2.7, 17.3 } },
    .{ .kind = .polyline, .width = .marker5u, .pts = &.{ 12.65, 7.35, 15.6, 4.4 } },
    .{ .kind = .polyline, .width = .wide15, .pts = &.{ 8.8, 5.4, 14.6, 11.2 } },
};

const PROG_RANDOM_MOSAIC = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{ 4.5, 2.5, 15.5, 2.5, 17.5, 4.5, 17.5, 15.5, 15.5, 17.5, 4.5, 17.5, 2.5, 15.5, 2.5, 4.5, 4.5, 2.5 } },
    .{ .kind = .polyline, .width = .wide15, .pts = &.{ 6.25, 6.25, 6.25, 6.55 } },
    .{ .kind = .polyline, .width = .wide15, .pts = &.{ 6.25, 13.45, 6.25, 13.75 } },
    .{ .kind = .polyline, .width = .wide15, .pts = &.{ 13.75, 6.25, 13.75, 6.55 } },
    .{ .kind = .polyline, .width = .wide15, .pts = &.{ 13.75, 13.45, 13.75, 13.75 } },
    .{ .kind = .polyline, .width = .wide15, .pts = &.{ 10.0, 9.85, 10.0, 10.15 } },
};

const PROG_MORE = [_]IconOp{
    .{ .kind = .polygon, .pts = &.{ 3.4, 10.0, 4.2, 8.6, 5.8, 8.6, 6.6, 10.0, 5.8, 11.4, 4.2, 11.4 } },
    .{ .kind = .polygon, .pts = &.{ 8.4, 10.0, 9.2, 8.6, 10.8, 8.6, 11.6, 10.0, 10.8, 11.4, 9.2, 11.4 } },
    .{ .kind = .polygon, .pts = &.{ 13.4, 10.0, 14.2, 8.6, 15.8, 8.6, 16.6, 10.0, 15.8, 11.4, 14.2, 11.4 } },
};

const PROG_FILL_OUTLINE = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{ 4.0, 5.0, 16.0, 5.0, 16.0, 15.0, 4.0, 15.0, 4.0, 5.0 } },
};

const PROG_FILL_SOLID = [_]IconOp{
    .{ .kind = .polygon, .pts = &.{ 4.0, 5.0, 16.0, 5.0, 16.0, 15.0, 4.0, 15.0 } },
};

const PROG_FILL_BORDERED = [_]IconOp{
    .{ .kind = .polygon, .alpha = 110, .pts = &.{ 4.5, 5.5, 15.5, 5.5, 15.5, 14.5, 4.5, 14.5 } },
    .{ .kind = .polyline, .width = .wide15, .pts = &.{ 4.0, 5.0, 16.0, 5.0, 16.0, 15.0, 4.0, 15.0, 4.0, 5.0 } },
};

const PROG_PLAY = [_]IconOp{
    .{ .kind = .polygon, .pts = &.{ 5.5, 3.5, 16.5, 10.0, 5.5, 16.5 } },
};

const PROG_PAUSE = [_]IconOp{
    .{ .kind = .polygon, .pts = &.{ 4.5, 4.0, 8.2, 4.0, 8.2, 16.0, 4.5, 16.0 } },
    .{ .kind = .polygon, .pts = &.{ 11.8, 4.0, 15.5, 4.0, 15.5, 16.0, 11.8, 16.0 } },
};

const PROG_STOP = [_]IconOp{
    .{ .kind = .polygon, .pts = &.{ 4.8, 4.8, 15.2, 4.8, 15.2, 15.2, 4.8, 15.2 } },
};

const PROG_TRASH = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{ 3.5, 5.5, 16.5, 5.5 } },
    .{ .kind = .polyline, .pts = &.{ 7.5, 5.5, 7.5, 3.3, 12.5, 3.3, 12.5, 5.5 } },
    .{ .kind = .polyline, .pts = &.{ 5.0, 5.5, 6.0, 16.5, 14.0, 16.5, 15.0, 5.5 } },
    .{ .kind = .polyline, .pts = &.{ 8.3, 8.2, 8.6, 13.8 } },
    .{ .kind = .polyline, .pts = &.{ 11.7, 8.2, 11.4, 13.8 } },
};

const PROG_CURSOR = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{ 5.0, 2.5, 5.0, 15.8, 8.4, 12.2, 11.3, 17.5, 13.3, 16.4, 10.4, 11.2, 15.2, 11.2, 5.0, 2.5 } },
};

const PROG_VOLUME = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{ 3.0, 8.0, 6.2, 8.0, 10.5, 4.5, 10.5, 15.5, 6.2, 12.0, 3.0, 12.0, 3.0, 8.0 } },
    .{ .kind = .polyline, .pts = &.{ 13.2, 7.2, 14.3, 8.4, 14.7, 10.0, 14.3, 11.6, 13.2, 12.8 } },
    .{ .kind = .polyline, .pts = &.{ 15.5, 5.2, 17.1, 7.2, 17.6, 10.0, 17.1, 12.8, 15.5, 14.8 } },
};

const PROG_VOLUME_OFF = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{ 3.0, 8.0, 6.2, 8.0, 10.5, 4.5, 10.5, 15.5, 6.2, 12.0, 3.0, 12.0, 3.0, 8.0 } },
    .{ .kind = .polyline, .pts = &.{ 13.3, 7.5, 17.7, 12.5 } },
    .{ .kind = .polyline, .pts = &.{ 17.7, 7.5, 13.3, 12.5 } },
};

const PROG_MIC = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{ 7.6, 5.2, 8.4, 3.2, 11.6, 3.2, 12.4, 5.2, 12.4, 9.8, 11.6, 11.8, 8.4, 11.8, 7.6, 9.8, 7.6, 5.2 } },
    .{ .kind = .polyline, .pts = &.{ 5.0, 9.5, 5.5, 12.4, 7.6, 14.2, 10.0, 14.5, 12.4, 14.2, 14.5, 12.4, 15.0, 9.5 } },
    .{ .kind = .polyline, .pts = &.{ 10.0, 14.5, 10.0, 17.5 } },
    .{ .kind = .polyline, .pts = &.{ 6.8, 17.5, 13.2, 17.5 } },
};

const PROG_MIC_OFF = [_]IconOp{
    .{ .kind = .polyline, .pts = &.{ 7.6, 5.2, 8.4, 3.2, 11.6, 3.2, 12.4, 5.2, 12.4, 9.8, 11.6, 11.8, 8.4, 11.8, 7.6, 9.8, 7.6, 5.2 } },
    .{ .kind = .polyline, .pts = &.{ 5.0, 9.5, 5.5, 12.4, 7.6, 14.2, 10.0, 14.5, 12.4, 14.2, 14.5, 12.4, 15.0, 9.5 } },
    .{ .kind = .polyline, .pts = &.{ 10.0, 14.5, 10.0, 17.5 } },
    .{ .kind = .polyline, .pts = &.{ 6.8, 17.5, 13.2, 17.5 } },
    .{ .kind = .polyline, .width = .wide15, .pts = &.{ 3.2, 3.2, 16.8, 16.8 } },
};

// Look up the exact 20x20 vector program for a toolbar icon.
fn program_for(kind: IconKind) []const IconOp {
    return switch (kind) {
        .rect => &PROG_RECT,
        .ellipse => &PROG_ELLIPSE,
        .line => &PROG_LINE,
        .arrow => &PROG_ARROW,
        .arrow_uniform => &PROG_ARROW_UNIFORM,
        .pen => &PROG_PEN,
        .marker => &PROG_MARKER,
        .text => &PROG_TEXT,
        .number => &PROG_NUMBER,
        .spot => &PROG_SPOT,
        .lens => &PROG_LENS,
        .star => &PROG_STAR,
        .undo => &PROG_UNDO,
        .redo => &PROG_REDO,
        .long_shot => &PROG_LONG,
        .ocr => &PROG_OCR,
        .ocr_copy => &PROG_OCR_COPY,
        .rec => &PROG_REC,
        .gif => &PROG_GIF,
        .pin => &PROG_PIN,
        .save => &PROG_SAVE,
        .close => &PROG_CLOSE,
        .ok => &PROG_OK,
        .front => &PROG_FRONT,
        .back => &PROG_BACK,
        .sampler => &PROG_SAMPLER,
        .random_mosaic => &PROG_RANDOM_MOSAIC,
        .more => &PROG_MORE,
        .fill_outline => &PROG_FILL_OUTLINE,
        .fill_solid => &PROG_FILL_SOLID,
        .fill_bordered => &PROG_FILL_BORDERED,
        .play => &PROG_PLAY,
        .pause => &PROG_PAUSE,
        .stop => &PROG_STOP,
        .trash => &PROG_TRASH,
        .cursor => &PROG_CURSOR,
        .volume => &PROG_VOLUME,
        .volume_off => &PROG_VOLUME_OFF,
        .mic => &PROG_MIC,
        .mic_off => &PROG_MIC_OFF,
        .mosaic => &.{},
    };
}

// Flatten the vector paths at compile time. Store offsets instead of
// pointers. A byte indexes each distinct f32 without rounding the original
// coordinates or adding a runtime decode pass.
// One word per stroke. All offsets and lengths are checked at compile time.
const Path = packed struct(u32) {
    start: u13,
    kind: OpKind,
    len: u6,
    width: WidthMode,
    alpha: u8,
};

pub const PathTable = struct {
    offsets: []const u8,
    ops: []const Path,
    points: []const u8,
    coords: []const f32,

    pub fn strokes(comptime table: PathTable, kind: anytype) []const Path {
        const index: usize = @backingInt(kind);
        return table.ops[table.offsets[index]..table.offsets[index + 1]];
    }

    pub fn indices(comptime table: PathTable, op: Path) []const u8 {
        return table.points[op.start..][0..op.len];
    }
};

pub fn paths_for(comptime Kind: type, comptime program: fn (Kind) []const IconOp) PathTable {
    @setEvalBranchQuota(100000);
    const kinds = std.meta.fieldNames(Kind);
    var offsets: [kinds.len + 1]u8 = undefined;
    var count_ops: usize = 0;
    var count_pts: usize = 0;
    for (kinds, 0..) |name, i| {
        if (@backingInt(@field(Kind, name)) != i) @compileError("icon ids must be contiguous");
        const ops_for_id = program(@field(Kind, name));
        count_ops += ops_for_id.len;
        for (ops_for_id) |op| count_pts += op.pts.len;
    }
    var ops: [count_ops]Path = undefined;
    var points: [count_pts]u8 = undefined;
    var values: [256]f32 = undefined;
    var count: usize = 0;
    var n: usize = 0;
    var p: usize = 0;
    for (kinds, 0..) |name, i| {
        offsets[i] = @intCast(n);
        for (program(@field(Kind, name))) |op| {
            if (op.pts.len > 32) @compileError("stroke exceeds the rasterizer buffer");
            ops[n] = .{ .kind = op.kind, .width = op.width, .alpha = op.alpha, .start = @intCast(p), .len = @intCast(op.pts.len) };
            n += 1;
            for (op.pts) |v| {
                const index = std.mem.indexOfScalar(f32, values[0..count], v) orelse add: {
                    if (count == values.len) @compileError("icon table exceeds 256 different coordinates");
                    values[count] = v;
                    count += 1;
                    break :add count - 1;
                };
                points[p] = @intCast(index);
                p += 1;
            }
        }
    }
    offsets[kinds.len] = @intCast(n);

    const starts = offsets;
    const shapes = ops;
    const coords = points;
    const distinct = values[0..count].*;
    return .{ .offsets = &starts, .ops = &shapes, .points = &coords, .coords = &distinct };
}

const Icons = paths_for(IconKind, program_for);
const coordinates = Icons.coords;

// Rasterize a 20x20 vector icon at (ox, oy) with size and exact original sniplite weights.
pub fn draw_icon(
    surf: *const draw.Surface,
    kind: IconKind,
    ox: f32,
    oy: f32,
    side: f32,
    color_rgb: u32,
    global_alpha: u8,
) void {
    if (side < 6.0 or global_alpha == 0) return;

    const u = side / 20.0;
    const sw = @max(1.35 * u, 1.35);

    // Special-case exact 4x4 checkerboard mosaic grid from draw_icons.inc (.Lic_mosaic_grid).
    if (kind == .mosaic) {
        const g = [_]f32{ 3.0, 6.5, 10.0, 13.5, 17.0 };
        for (0..4) |ry| {
            for (0..4) |rx| {
                if (((rx + ry) & 1) == 0) {
                    const cell = types.Rect{
                        .left = @intFromFloat(@round(ox + g[rx] * u)),
                        .top = @intFromFloat(@round(oy + g[ry] * u)),
                        .right = @intFromFloat(@round(ox + g[rx + 1] * u)),
                        .bottom = @intFromFloat(@round(oy + g[ry + 1] * u)),
                    };
                    draw.fill_rect_alpha(surf, cell, color_rgb, global_alpha);
                }
            }
        }
        return;
    }

    var scaled: [32]f32 = undefined;
    for (Icons.strokes(kind)) |op| {
        const stroke = switch (op.width) {
            .normal => sw,
            .wide15 => sw * 1.15,
            .wide10 => sw * 1.10,
            .marker5u => 5.0 * u,
        };
        const eff_a: u8 = @intCast((@as(u32, op.alpha) * @as(u32, global_alpha) + 128) / 255);
        const pts = Icons.indices(op);
        if (op.kind == .ellipse) {
            draw.draw_ellipse(surf, ox + coordinates[pts[0]] * u, oy + coordinates[pts[1]] * u, coordinates[pts[2]] * u, coordinates[pts[3]] * u, stroke, color_rgb, eff_a);
            continue;
        }
        const n = @min(pts.len, scaled.len);
        var i: usize = 0;
        while (i + 1 < n) : (i += 2) {
            scaled[i] = ox + coordinates[pts[i]] * u;
            scaled[i + 1] = oy + coordinates[pts[i + 1]] * u;
        }
        if (op.kind == .polyline)
            draw.draw_polyline(surf, scaled[0..n], stroke, color_rgb, eff_a, false)
        else
            draw.draw_convex_polygon(surf, scaled[0..n], color_rgb, eff_a);
    }
}

// Trace both arrowheads and the arc as one path so their joins share a
// coverage mask. Coordinates are tenths of a point in the 24 pt cursor.
pub fn rotation_cursor(pixels: []u32, side: usize) void {
    const path = comptime blk: {
        var arc: [25][2]u8 = undefined;
        for (&arc, 0..) |*p, i| {
            const angle = (@as(f32, @floatFromInt(i)) - 14) * (std.math.pi / 20.0);
            p.* = .{
                @intFromFloat(@round(120 + 77 * @cos(angle))),
                @intFromFloat(@round(120 + 77 * @sin(angle))),
            };
        }
        break :blk [_][2]u8{ .{ 81, 23 }, arc[0], .{ 113, 65 } } ++ arc ++
            [_][2]u8{ .{ 148, 168 }, arc[arc.len - 1], .{ 151, 217 } };
    };
    const scale = @as(f32, @floatFromInt(side)) / 240;
    var xy: [path.len * 2]f32 = undefined;
    for (path, 0..) |p, i| {
        xy[2 * i] = @as(f32, @floatFromInt(p[0])) * scale;
        xy[2 * i + 1] = @as(f32, @floatFromInt(p[1])) * scale;
    }
    const n: i32 = @intCast(side);
    const surf = draw.Surface{ .pixels = pixels.ptr, .stride = n, .clip = .{ .right = n, .bottom = n } };
    @memset(pixels[0 .. side * side], 0);
    draw.draw_polyline(&surf, &xy, 45 * scale, 0xffffff, 255, false);
    draw.draw_polyline(&surf, &xy, 23 * scale, 0x141414, 255, false);
}

// A two-tone ring centered on the hotspot shows the actual stroke diameter.
pub fn marker_cursor(pixels: []u32, side: usize) void {
    const center: f32 = @floatFromInt(side / 2);
    const radius = @max(1.0, @as(f32, @floatFromInt(side - 4)) * 0.5);
    for (0..side) |y| {
        const dy = @as(f32, @floatFromInt(y)) - center;
        for (0..side) |x| {
            const dx = @as(f32, @floatFromInt(x)) - center;
            const inner = radius - @sqrt(dx * dx + dy * dy);
            const ring = std.math.clamp(1.5 - @abs(inner), 0, 1);
            const alpha: u32 = @intFromFloat(255 * ring + 0.5);
            const light: u32 = @intFromFloat(@as(f32, @floatFromInt(alpha)) * std.math.clamp(inner + 0.5, 0, 1) + 0.5);
            pixels[y * side + x] = (alpha << 24) | (light * 0x010101);
        }
    }
}
