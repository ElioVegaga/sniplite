// Layout uses physical pixels. Insets affect paint only, never the hit target.
const draw = @import("draw.zig");
const icons = @import("icons.zig");
const Rect = @import("types.zig").Rect;

pub noinline fn px(value: f32, scale: f32) i32 {
    return @intFromFloat(@round(value * scale));
}

pub fn float(n: i32) f32 {
    return @floatFromInt(n);
}

pub fn box(x: i32, y: i32, w: i32, h: i32) Rect {
    return .{ .left = x, .top = y, .right = x + w, .bottom = y + h };
}

// Shared background and outer edge for toolbar surfaces.
pub fn surface(pixels: []u32, r: Rect, pal: *const UiPalette) draw.Surface {
    const surf = draw.Surface{ .pixels = pixels.ptr, .stride = r.width(), .origin_x = r.left, .origin_y = r.top, .clip = r };
    draw.fill_rect(&surf, r, pal.bg);
    draw.draw_frame(&surf, r, 1, pal.edge, 255);
    return surf;
}

pub fn icon(s: *const draw.Surface, r: Rect, size: f32, id: icons.IconKind, ink: u32) void {
    icons.draw_icon(s, id, (float(r.left + r.right) - size) * 0.5, (float(r.top + r.bottom) - size) * 0.5, size, ink, 255);
}

pub const Button = struct {
    inset: i32 = 0,
    radius: f32 = 0,

    pub inline fn paint(self: Button, s: *const draw.Surface, bounds: Rect, bg: ?u32) Rect {
        const face = bounds.inflate(-self.inset);
        if (bg) |rgb| {
            if (self.radius == 0)
                draw.fill_rect(s, face, rgb)
            else
                draw.fill_rounded_rect(s, face, self.radius, rgb, 255);
        }
        return face;
    }
};

// Callers check the popup bounds and scrollbar before looking up a row.
// Floor keeps the top padding of an inset list outside row zero.
pub const Rows = struct {
    bounds: Rect,
    height: i32,

    pub inline fn index(self: Rows, y: i32) i32 {
        return @divFloor(y - self.bounds.top, self.height);
    }

    pub inline fn item(self: Rows, i: i32) Rect {
        const top = self.bounds.top + i * self.height;
        return .{ .left = self.bounds.left, .top = top, .right = self.bounds.right, .bottom = top + self.height };
    }
};

// Preferences use truncating RGB interpolation, also for antialiased marks.
pub fn tone_rgb(a: u32, b: u32, alpha: u32) u32 {
    const inv = 255 - alpha;
    const ar = (a >> 16) & 0xFF;
    const ag = (a >> 8) & 0xFF;
    const ab = a & 0xFF;
    const br = (b >> 16) & 0xFF;
    const bg = (b >> 8) & 0xFF;
    const bb = b & 0xFF;
    const r = (ar * inv + br * alpha) / 255;
    const g = (ag * inv + bg * alpha) / 255;
    const bl = (ab * inv + bb * alpha) / 255;
    return (r << 16) | (g << 8) | bl;
}

pub const PrefPalette = struct {
    paper: u32,
    rail: u32,
    ink: u32,
    muted: u32,
    disabled_ink: u32,
    selected: u32,
    field: u32,
    field_hover: u32,
    rail_hover: u32,
    paper_hover: u32,
    thumb: u32,
    thumb_drag: u32,
    popup_edge: u32,
    tip_bg: u32,

    const light = init(0xFFFFFF, 0xF4F5F4, 0x202221, 0x242625);
    const dark = init(0x222323, 0x1B1C1C, 0xEEEFEE, 0x343535);

    fn init(paper: u32, rail: u32, ink: u32, tip_bg: u32) PrefPalette {
        const field = tone_rgb(paper, ink, 16);
        const hover = 14;
        return .{
            .paper = paper,
            .rail = rail,
            .ink = ink,
            .muted = tone_rgb(paper, ink, 171),
            .disabled_ink = tone_rgb(paper, ink, 92),
            .selected = tone_rgb(rail, ink, 25),
            .field = field,
            .field_hover = tone_rgb(field, ink, hover),
            .rail_hover = tone_rgb(rail, ink, hover),
            .paper_hover = tone_rgb(paper, ink, hover),
            .thumb = tone_rgb(paper, ink, 75),
            .thumb_drag = tone_rgb(paper, ink, 130),
            .popup_edge = tone_rgb(paper, ink, 45),
            .tip_bg = tip_bg,
        };
    }

    pub fn from_theme(is_dark: bool) *const PrefPalette {
        return if (is_dark) &dark else &light;
    }

    pub fn field_bg(self: *const PrefPalette, hovered: bool) u32 {
        return if (hovered) self.field_hover else self.field;
    }
};

