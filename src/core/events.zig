//
// events.zig
//
// Bounded UI-thread event stream for optional local integrations. Never call
// external code, copy pixels or allocate memory from a pointer event.
//

const std = @import("std");
const types = @import("types.zig");

pub const Kind = enum(u32) {
    action = 1,
    begin = 2,
    motion = 4,
    selection = 8,
    tool = 16,
    edit = 32,
    output = 64,
    end = 128,
    preference = 256,
    pointer = 512,
    key = 1024,
    text = 2048,
    long_frame = 4096,
    record = 8192,
    property = 16384,
    hotkey = 32768,
};

pub const Event = extern struct {
    sequence: u64 = 0,
    session: u64 = 0,
    kind: Kind,
    detail: u32 = 0,
    display: i32 = 0,
    point: types.Point = .{},
    selection: types.Rect = .{},
    tool: u32 = 0,
    angle: f32 = 0,
    modifiers: u32 = 0,
    wheel: f32 = 0,
};

pub const Stream = struct {
    mask: u32 = 0,
    session: u64 = 0,
    sequence: u64 = 0,
    head: usize = 0,
    len: usize = 0,
    ring: [64]Event = undefined,

    pub fn subscribe(self: *Stream, mask: u32) void {
        self.mask = mask;
        self.head = 0;
        self.len = 0;
    }

    pub fn push(self: *Stream, event: Event) void {
        if (self.mask & @backingInt(event.kind) == 0) return;
        var e = event;
        self.sequence +%= 1;
        e.sequence = self.sequence;
        e.session = self.session;
        const tail = (self.head + self.len) % self.ring.len;
        if (self.len > 0 and (e.kind == .motion or e.kind == .long_frame)) {
            const prev = (tail + self.ring.len - 1) % self.ring.len;
            if (self.ring[prev].kind == e.kind and self.ring[prev].session == e.session) {
                self.ring[prev] = e;
                return;
            }
        }
        self.ring[tail] = e;
        if (self.len == self.ring.len) self.head = (self.head + 1) % self.ring.len else self.len += 1;
    }

    pub fn poll(self: *Stream) ?Event {
        if (self.len == 0) return null;
        const result = self.ring[self.head];
        self.head = (self.head + 1) % self.ring.len;
        self.len -= 1;
        return result;
    }
};