// The magnifier and text selection keep the same blue in both themes.
pub const selection_rgb: u32 = 0x1A8CFF;

pub const UiPalette = struct {
    bg: u32,
    edge: u32,
    sep: u32,
    sel_bg: u32,
    hover_bg: u32,
    down_bg: u32,
    ink: u32,
    accent_ink: u32,
    disabled_ink: u32,
    ok_green: u32,
    swatch_edge: u32,
    tip_bg: u32,
    tip_edge: u32,
    tip_ink: u32,
    frame_blue: u32,
    preview_fallback_rgb: u32,
    record_note: u32,
    record_warning: u32,
    record_stop: u32,

    const light = UiPalette{
        .bg = 0xF7F7F7,
        .edge = 0xBDBDBD,
        .sep = 0xD0D0D0,
        .sel_bg = 0xCCE4F7,
        .hover_bg = 0xE5E5E5,
        .down_bg = 0xD4D4D4,
        .ink = 0x333333,
        .accent_ink = 0x005FB8,
        .disabled_ink = 0xB4B4B4,
        .ok_green = 0x107C10,
        .swatch_edge = 0x9E9E9E,
        .tip_bg = 0xFFFFFF,
        .tip_edge = 0x8C8C8C,
        .tip_ink = 0x1F1F1F,
        .frame_blue = selection_rgb,
        .preview_fallback_rgb = 0xFFFFFF,
        .record_note = 0x666666,
        .record_warning = 0x9D5400,
        .record_stop = 0xD93025,
    };

    const dark = UiPalette{
        .bg = 0x2B2B2B,
        .edge = 0x4F4F4F,
        .sep = 0x4A4A4A,
        .sel_bg = 0x1F4E79,
        .hover_bg = 0x3D3D3D,
        .down_bg = 0x4A4A4A,
        .ink = 0xE4E4E4,
        .accent_ink = 0x8CC8FF,
        .disabled_ink = 0x6A6A6A,
        .ok_green = 0x6CCB5F,
        .swatch_edge = 0x7A7A7A,
        .tip_bg = 0x2B2B2B,
        .tip_edge = 0x5A5A5A,
        .tip_ink = 0xF0F0F0,
        .frame_blue = 0x60B0FF,
        .preview_fallback_rgb = 0,
        .record_note = 0xB0B0B0,
        .record_warning = 0xFFBB55,
        .record_stop = 0xFF6065,
    };

    pub fn from_theme(is_dark: bool) *const UiPalette {
        return if (is_dark) &dark else &light;
    }

    pub inline fn button_bg(self: *const UiPalette, state: struct {
        hovered: bool,
        selected: bool = false,
        pressed: bool = false,
    }) ?u32 {
        if (state.hovered and state.pressed) return self.down_bg;
        if (state.selected) return self.sel_bg;
        return if (state.hovered) self.hover_bg else null;
    }

    pub inline fn button_ink(self: *const UiPalette, disabled: bool, selected: bool) u32 {
        return if (disabled) self.disabled_ink else if (selected) self.accent_ink else self.ink;
    }
};
