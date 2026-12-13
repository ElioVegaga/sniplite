//
// overlay.zig
//
// Multi-display interactive capture overlay state machine matching original sniplite:
// smart snap, 8-handle resize, 12 annotation tools, Shift constraints, endpoint grab,
// historical restyling, eyedropper sampling, full undo/redo, and zero-upload layers.
//

const std = @import("std");
const types = @import("types.zig");
const draw = @import("draw.zig");
const annotation = @import("annotation.zig");
const TextCursor = @import("text_edit.zig").Cursor;
const toolbar = @import("toolbar.zig");
const events = @import("events.zig");
const hdr_png = @import("hdr_png.zig");
const config = @import("config.zig");

const rotation_ui = @import("rotation.zig");
const Rotation = rotation_ui.Rotation;
const Point = types.Point;
const Rect = types.Rect;
const ToolKind = annotation.ToolKind;

const ACCENT_BGRA: u32 = 0xFF1A8CFF;
const DIM_PREMUL_BGRA: u32 = 0x70000000;

const Phase = enum {
    idle,
    choosing,
    dragging_select,
    editing,
    moving_select,
    rotating,
    resizing_select,
    drawing_anno,
    moving_anno,
    grabbing_endpoint,
};

const ResizeHandle = enum(u8) {
    none = 0,
    top_left,
    top,
    top_right,
    right,
    bottom_right,
    bottom,
    bottom_left,
    left,
};

// A one-shot consumer owns no buffers. Invoked after the overlay is gone.
// A null image denotes dismissal, including switching to a different output.
pub const CaptureSink = *const fn (ctx: ?*anyopaque, display: i32, box: Rect, bgra: ?[*]const u32, png: ?[*]const u8, len: usize) callconv(.c) void;

// Complete state for an active multi-display screenshot session.
pub const OverlaySession = struct {
    allocator: std.mem.Allocator,
    platform: *const types.Platform,
    cfg: *config.Config,

    stream: events.Stream = .{},
    phase: Phase = .idle,
    color_pick_only: bool = false,
    picker_tile: [25 * 19]u32 = @splat(0),
    picker_ready: bool = false,
    picker_copied: [24]u8 = undefined,
    picker_length: usize = 0,
    picker_until: f64 = 0,
    ocr_after_select: bool = false,
    ocr_copy_directly: bool = false,
    ocr_open: bool = false,
    ocr_busy: bool = false,
    ocr_copy_pending: bool = false,
    ocr_session: u64 = 0,
    ocr_revision: u64 = 0,
    sampling_color: bool = false,
    pending_action: enum { none, save, copy, record, gif, long } = .none,

    displays: types.DisplayList = .{},
    active_display: i32 = 0,

    snap_rects: [types.MAX_SNAP_RECTS]Rect = @splat(.{}),
    snap_count: usize = 0,
    snap_index: usize = 0,
    snap_manual: bool = false,
    snap_point: Point = .{},
    pin_edit: bool = false,
    suppress_first_frame: bool = false,
    sink: ?CaptureSink = null,
    sink_ctx: ?*anyopaque = null,
    size_editor: ?toolbar.SizeEditor = null,
    badge_rect: Rect = .{},
    magnifier_rect: Rect = .{},
    bar_position: ?Point = null,
    bar_grab: ?struct { offset: Point, before: ?Point, moved: bool = false } = null,
    rotation: Rotation = .{},
    rotation_before_drag: Rotation = .{},

    cursor: Point = .{},
    drag_anchor: Point = .{},
    selection: Rect = .{},
    selection_before_drag: Rect = .{},
    active_handle: ResizeHandle = .none,

    active_tool: ToolKind = .none,
    groups: toolbar.Groups = .{},
    custom_sizes: [13]i32 = @splat(0),
    stroke_color: u32 = 0,
    popup: toolbar.Popup = .{},
    sliding: bool = false,
    pressed: toolbar.ToolbarButtonId = .none,
    revision: u64 = 1,
    handle_size: i32 = 0,
    handle_display: i32 = 0,
    handle_angle: f32 = 0,
    recent_brush: ?usize = null,
    original_cursor: Point = .{},
    resize_anno: ResizeHandle = .none,
    canvas_area: Rect = .{},
    size_index: u8 = 1,
    color_index: u8 = 0,
    fill_style: annotation.FillStyle = .outline,
    line_style: annotation.LineStyle = .solid,
    marker_alpha: u8 = 230,
    random_mosaic: bool = false,
    mosaic_seed_counter: u32 = 1,
    text_style: u8 = annotation.TEXT_SHADOW,
    lens_zoom_milli: i32 = 3000,

    hover: toolbar.Hover = .{},
    key_focus: bool = false,
    tooltip_visible: bool = false,
    picked_anno: ?usize = null,
    typing_text: bool = false,
    text_cursor: TextCursor = .{},
    grab_part: annotation.GrabPart = .body,
    edit_snapshot: ?annotation.Annotation = null,
    live_anno: ?annotation.Annotation = null,
    annotations: annotation.AnnotationList = .{},
    tb_layout: toolbar.ToolbarLayout = .{},

    canvas_buf: []u32 = &.{},
    toolbar_buf: []u32 = &.{},
    propbar_buf: []u32 = &.{},
    handles_buf: []u32 = &.{},
    tooltip_buf: []u32 = &.{},
    magnifier_buf: []u32 = &.{},
    badge_buf: []u32 = &.{},
    show_hex: bool = false,

    dirty_layers: bool = false,
    dirty_canvas: bool = false,
    dirty_toolbar: bool = false,
    hover_main: bool = false,
    hover_prop: bool = false,
    dirty_popup: bool = false,
    dirty_tooltip: bool = false,
    dirty_magnifier: bool = false,
    dirty_badge: bool = false,
    last_badge_w: i32 = -1,
    badge_width: i32 = 0,
    last_badge_h: i32 = -1,
    last_badge_angle: ?i32 = null,
    last_arrow_size: i32 = 0,

    // Initialize an idle overlay controller bound to platform and config.
    pub fn init(allocator: std.mem.Allocator, platform: *const types.Platform, cfg: *config.Config) OverlaySession {
        return .{
            .allocator = allocator,
            .platform = platform,
            .cfg = cfg,
        };
    }

    // Free all retained scratch buffers and annotation history.
    pub fn deinit(self: *OverlaySession) void {
        self.set_hover(.{}, false);
        self.dismiss_ocr(true);
        self.clear_live_anno();
        self.clear_edit_snapshot();
        self.annotations.deinit(self.allocator);
        if (self.canvas_buf.len > 0) self.allocator.free(self.canvas_buf);
        if (self.toolbar_buf.len > 0) self.allocator.free(self.toolbar_buf);
        if (self.propbar_buf.len > 0) self.allocator.free(self.propbar_buf);
        if (self.handles_buf.len > 0) self.allocator.free(self.handles_buf);
        if (self.tooltip_buf.len > 0) self.allocator.free(self.tooltip_buf);
        if (self.magnifier_buf.len > 0) self.allocator.free(self.magnifier_buf);
        if (self.badge_buf.len > 0) self.allocator.free(self.badge_buf);
    }

    // Return true when an interactive capture overlay is open.
    pub fn is_active(self: *const OverlaySession) bool {
        return self.phase != .idle;
    }

    pub fn ready(self: *const OverlaySession, session: u64) bool {
        return self.phase == .editing and session == self.stream.session and self.size_editor == null and self.bar_grab == null and !self.sliding and self.popup.count == 0 and self.pressed == .none and !self.sampling_color;
    }

    fn emit(self: *OverlaySession, kind: events.Kind, detail: u32) void {
        self.emit_input(kind, detail, 0, 0);
    }

    fn emit_input(self: *OverlaySession, kind: events.Kind, detail: u32, modifiers: u32, wheel: f32) void {
        if (self.stream.mask & @backingInt(kind) == 0) return;
        self.stream.push(.{
            .kind = kind,
            .detail = detail,
            .display = self.active_display,
            .point = self.cursor,
            .selection = self.selection,
            .tool = @backingInt(self.active_tool),
            .angle = self.rotation.radians,
            .modifiers = modifiers,
            .wheel = wheel,
        });
    }

    // Return active light or dark UI palette based on user configuration.
    fn current_palette(self: *const OverlaySession) *const toolbar.UiPalette {
        return if (self.cfg.is_dark()) &toolbar.PAL_DARK else &toolbar.PAL_LIGHT;
    }

    // Build current PropBarState reflecting either a picked annotation or active tool defaults.
    fn current_prop_state(self: *const OverlaySession) toolbar.PropBarState {
        if (self.picked_anno) |idx| {
            if (idx < self.annotations.items.items.len) {
                const a = &self.annotations.items.items[idx];
                return .{
                    .tool = a.tool,
                    .groups = self.groups,
                    .pin_edit = self.pin_edit,
                    .show_ocr = self.cfg.ocr_enabled and self.platform.ocr_recognize_async != null,
                    .custom_size = a.custom_size,
                    .zoom = a.lens_zoom_milli,
                    .zoom_limit = if (a.tool == .lens) a.lens(self.selection).limit else 6000,
                    .can_front = idx + 1 < self.annotations.items.items.len,
                    .can_back = idx > 0,
                    .size_index = a.size_index,
                    .color_index = self.color_index,
                    .fill_style = a.fill_style,
                    .line_style = a.line_style,
                    .uniform_arrow = a.uniform_arrow,
                    .random_mosaic = a.mosaic_seed != 0,
                    .marker_alpha = a.alpha,
                    .text_style = a.text_style,
                    .has_picked = true,
                    .sampling_color = self.sampling_color,
                };
            }
        }
        return .{
            .tool = self.active_tool,
            .groups = self.groups,
            .pin_edit = self.pin_edit,
            .show_ocr = self.cfg.ocr_enabled and self.platform.ocr_recognize_async != null,
            .custom_size = self.custom_sizes[@backingInt(self.active_tool)],
            .zoom = self.lens_zoom_milli,
            .size_index = self.size_index,
            .color_index = self.color_index,
            .fill_style = self.fill_style,
            .line_style = self.line_style,
            .uniform_arrow = self.cfg.uniform_arrow,
            .random_mosaic = self.random_mosaic,
            .marker_alpha = self.marker_alpha,
            .text_style = self.text_style,
            .has_picked = false,
            .sampling_color = self.sampling_color,
        };
    }

    // Start a new interactive capture session across all monitors.
    pub fn begin(self: *OverlaySession, color_pick_only: bool, ocr_show: bool, ocr_copy: bool) bool {
        if (self.phase != .idle) return false;
        if ((ocr_show or ocr_copy) and (!self.cfg.ocr_enabled or self.platform.ocr_recognize_async == null)) return false;
        const cap_begin = self.platform.capture_begin orelse return false;

        // The native host can now choose a small live tile instead of a full capture.
        self.color_pick_only = color_pick_only;
        self.picker_length = 0;
        self.picker_ready = false;
        self.displays = .{};
        if (!cap_begin(self.platform.context, &self.displays) or self.displays.count <= 0) {
            self.color_pick_only = false;
            return false;
        }

        self.phase = .choosing;
        self.pin_edit = false;
        self.size_editor = null;
        self.badge_rect = .{};
        self.magnifier_rect = .{};
        self.bar_position = null;
        self.bar_grab = null;
        self.rotation = .{};
        self.last_arrow_size = 0;
        self.last_badge_angle = null;
        self.snap_manual = false;
        self.pending_action = .none;
        self.groups = if (self.cfg.remember_tools) .{
            .shape = @fromBackingInt(@intCast(self.cfg.shape_tool)),
            .brush = @fromBackingInt(@intCast(self.cfg.brush_tool)),
            .stroke = self.cfg.stroke_choice,
        } else .{};
        self.line_style = @fromBackingInt(@intCast(self.groups.stroke % 3));
        if (self.groups.stroke >= 3) self.cfg.uniform_arrow = self.groups.stroke >= 6;
        self.popup = .{};
        self.sliding = false;
        self.pressed = .none;
        self.recent_brush = null;
        self.handle_size = 0;
        self.canvas_area = .{};
        self.custom_sizes = @splat(0);
        self.text_style = if (self.cfg.remember_tools) self.cfg.text_style else annotation.TEXT_SHADOW;
        self.cursor = .{};
        self.resize_anno = .none;
        self.ocr_after_select = ocr_show or ocr_copy;
        self.ocr_copy_directly = ocr_copy;
        self.sampling_color = false;
        self.show_hex = self.cfg.picker_hex_default;
        self.active_display = 0;
        self.selection = .{};
        self.snap_count = 0;
        self.snap_index = 0;
        self.active_tool = .none;
        self.picked_anno = null;
        self.typing_text = false;
        self.hover = .{};
        self.tooltip_visible = false;
        self.clear_live_anno();
        self.clear_edit_snapshot();
        self.annotations.clear(self.allocator);
        self.last_badge_w = -1;
        self.last_badge_h = -1;

        self.stream.session +%= 1;
        self.emit(.begin, 0);
        if (self.suppress_first_frame) return true;
        self.setup_initial_layers();
        self.dirty_layers = true;
        // Snap before presenting when the host has a desktop cursor. Otherwise
        // let the first real pointer event supply the magnifier's coordinates.
        self.dirty_magnifier = false;
        if (self.displays.has_cursor) {
            const pt = self.displays.cursor;
            for (self.displays.displays[0..@intCast(self.displays.count)], 0..) |d, i| {
                if (!d.bounds.contains(pt.x, pt.y)) continue;
                self.active_display = @intCast(i);
                self.on_pointer(&.{ .display_index = self.active_display, .x = pt.x - d.bounds.left, .y = pt.y - d.bounds.top });
                return true;
            }
        }
        self.flush_layers();
        return true;
    }

    // Present the pin and controls together, without a desktop capture or a dimmed first frame.
    pub fn begin_pin_edit(self: *OverlaySession, frame: Rect) bool {
        if (frame.is_empty() or self.is_active()) return false;
        self.suppress_first_frame = true;
        const opened = self.begin(false, false, false);
        self.suppress_first_frame = false;
        if (!opened) return false;
        const disp = &self.displays.displays[0];
        if (frame.left < 0 or frame.top < 0 or frame.right > disp.pixel_width or frame.bottom > disp.pixel_height) {
            self.cancel();
            return false;
        }
        self.pin_edit = true;
        self.phase = .editing;
        self.selection = frame;
        self.setup_initial_layers();
        self.dirty_magnifier = false;
        self.emit(.selection, 0);
        self.dirty_layers = true;
        self.dirty_toolbar = true;
        self.dirty_badge = true;
        self.flush_layers();
        return true;
    }

    // A host may ask for the next confirmed selection or request physical
    // desktop pixels immediately. A direct read never presents the overlay.
    pub fn capture_to(self: *OverlaySession, full: bool, requested: ?*const Rect, sink: CaptureSink, ctx: ?*anyopaque) bool {
        if (self.is_active() or (full and requested != null)) return false;
        self.suppress_first_frame = full or requested != null;
        const opened = self.begin(false, false, false);
        self.suppress_first_frame = false;
        if (!opened) return false;
        if (full or requested != null) {
            var desktop = Rect{};
            const screens = self.displays.displays[0..@intCast(self.displays.count)];
            for (screens) |d| desktop = desktop.unite(d.bounds);
            const box = if (requested) |r| r.* else desktop;
            if (box.is_empty() or !box.intersect(desktop).equals(box)) {
                self.cancel();
                return false;
            }
            for (screens, 0..) |d, index| {
                if (!box.intersect(d.bounds).equals(box)) continue;
                if (box.right - d.bounds.left > d.pixel_width or box.bottom - d.bounds.top > d.pixel_height) {
                    self.cancel();
                    return false;
                }
                self.active_display = @intCast(index);
                self.selection = .{ .left = box.left - d.bounds.left, .top = box.top - d.bounds.top, .right = box.right - d.bounds.left, .bottom = box.bottom - d.bounds.top };
                self.emit(.selection, 0);
                self.sink = sink;
                self.sink_ctx = ctx;
                self.finish_copy();
                if (self.is_active()) self.cancel();
                return true;
            }
            // Mixed monitors have no shared transfer function. Compose the
            // same tone-mapped desktop used for the SDR preview.
            const w: usize = @intCast(box.width());
            const h: usize = @intCast(box.height());
            if (w * h > 128 * 1024 * 1024) {
                self.cancel();
                return false;
            }
            const image = self.allocator.alloc(u32, w * h) catch {
                self.cancel();
                return false;
            };
            defer self.allocator.free(image);
            @memset(image, 0xff000000);
            var any = false;
            for (screens, 0..) |d, index| {
                const part = box.intersect(d.bounds);
                if (part.is_empty()) continue;
                self.active_display = @intCast(index);
                const cpu = self.ensure_cpu_pixels() orelse {
                    self.cancel();
                    return false;
                };
                if (part.right - d.bounds.left > cpu.pixel_width or part.bottom - d.bounds.top > cpu.pixel_height) {
                    self.cancel();
                    return false;
                }
                const width: usize = @intCast(part.width());
                const pitch: usize = @intCast(cpu.stride_pixels);
                const dx: usize = @intCast(part.left - box.left);
                const sx: usize = @intCast(part.left - d.bounds.left);
                var y = part.top;
                while (y < part.bottom) : (y += 1) {
                    const iy: usize = @intCast(y - d.bounds.top);
                    const oy: usize = @intCast(y - box.top);
                    @memcpy(image[oy * w + dx ..][0..width], cpu.pixels_bgra.?[iy * pitch + sx ..][0..width]);
                }
                any = true;
            }
            if (any) {
                self.active_display = -1;
                self.selection = box;
                self.emit(.selection, 0);
                self.emit(.output, @backingInt(toolbar.ToolbarButtonId.action_ok));
            }
            self.cancel();
            if (!any) return false;
            sink(ctx, -1, box, image.ptr, null, 0);
            return true;
        }
        self.sink = sink;
        self.sink_ctx = ctx;
        return true;
    }

    // Cancel and close the active capture overlay, releasing capture memory.
    pub fn cancel(self: *OverlaySession) void {
        if (self.phase == .idle) return;
        self.set_hover(.{}, false);
        self.dismiss_ocr(true);
        self.emit(.end, 0);
        self.phase = .idle;
        self.color_pick_only = false;
        if (self.canvas_buf.len != 0) self.allocator.free(self.canvas_buf);
        self.canvas_buf = &.{};
        self.sampling_color = false;
        self.pressed = .none;
        self.picked_anno = null;
        self.recent_brush = null;
        self.typing_text = false;
        self.clear_live_anno();
        self.clear_edit_snapshot();
        self.annotations.clear(self.allocator);
        if (self.platform.capture_end) |end_fn| {
            end_fn(self.platform.context);
        }
        if (self.sink) |notify| {
            const ctx = self.sink_ctx;
            self.sink = null;
            self.sink_ctx = null;
            notify(ctx, -1, .{}, null, null, 0);
        }
    }

    // Bind captured GPU background textures and solid dim/frame colors once per display.
    fn setup_initial_layers(self: *OverlaySession) void {
        const layer_get = self.platform.layer_get orelse return;
        const bind_tex = self.platform.layer_bind_texture;
        const set_solid = self.platform.layer_set_solid;
        const set_box = self.platform.layer_set_box;
        const frame_bgra = 0xFF000000 | self.current_palette().frame_blue;

        var d_idx: i32 = 0;
        while (d_idx < self.displays.count) : (d_idx += 1) {
            const disp = &self.displays.displays[@intCast(d_idx)];
            const local_full = Rect{ .left = 0, .top = 0, .right = disp.pixel_width, .bottom = disp.pixel_height };

            const bg = layer_get(self.platform.context, d_idx, .background);
            if (bind_tex) |fn_bind| {
                if (disp.native_texture != null) {
                    fn_bind(self.platform.context, bg, disp.native_texture, disp.pixel_width, disp.pixel_height);
                }
            }
            if (set_box) |fn_box| fn_box(self.platform.context, bg, local_full, 255, true);

            const dim_kinds = [_]types.LayerKind{ .dim_top, .dim_bottom, .dim_left, .dim_right };
            for (dim_kinds) |k| {
                const h = layer_get(self.platform.context, d_idx, k);
                if (set_solid) |fn_solid| fn_solid(self.platform.context, h, DIM_PREMUL_BGRA);
                if (set_box) |fn_box| fn_box(self.platform.context, h, if (k == .dim_top) local_full else .{}, 255, k == .dim_top and !self.color_pick_only and !self.pin_edit);
            }

            const frame_kinds = [_]types.LayerKind{ .frame_top, .frame_bottom, .frame_left, .frame_right };
            for (frame_kinds) |k| {
                const h = layer_get(self.platform.context, d_idx, k);
                if (set_solid) |fn_solid| fn_solid(self.platform.context, h, frame_bgra);
                if (set_box) |fn_box| fn_box(self.platform.context, h, .{}, 255, false);
            }

            const hidden_kinds = [_]types.LayerKind{ .canvas, .handles, .toolbar, .propbar, .magnifier, .size_badge, .tooltip, .direction, .popup };
            for (hidden_kinds) |k| {
                const h = layer_get(self.platform.context, d_idx, k);
                if (set_box) |fn_box| fn_box(self.platform.context, h, .{}, 255, false);
            }
        }
    }

    fn selectable(r: Rect) bool {
        return r.width() >= 4 and r.height() >= 4;
    }

    // A click can overtake a pending move. Never expand a stale preview to
    // an unseen parent window or the whole display.
    fn snap_at(self: *const OverlaySession, p: Point) Rect {
        if (self.snap_count == 0) return .{};
        // A window behind a different foreground window can still contain
        // the press point. Only accept a recent preview at the click position.
        if (self.platform.snap_query_async != null and !self.snap_manual and
            (@abs(self.snap_point.x - p.x) > 3 or @abs(self.snap_point.y - p.y) > 3)) return .{};
        const chosen = self.snap_rects[self.snap_index];
        return if (chosen.contains(p.x, p.y)) chosen else .{};
    }

    // Receive asynchronous window/element snap rectangles from platform backend.
    pub fn on_snap_result(self: *OverlaySession, display_index: i32, rects: [*]const Rect, count: i32) void {
        if (self.phase != .choosing or self.color_pick_only or display_index != self.active_display) return;
        const limit: usize = @intCast(@min(@max(count, 0), types.MAX_SNAP_RECTS));
        var n: usize = 0;
        for (rects[0..limit]) |r| {
            if (!selectable(r)) continue;
            // Overlapping siblings aren't parents. The wheel only expands the box.
            if (n > 0 and !r.intersect(self.snap_rects[n - 1]).equals(self.snap_rects[n - 1])) continue;
            self.snap_rects[n] = r;
            n += 1;
        }
        self.snap_point = self.cursor;
        self.snap_count = n;
        self.snap_index = 0;
        if (self.snap_manual) {
            self.snap_manual = false;
            for (self.snap_rects[0..n], 0..) |r, i| {
                if (r.equals(self.selection)) {
                    self.snap_index = i;
                    self.snap_manual = true;
                    break;
                }
            }
        }
        self.selection = if (n > 0) self.snap_rects[self.snap_index] else .{};
        self.dirty_layers = true;
        self.dirty_badge = true;
        self.flush_layers();
    }

    // Handle normalized pointer events from any per-display overlay window.
    pub fn on_pointer(self: *OverlaySession, event: *const types.PointerEvent) void {
        if (self.phase == .idle) return;
        if (event.display_index < 0 or event.display_index >= self.displays.count) return;

        // Mouse capture can be interrupted or end on a different monitor.
        // A later drag must never release an earlier toolbar press.
        if (self.pressed != .none and (event.kind == .down or
            (event.kind == .up and event.display_index != self.active_display)))
        {
            self.pressed = .none;
            self.set_hover(.{}, false);
            self.dirty_toolbar = true;
            if (event.display_index != self.active_display) self.flush_layers();
        }

        if (self.phase == .choosing and event.display_index != self.active_display) {
            self.setup_initial_layers();
            self.selection = .{};
            self.last_badge_w = -1;
            self.last_badge_h = -1;
            self.dirty_layers = true;
            self.active_display = event.display_index;
            self.snap_count = 0;
            self.snap_manual = false;
            self.snap_index = 0;
        }
        if (event.display_index != self.active_display) {
            if (event.kind == .up or event.kind == .down) self.text_cursor.dragging = false;
            if (event.kind == .up and event.button == .left) {
                // Another display's coordinates are local to that display. End
                // this gesture at the last point on the original canvas.
                self.bar_grab = null;
                if (self.sliding) self.end_slider();
                if (self.phase == .dragging_select) {
                    // Never dispatch a quick save/copy on an interrupted selection.
                    self.phase = .choosing;
                    self.selection = .{};
                    self.snap_count = 0;
                    self.snap_manual = false;
                    self.dirty_layers = true;
                    self.dirty_badge = true;
                } else if (self.phase != .editing) {
                    self.original_cursor = self.cursor;
                    self.handle_pointer_up(&.{ .kind = .up, .button = .left, .display_index = self.active_display, .x = self.cursor.x, .y = self.cursor.y });
                }
                self.flush_layers();
            }
            if (event.kind == .move and (self.hover.item != .none or self.popup.hover != null)) {
                if (self.popup.hover != null) {
                    self.popup.hover = null;
                    self.dirty_popup = true;
                }
                self.set_hover(.{}, false);
                self.flush_layers();
            }
            return;
        }

        self.original_cursor = self.cursor;
        self.cursor = .{ .x = event.x, .y = event.y };
        defer if (event.kind == .move and self.phase != .idle) self.emit_input(.motion, 0, event.modifiers, 0);
        if (self.stream.mask != 0 and event.kind != .move) {
            const detail = @as(u32, @intCast(@backingInt(event.kind))) | (@as(u32, @intCast(@backingInt(event.button))) << 8);
            self.emit_input(.pointer, detail, event.modifiers, event.wheel_delta_y);
        }
        if (self.color_pick_only) {
            if (event.kind == .down or event.kind == .double_click) {
                if (event.button == .right) return self.cancel();
                if (event.button == .left) self.copy_cursor_color();
            }
            self.dirty_magnifier = true;
            self.flush_layers();
            return;
        }
        if (self.bar_grab) |*grab| {
            if (event.kind == .move or event.kind == .up) {
                // A click in the gap must not detach the bars from the selection.
                if (!grab.moved and @abs(event.x - self.drag_anchor.x) < 4 and @abs(event.y - self.drag_anchor.y) < 4) {
                    if (event.kind == .up) self.bar_grab = null;
                    return;
                }
                grab.moved = true;
                self.bar_position = .{ .x = event.x - grab.offset.x, .y = event.y - grab.offset.y };
                if (event.kind == .up) self.bar_grab = null;
            } else if (event.kind == .down and event.button == .right) {
                self.bar_position = grab.before;
                self.bar_grab = null;
            } else return;
            self.dirty_layers = true;
            self.flush_layers();
            return;
        }
        if (self.size_editor) |*panel| {
            if (event.kind == .down) {
                if (event.button != .left or !panel.rect.contains(event.x, event.y)) {
                    self.close_size_editor(false);
                } else {
                    for (0..6) |i| {
                        if (!panel.item(i).contains(event.x, event.y)) continue;
                        if (i < 4) panel.select(i) else self.close_size_editor(i == 5);
                        break;
                    }
                }
                self.dirty_popup = true;
                self.flush_layers();
            }
            return;
        }
        if (self.popup.count > 0) {
            const hit = self.popup.hit(event.x, event.y);
            switch (event.kind) {
                .move => {
                    if (self.popup.hover == hit) return;
                    self.popup.hover = hit;
                },
                .down, .double_click => {
                    if (event.button == .left and hit != null) self.choose_variant(hit.?);
                    self.popup = .{};
                },
                .wheel => self.step_popup(event.wheel_delta_y < 0),
                .up => return,
            }
            self.update_popup_hover(event.kind == .wheel);
            self.flush_layers();
            return;
        }
        if (self.sliding) {
            if (event.kind == .move or event.kind == .up) self.move_slider(event.x);
            if (event.kind == .up or (event.kind == .down and event.button == .right)) self.end_slider();
            self.flush_layers();
            return;
        }
        if (self.text_cursor.dragging) {
            self.text_cursor.dragging = event.kind == .move;
            if ((event.kind == .move or event.kind == .up) and self.is_editing_text()) {
                self.place_text_cursor(true);
                self.flush_layers();
                return;
            }
        }

        switch (event.kind) {
            .move => self.handle_pointer_move(event),
            .down => self.handle_pointer_down(event),
            .up => self.handle_pointer_up(event),
            .double_click => self.handle_double_click(),
            .wheel => self.handle_wheel(event),
        }

        if (self.phase != .idle) self.flush_layers();
    }

    fn open_size_editor(self: *OverlaySession) void {
        const d = &self.displays.displays[@intCast(self.active_display)];
        self.size_editor = toolbar.SizeEditor.open(self.selection, .{ .right = d.pixel_width, .bottom = d.pixel_height }, d.scale_factor);
        self.dirty_popup = true;
    }

    fn close_size_editor(self: *OverlaySession, apply: bool) void {
        if (apply) {
            const d = &self.displays.displays[@intCast(self.active_display)];
            self.selection = self.size_editor.?.value(.{ .right = d.pixel_width, .bottom = d.pixel_height });
            self.emit(.selection, 0);
            self.dirty_layers = true;
            self.dirty_toolbar = true;
            self.dirty_badge = true;
            self.dirty_canvas = true;
        }
        self.size_editor = null;
        self.dirty_popup = true;
    }

    // Repaint only the row whose highlight changed. Nothing is scheduled while
    // the pointer stays inside one control, even for a high-rate mouse.
    fn set_hover(self: *OverlaySession, next: toolbar.Hover, immediate: bool) void {
        self.key_focus = false;
        if (self.hover.rect.equals(next.rect) and std.meta.eql(self.hover.item, next.item)) return;
        self.hover_main = self.hover_main or self.hover.button() != next.button();
        self.hover_prop = self.hover_prop or self.hover.property() or next.property();
        self.hover = next;
        const enabled = next.item != .none and self.pressed == .none;
        const show_now = enabled and (immediate or self.platform.tooltip_timer == null);
        self.dirty_tooltip = self.dirty_tooltip or self.tooltip_visible or show_now;
        self.tooltip_visible = show_now;
        if (self.platform.tooltip_timer) |timer| timer(self.platform.context, if (enabled and !show_now) 450 else 0);
    }

    fn update_popup_hover(self: *OverlaySession, immediate: bool) void {
        self.dirty_popup = true;
        // Opacity rows already show their numerical values.
        if (!self.popup.opacity) {
            if (self.popup.hover) |i| return self.set_hover(.{ .rect = self.popup.item(i), .item = .{ .variant = i } }, immediate);
        }
        self.set_hover(.{}, false);
    }

    pub fn show_tooltip(self: *OverlaySession) void {
        if (self.phase != .editing or self.hover.item == .none or self.pressed != .none or self.tooltip_visible) return;
        self.tooltip_visible = true;
        self.dirty_tooltip = true;
        self.flush_layers();
    }

    // Traverse the visible buttons in drawing order, skipping disabled history.
    fn step_focus(self: *OverlaySession, backwards: bool) void {
        const bar = &self.tb_layout;
        const n = bar.buttons.len;
        var i: usize = if (backwards) 0 else n - 1;
        if (self.key_focus) {
            for (bar.buttons, 0..) |id, index| {
                if (id == self.hover.button()) {
                    i = index;
                    break;
                }
            }
        }
        for (0..n) |_| {
            i = (i + if (backwards) n - 1 else 1) % n;
            const id = bar.buttons[i];
            if (id == .none or (id == .action_undo and !self.annotations.can_undo()) or
                (id == .action_redo and !self.annotations.can_redo())) continue;
            self.set_hover(.{ .rect = bar.button_rects[i], .item = .{ .button = id } }, true);
            self.key_focus = true;
            break;
        }
    }

    // Handle normalized keyboard events while capturing or editing.
    pub fn on_key(self: *OverlaySession, event: *const types.KeyEvent) void {
        if (self.phase == .idle or !event.is_down) return;
        self.recent_brush = null;

        self.emit_input(.key, @intCast(@backingInt(event.key)), event.modifiers, 0);
        if (self.color_pick_only) {
            if (event.key == .escape) return self.cancel();
            if (event.key == .tab or event.virtual_key == 0x10) {
                self.show_hex = !self.show_hex;
                self.cfg.picker_hex_default = self.show_hex;
            } else if (event.key == .enter or self.cfg.editor_binding(event) == .color) {
                self.copy_cursor_color();
            } else return;
            self.dirty_magnifier = true;
            self.flush_layers();
            return;
        }
        const ctrl_or_cmd = (event.modifiers & (types.MOD_CTRL | types.MOD_SUPER)) != 0;
        const shift = (event.modifiers & types.MOD_SHIFT) != 0;

        if (self.bar_grab) |grab| {
            if (event.key == .escape) {
                self.bar_position = grab.before;
                self.bar_grab = null;
                self.dirty_layers = true;
                self.flush_layers();
            }
            return;
        }
        if (self.size_editor) |*panel| {
            switch (event.key) {
                .enter, .escape => self.close_size_editor(event.key == .enter),
                else => panel.input(event.key, event.virtual_key, shift),
            }
            self.dirty_popup = true;
            self.flush_layers();
            return;
        }
        if (self.phase == .rotating) {
            if (event.key == .escape) {
                self.rotation = self.rotation_before_drag;
                self.phase = .editing;
                self.dirty_layers = true;
                self.flush_layers();
            }
            return;
        }
        if (self.popup.count != 0) {
            switch (event.key) {
                .escape => self.popup = .{},
                .up, .down => self.step_popup(event.key == .down),
                .enter => {
                    self.choose_variant(self.popup.hover orelse self.popup.selected);
                    self.popup = .{};
                },
                else => return,
            }
            self.update_popup_hover(true);
            self.flush_layers();
            return;
        }
        if (self.sliding) {
            if (event.key == .escape) self.end_slider();
            self.flush_layers();
            return;
        }
        // Text input owns its shortcuts. In particular, Select All and Copy
        // must never expand or export the capture while typing.
        const typing = self.is_editing_text();
        const binding = self.cfg.editor_binding(event);
        const history = ctrl_or_cmd and (event.key == .z or event.key == .y) and (binding == .undo or binding == .redo);
        if (typing and !history and event.key != .escape and event.key != .enter) {
            const text = self.annotations.items.items[self.picked_anno.?].text_utf8.items;
            const before = self.text_cursor;
            switch (self.text_cursor.key(text, event, self.platform)) {
                .none => return,
                .move => self.dirty_canvas = true,
                .delete => if (!self.replace_text("")) {
                    self.text_cursor = before;
                    return;
                },
            }
            self.flush_layers();
            return;
        }

        if (!typing and self.phase == .editing and self.pressed == .none and !ctrl_or_cmd and event.modifiers & types.MOD_ALT == 0) {
            if (event.key == .tab and event.virtual_key != 0x10) {
                self.step_focus(shift);
                self.flush_layers();
                return;
            }
            if (self.key_focus and (event.key == .enter or event.virtual_key == 32)) {
                self.trigger_toolbar_button(self.hover.button());
                if (self.is_active()) self.flush_layers();
                return;
            }
        }

        if (binding != .none) {
            self.set_hover(.{}, false);
            if (binding == .color and self.phase == .choosing) {
                self.copy_cursor_color();
            } else if (binding == .all and !self.pin_edit and
                (self.phase == .choosing or self.phase == .editing))
            {
                const disp = &self.displays.displays[@intCast(self.active_display)];
                self.rotation = .{};
                self.selection = .{ .right = disp.pixel_width, .bottom = disp.pixel_height };
                self.phase = .editing;
                self.emit(.selection, 0);
                self.dirty_layers = true;
                self.dirty_toolbar = true;
                self.dirty_badge = true;
            } else if (self.phase == .editing) {
                switch (binding) {
                    .copy => self.finish_copy(),
                    .gif => self.finish_record(true),
                    .size => if (!self.pin_edit) self.open_size_editor(),
                    else => {
                        for (toolbar.button_keys, 0..) |action, i| {
                            if (action == binding) {
                                self.trigger_toolbar_button(@fromBackingInt(@intCast(i)));
                                break;
                            }
                        }
                    },
                }
            }
            if (self.is_active()) self.flush_layers();
            return;
        }

        if (event.key == .escape or event.key == .enter) self.set_hover(.{}, false);
        switch (event.key) {
            .escape => self.unwind_or_cancel(false),
            .tab => {
                if (self.phase == .choosing) {
                    self.show_hex = !self.show_hex;
                    self.dirty_magnifier = true;
                }
            },
            .enter => {
                if (self.is_editing_text()) {
                    self.typing_text = false;
                    self.picked_anno = null;
                    self.dirty_canvas = true;
                    self.dirty_toolbar = true;
                    self.dirty_layers = true;
                } else if (self.phase == .editing and !self.selection.is_empty()) {
                    self.confirm_image();
                }
            },
            .a, .s, .d, .w => {
                if (!ctrl_or_cmd and self.phase == .editing and !typing) {
                    const step: i32 = if (shift) 10 else 1;
                    const dx: i32 = if (event.key == .a) -step else if (event.key == .d) step else 0;
                    const dy: i32 = if (event.key == .w) -step else if (event.key == .s) step else 0;
                    self.nudge_active(dx, dy);
                }
            },
            .left => if (self.phase == .editing) self.nudge_active(if (shift) -10 else -1, 0),
            .right => if (self.phase == .editing) self.nudge_active(if (shift) 10 else 1, 0),
            .up => if (self.phase == .editing) self.nudge_active(0, if (shift) -10 else -1),
            .down => if (self.phase == .editing) self.nudge_active(0, if (shift) 10 else 1),
            .backspace, .delete => {
                if (self.phase == .editing) {
                    if (self.picked_anno) |idx| {
                        self.annotations.remove_at(self.allocator, idx) catch return;
                        self.picked_anno = null;
                        self.typing_text = false;
                        self.dirty_canvas = true;
                        self.dirty_toolbar = true;
                        self.dirty_layers = true;
                    }
                }
            },
            else => {},
        }

        if (self.phase != .idle) self.flush_layers();
    }

    fn measure_text(self: *const OverlaySession, anno: *annotation.Annotation) void {
        anno.measure_text(self.platform, self.displays.displays[@intCast(self.active_display)].scale_factor);
    }

    fn replace_text(self: *OverlaySession, text: []const u8) bool {
        const idx = self.picked_anno.?;
        if (!self.text_cursor.replace(&self.annotations, idx, self.allocator, text)) return false;
        self.measure_text(&self.annotations.items.items[idx]);
        self.dirty_canvas = true;
        return true;
    }

    // IME commits and paste replace the current selection at codepoint boundaries.
    pub fn on_text_input(self: *OverlaySession, text_utf8: []const u8) void {
        if (text_utf8.len == 0 or !self.is_editing_text() or self.sliding or self.size_editor != null or
            self.bar_grab != null or self.popup.count != 0 or self.sampling_color or !std.unicode.utf8ValidateSlice(text_utf8)) return;
        if (!self.replace_text(text_utf8)) return;
        self.emit(.text, 0);
        self.flush_layers();
    }

    // Layered Escape/right-click unwind matching original sniplite behavior.
    fn unwind_or_cancel(self: *OverlaySession, right: bool) void {
        if (!right and self.ocr_open and self.phase == .editing) {
            self.dismiss_ocr(true);
            return;
        }
        if (self.phase == .drawing_anno) {
            self.clear_live_anno();
            self.phase = .editing;
            self.dirty_canvas = true;
            return;
        }
        if (self.phase == .grabbing_endpoint or self.phase == .moving_anno) {
            self.commit_edit_snapshot();
            self.phase = .editing;
        }
        if (self.sampling_color) {
            self.sampling_color = false;
            self.dirty_toolbar = true;
        } else if (self.picked_anno != null) {
            self.typing_text = false;
            self.picked_anno = null;
            self.dirty_canvas = true;
            self.dirty_toolbar = true;
            self.dirty_layers = true;
        } else if (self.active_tool != .none) {
            self.active_tool = .none;
            self.dirty_toolbar = true;
            self.dirty_layers = true;
        } else {
            const ask = self.cfg.exit_ask;
            if (ask == .both or (if (right) ask == .right_only else ask == .esc_only)) {
                if (self.platform.confirm_exit) |confirm| {
                    if (!confirm(self.platform.context)) return;
                }
            }
            self.cancel();
        }
    }

    // Dragging selects a text object without starting an input session.
    fn is_editing_text(self: *const OverlaySession) bool {
        if (self.phase != .editing or !self.typing_text) return false;
        const idx = self.picked_anno orelse return false;
        return idx < self.annotations.items.items.len and self.annotations.items.items[idx].tool == .text;
    }

    // Constrain end point relative to start when Shift is held (square or 45-degree angle).
    fn constrain_end_point(tool: ToolKind, start: Point, cur: Point, shift: bool) Point {
        if (!shift) return cur;
        const dx = cur.x - start.x;
        const dy = cur.y - start.y;
        switch (tool) {
            .rect, .ellipse, .star, .lens => {
                const side: i32 = @intCast(@max(@abs(dx), @abs(dy)));
                return .{
                    .x = start.x + (if (dx >= 0) side else -side),
                    .y = start.y + (if (dy >= 0) side else -side),
                };
            },
            .line, .arrow => {
                const dxf: f32 = @floatFromInt(dx);
                const dyf: f32 = @floatFromInt(dy);
                const len = @sqrt(dxf * dxf + dyf * dyf);
                const angle = std.math.atan2(dyf, dxf);
                const step = std.math.pi / 4.0;
                const snapped = @round(angle / step) * step;
                return .{
                    .x = start.x + @as(i32, @intFromFloat(@round(@cos(snapped) * len))),
                    .y = start.y + @as(i32, @intFromFloat(@round(@sin(snapped) * len))),
                };
            },
            else => return cur,
        }
    }

    // Process pointer move across choosing, dragging, resizing, drawing, and grabbing phases.
    fn handle_pointer_move(self: *OverlaySession, event: *const types.PointerEvent) void {
        const disp = &self.displays.displays[@intCast(self.active_display)];
        const shift = (event.modifiers & types.MOD_SHIFT) != 0;

        switch (self.phase) {
            .choosing => {
                self.dirty_magnifier = true;
                self.dirty_layers = true;
                // Keep the wheel's choice on this control, not its siblings.
                if (self.snap_manual and self.snap_count > 0 and !self.snap_rects[0].contains(self.cursor.x, self.cursor.y))
                    self.snap_manual = false;
                if (self.platform.snap_query_async) |query_fn| {
                    query_fn(self.platform.context, self.active_display, self.cursor, snap_trampoline, self);
                }
            },
            .dragging_select => {
                self.selection = Rect.from_corners(self.drag_anchor, self.cursor).intersect(.{
                    .left = 0,
                    .top = 0,
                    .right = disp.pixel_width,
                    .bottom = disp.pixel_height,
                });
                self.dirty_layers = true;
                self.dirty_magnifier = true;
                self.dirty_badge = true;
            },
            .rotating => {
                const delta = Rotation.angle(self.selection, self.cursor) - Rotation.angle(self.selection, self.drag_anchor);
                const next = Rotation.from_angle(self.rotation_before_drag.radians + delta, event.modifiers);
                if (self.rotation.radians != next.radians) {
                    self.rotation = next;
                    self.dirty_layers = true;
                    self.dirty_badge = true;
                }
            },
            .moving_select => {
                const dx = self.cursor.x - self.drag_anchor.x;
                const dy = self.cursor.y - self.drag_anchor.y;
                const w = self.selection_before_drag.width();
                const h = self.selection_before_drag.height();
                const nx = @max(0, @min(self.selection_before_drag.left + dx, disp.pixel_width - w));
                const ny = @max(0, @min(self.selection_before_drag.top + dy, disp.pixel_height - h));
                self.selection = .{ .left = nx, .top = ny, .right = nx + w, .bottom = ny + h };
                self.dirty_layers = true;
            },
            .resizing_select => {
                const delta = self.rotation.inverse(.{ .x = self.cursor.x - self.drag_anchor.x, .y = self.cursor.y - self.drag_anchor.y });
                var r = resize_box(self.selection_before_drag, self.active_handle, delta.x, delta.y);
                if (self.rotation.radians != 0) {
                    const base = self.selection_before_drag;
                    const center = Point{ .x = @divTrunc(r.left + r.right, 2), .y = @divTrunc(r.top + r.bottom, 2) };
                    const rotated = self.rotation.map(base, center, false);
                    r.left += rotated.x - center.x;
                    r.right += rotated.x - center.x;
                    r.top += rotated.y - center.y;
                    r.bottom += rotated.y - center.y;
                }
                self.selection = r.intersect(.{ .left = 0, .top = 0, .right = disp.pixel_width, .bottom = disp.pixel_height });
                self.dirty_layers = true;
                self.dirty_badge = true;
            },
            .drawing_anno => {
                if (self.live_anno) |*anno| {
                    if (anno.tool == .pen or anno.tool == .marker) {
                        anno.append_point(self.allocator, self.cursor);
                    } else {
                        anno.end = constrain_end_point(anno.tool, anno.start, self.cursor, shift);
                    }
                    self.dirty_canvas = true;
                }
            },
            .moving_anno => {
                if (self.picked_anno) |idx| {
                    if (idx < self.annotations.items.items.len) {
                        const dx = self.cursor.x - self.drag_anchor.x;
                        const dy = self.cursor.y - self.drag_anchor.y;
                        if (self.resize_anno != .none) {
                            const old = self.edit_snapshot orelse return;
                            const r = resize_box(Rect.from_corners(old.start, old.end), self.resize_anno, dx, dy);
                            const a = &self.annotations.items.items[idx];
                            a.start = .{ .x = r.left, .y = r.top };
                            a.end = .{ .x = r.right - 1, .y = r.bottom - 1 };
                        } else if (self.annotations.items.items[idx].tool == .lens) {
                            const old = &(self.edit_snapshot orelse return);
                            self.annotations.items.items[idx].drag_lens(old, self.selection, self.drag_anchor, self.cursor);
                        } else {
                            self.annotations.items.items[idx].translate(dx, dy);
                            self.drag_anchor = self.cursor;
                        }
                        self.dirty_canvas = true;
                    }
                }
            },
            .grabbing_endpoint => {
                if (self.picked_anno) |idx| {
                    if (idx < self.annotations.items.items.len) {
                        const a = &self.annotations.items.items[idx];
                        if (self.grab_part == .start_point) {
                            a.start = constrain_end_point(a.tool, a.end, self.cursor, shift);
                        } else {
                            a.end = constrain_end_point(a.tool, a.start, self.cursor, shift);
                        }
                        self.dirty_canvas = true;
                    }
                }
            },
            .editing => {
                if (self.sampling_color) {
                    self.dirty_magnifier = true;
                    return;
                }
                if (!self.hover.rect.contains(event.x, event.y))
                    self.set_hover(self.tb_layout.hover_at(event.x, event.y), false);
            },
            .idle => {},
        }
    }

    const Target = union(enum) {
        blank,
        badge,
        typing,
        move,
        resize: ResizeHandle,
        rotate,
        draw,
        box: ResizeHandle,
        endpoint: annotation.GrabPart,
        item: usize,
    };

    fn over_bar(self: *const OverlaySession, p: Point) bool {
        return self.tb_layout.prop_rect.contains(p.x, p.y) or self.tb_layout.bar_rect.contains(p.x, p.y);
    }

    // Hover and press must agree, including when two handles overlap.
    fn canvas_target(self: *const OverlaySession, p: Point) Target {
        const disp = &self.displays.displays[@intCast(self.active_display)];
        const scale = disp.scale_factor;
        const radius = @as(u32, @intFromFloat(@round(7 * scale))) / 2 + @as(u32, @intFromFloat(@round(3 * scale)));
        if (self.picked_anno) |idx| {
            if (idx < self.annotations.items.items.len) {
                const picked = &self.annotations.items.items[idx];
                if (picked.has_box_handles()) {
                    const h = hit_handle(Rect.from_corners(picked.start, picked.end), p.x, p.y, picked.grab_radius(radius));
                    if (h != .none) return .{ .box = h };
                }
                const part = picked.hit_endpoint(p.x, p.y, radius);
                if (part != .body) return .{ .endpoint = part };
            }
        }

        const local = self.rotation.map(self.selection, p, true);
        const inside = self.selection.contains(local.x, local.y);
        if (!self.pin_edit) {
            const h = hit_handle(self.selection, local.x, local.y, radius);
            if (h != .none) return .{ .resize = h };
            if (self.active_tool == .none) {
                const edge: u32 = @intFromFloat(@round(4 * scale));
                if (local.y >= self.selection.top and local.y < self.selection.bottom) {
                    if (@abs(local.x - self.selection.left) <= edge) return .{ .resize = .left };
                    if (@abs(local.x - self.selection.right) <= edge) return .{ .resize = .right };
                }
                if (local.x >= self.selection.left and local.x < self.selection.right) {
                    if (@abs(local.y - self.selection.top) <= edge) return .{ .resize = .top };
                    if (@abs(local.y - self.selection.bottom) <= edge) return .{ .resize = .bottom };
                }
            }
            if (!inside) {
                const label = self.rotation.map(self.badge_rect, p, true);
                if (self.badge_rect.contains(label.x, label.y)) return .badge;
            }
            if (self.cfg.rotate_selection and !inside) {
                const dx: f32 = @floatFromInt(@min(@abs(local.x - self.selection.left), @abs(local.x - self.selection.right)));
                const dy: f32 = @floatFromInt(@min(@abs(local.y - self.selection.top), @abs(local.y - self.selection.bottom)));
                if (self.active_tool == .none or dx * dx + dy * dy <= 484 * scale * scale) return .rotate;
            }
        }

        if (!inside) return .blank;
        if (self.annotations.items.items.len != 0) {
            const area = self.rotation.bounds(self.selection, .{ .right = disp.pixel_width, .bottom = disp.pixel_height });
            if (self.annotations.pick(p.x, p.y, scale, area, self.active_tool, self.picked_anno)) |idx| {
                if (self.typing_text and self.active_tool == .text and idx == self.picked_anno) return .typing;
                return .{ .item = idx };
            }
        }
        if (self.active_tool != .none) return .draw;
        return if (self.pin_edit) .blank else .move;
    }

    fn resize_cursor(h: ResizeHandle, radians: f32) types.Cursor {
        const axes = [_]types.Cursor{ .resize_we, .resize_nwse, .resize_ns, .resize_nesw };
        const step: i32 = @intFromFloat(@round(radians * (4.0 / std.math.pi)));
        return axes[@intCast(@mod(@as(i32, @backingInt(h)) + step, 4))];
    }

    pub fn cursor_at(self: *const OverlaySession, display: i32, p: Point) types.Cursor {
        if (self.phase == .idle or display < 0 or display >= self.displays.count) return .arrow;
        if (self.color_pick_only) return .picker;
        if (self.phase == .choosing) return .cross;
        if (display != self.active_display) return .arrow;
        if (self.sampling_color) return .picker;
        if (self.size_editor) |editor| {
            for (0..4) |i| {
                if (editor.item(i).contains(p.x, p.y)) return .text;
            }
            return .arrow;
        }
        if (self.bar_grab != null) return .move;
        if (self.sliding or self.pressed != .none or self.popup.count > 0) return .arrow;
        switch (self.phase) {
            .moving_select => return .move,
            .grabbing_endpoint => return .arrow,
            .moving_anno => return if (self.resize_anno == .none) .arrow else resize_cursor(self.resize_anno, 0),
            .resizing_select => return resize_cursor(self.active_handle, self.rotation.radians),
            .rotating => return .rotate,
            .drawing_anno => return if (self.active_tool == .marker) .marker else .cross,
            .editing => {},
            else => return .cross,
        }
        if (self.over_bar(p)) return if (self.tb_layout.background(p.x, p.y)) .move else .arrow;
        return switch (self.canvas_target(p)) {
            .move => .move,
            .item, .endpoint => .arrow,
            .box => |h| resize_cursor(h, 0),
            .resize => |h| resize_cursor(h, self.rotation.radians),
            .rotate => .rotate,
            .badge => .arrow,
            .typing => .text,
            .blank => switch (self.active_tool) {
                .none, .marker, .text => .arrow,
                else => .cross,
            },
            .draw => switch (self.active_tool) {
                .text => .text,
                .marker => .marker,
                else => .cross,
            },
        };
    }

    pub fn marker_width(self: *const OverlaySession) i32 {
        const scale = self.displays.displays[@intCast(self.active_display)].scale_factor;
        const marker = annotation.Annotation{ .tool = .marker, .color_rgb = 0, .size_index = self.size_index, .custom_size = self.custom_sizes[@backingInt(ToolKind.marker)] };
        const stroke = if (self.live_anno) |*a| a else &marker;
        return @max(1, @as(i32, @intFromFloat(@round(stroke.effective_stroke_px(scale)))));
    }

    // Handle pointer button press.
    fn handle_pointer_down(self: *OverlaySession, event: *const types.PointerEvent) void {
        self.set_hover(.{}, false);
        if (event.button == .right) {
            if (self.phase == .rotating) {
                self.rotation = self.rotation_before_drag;
                self.phase = .editing;
                self.dirty_layers = true;
                return;
            }
            if (self.phase == .editing) {
                if (self.tb_layout.hit_prop_action(event.x, event.y) == .text_outline) {
                    const choose = self.platform.choose_color orelse return;
                    const picked = self.picked_anno;
                    var color = if (picked) |i| self.annotations.items.items[i].stroke_color_rgb else self.cfg.text_outline_color;
                    if (!choose(self.platform.context, &color) or self.phase != .editing or picked != self.picked_anno) return;
                    if (picked) |idx| {
                        if (!self.capture_edit_snapshot(idx)) return;
                        const a = &self.annotations.items.items[idx];
                        a.stroke_color_rgb = color;
                        a.text_style |= annotation.TEXT_OUTLINE;
                        self.commit_edit_snapshot();
                        self.dirty_canvas = true;
                    }
                    self.cfg.text_outline_color = color;
                    self.text_style = self.current_prop_state().text_style | annotation.TEXT_OUTLINE;
                    if (self.cfg.remember_tools) self.cfg.text_style = self.text_style;
                    self.dirty_toolbar = true;
                    return;
                }
                if (self.tb_layout.hit_color(event.x, event.y)) |slot| {
                    var rgb = self.cfg.palette[slot];
                    if (self.platform.choose_color) |choose| {
                        if (choose(self.platform.context, &rgb) and self.phase == .editing) {
                            self.cfg.palette[slot] = rgb;
                            self.apply_color_swatch(slot);
                        }
                    }
                    return;
                }
            }
            self.unwind_or_cancel(true);
            return;
        }
        if (event.button == .middle) {
            if (self.phase == .editing and !self.selection.is_empty()) {
                self.finish_pin();
            }
            return;
        }
        if (event.button != .left) return;

        switch (self.phase) {
            .choosing => {
                self.drag_anchor = self.cursor;
                self.phase = .dragging_select;
            },
            .editing => {
                if (self.sampling_color) {
                    self.sample_color_into_swatch();
                    return;
                }
                const btn = self.tb_layout.hit_button(event.x, event.y);
                if (btn != .none) {
                    self.pressed = btn;
                    self.hover = self.tb_layout.hover_at(event.x, event.y);
                    self.dirty_toolbar = true;
                    return;
                }
                if (self.tb_layout.slider.contains(event.x, event.y)) {
                    if (self.active_tool == .lens and self.picked_anno == null) return;
                    if (self.picked_anno) |idx| if (!self.capture_edit_snapshot(idx)) return;
                    self.sliding = true;
                    self.move_slider(event.x);
                    return;
                }
                if (self.tb_layout.hit_size(event.x, event.y)) |sz| {
                    self.apply_size_preset(sz);
                    return;
                }
                const prop_act = self.tb_layout.hit_prop_action(event.x, event.y);
                if (prop_act != .none) {
                    self.trigger_prop_action(prop_act);
                    return;
                }
                if (self.tb_layout.hit_color(event.x, event.y)) |col| {
                    self.apply_color_swatch(col);
                    return;
                }

                if (self.over_bar(self.cursor)) {
                    const bar = self.tb_layout.bar_rect;
                    self.drag_anchor = self.cursor;
                    self.bar_grab = .{ .offset = .{ .x = event.x - bar.left, .y = event.y - bar.top }, .before = self.bar_position };
                    self.dirty_toolbar = true;
                    return;
                }
                self.recent_brush = null;
                self.resize_anno = .none;
                const hit = self.canvas_target(self.cursor);
                switch (hit) {
                    .badge => return self.open_size_editor(),
                    .typing => {
                        self.place_text_cursor(event.modifiers & types.MOD_SHIFT != 0);
                        self.text_cursor.dragging = true;
                        return;
                    },
                    .rotate => {
                        self.rotation_before_drag = self.rotation;
                        self.phase = .rotating;
                        self.drag_anchor = self.cursor;
                        self.dirty_layers = true;
                        return;
                    },
                    .box, .endpoint => {
                        if (!self.capture_edit_snapshot(self.picked_anno orelse return)) return;
                        if (hit == .box) {
                            self.resize_anno = hit.box;
                            self.drag_anchor = self.cursor;
                            self.phase = .moving_anno;
                        } else {
                            self.grab_part = hit.endpoint;
                            self.phase = .grabbing_endpoint;
                        }
                        return;
                    },
                    .item => |idx| {
                        self.typing_text = false;
                        self.picked_anno = idx;
                        const picked = &self.annotations.items.items[idx];
                        self.groups.remember(picked.tool, picked.line_style, picked.uniform_arrow);
                        for (self.cfg.palette, 0..) |rgb, i| {
                            if (rgb == picked.color_rgb) {
                                self.color_index = @intCast(i);
                                break;
                            }
                        }
                        self.drag_anchor = self.cursor;
                        if (self.capture_edit_snapshot(idx)) self.phase = .moving_anno;
                        self.dirty_canvas = true;
                        self.dirty_toolbar = true;
                        self.dirty_layers = true;
                        return;
                    },
                    .draw => {
                        self.dirty_layers = true;
                        self.dirty_toolbar = true;
                        self.picked_anno = null;
                        self.start_live_annotation();
                        return;
                    },
                    .blank, .move, .resize => {},
                }
                if (self.picked_anno != null) {
                    self.picked_anno = null;
                    self.dirty_canvas = true;
                    self.dirty_toolbar = true;
                    self.dirty_layers = true;
                }
                if (hit == .blank) return;
                self.drag_anchor = self.cursor;
                self.selection_before_drag = self.selection;
                if (hit == .resize) {
                    self.active_handle = hit.resize;
                    self.phase = .resizing_select;
                } else {
                    self.phase = .moving_select;
                }
            },
            else => {},
        }
    }

    // Handle pointer button release.
    fn handle_pointer_up(self: *OverlaySession, event: *const types.PointerEvent) void {
        if (event.button != .left) return;
        if (self.pressed != .none) {
            const pressed = self.pressed;
            self.pressed = .none;
            self.set_hover(.{}, false);
            self.dirty_toolbar = true;
            if (self.tb_layout.hit_button(event.x, event.y) == pressed) self.trigger_toolbar_button(pressed);
            return;
        }

        // The final move may have been coalesced by the native message queue.
        if (self.phase != .editing and self.phase != .choosing and (event.x != self.original_cursor.x or event.y != self.original_cursor.y)) self.handle_pointer_move(event);
        switch (self.phase) {
            .dragging_select => {
                const moved = @abs(self.cursor.x - self.drag_anchor.x) > 3 or @abs(self.cursor.y - self.drag_anchor.y) > 3;
                if (!moved) self.selection = self.snap_at(self.drag_anchor);
                if (!selectable(self.selection)) {
                    self.phase = .choosing;
                    self.selection = .{};
                    self.snap_count = 0;
                    self.snap_manual = false;
                    if (self.platform.snap_query_async) |query| {
                        query(self.platform.context, self.active_display, self.cursor, snap_trampoline, self);
                    }
                } else if (self.pending_action != .none) {
                    switch (self.pending_action) {
                        .save => _ = self.finish_quick_save(),
                        .copy => self.finish_copy(),
                        .gif => self.finish_record(true),
                        .record => self.finish_record(self.cfg.rec_format == .gif),
                        .long => self.finish_long_capture(),
                        .none => unreachable,
                    }
                    return;
                } else {
                    self.phase = .editing;
                    self.emit(.selection, 0);
                    self.dirty_toolbar = true;
                    self.dirty_badge = true;
                    if (self.ocr_after_select) {
                        self.ocr_after_select = false;
                        self.finish_ocr(self.ocr_copy_directly);
                    }
                }
                self.dirty_layers = true;
            },
            .moving_select, .resizing_select, .rotating => {
                self.phase = .editing;
                self.emit(.selection, 0);
                self.dirty_layers = true;
                self.dirty_badge = true;
            },
            .drawing_anno => {
                if (self.live_anno) |anno| {
                    self.live_anno = null;
                    self.annotations.push(self.allocator, anno) catch {
                        var owned = anno;
                        owned.deinit(self.allocator);
                        self.phase = .editing;
                        self.dirty_canvas = true;
                        return;
                    };
                    const idx = self.annotations.items.items.len - 1;
                    if (anno.tool == .pen or anno.tool == .marker) self.recent_brush = idx else self.picked_anno = idx;
                    self.dirty_layers = true;
                    self.dirty_canvas = true;
                    self.dirty_toolbar = true;
                }
                self.phase = .editing;
            },
            .moving_anno, .grabbing_endpoint => {
                self.phase = .editing;
                self.dirty_toolbar = true;
                const before = self.edit_snapshot orelse return;
                const idx = self.picked_anno orelse return self.clear_edit_snapshot();
                if (idx >= self.annotations.items.items.len) return self.clear_edit_snapshot();
                const a = &self.annotations.items.items[idx];
                if (std.meta.eql(before.start, a.start) and std.meta.eql(before.end, a.end) and std.meta.eql(before.lens_at, a.lens_at)) {
                    self.clear_edit_snapshot();
                    if (self.active_tool == .text and a.tool == .text) self.begin_typing(idx);
                } else self.commit_edit_snapshot();
            },
            else => {},
        }
    }

    fn contains_cursor(self: *const OverlaySession) bool {
        const p = self.rotation.map(self.selection, self.cursor, true);
        return self.selection.contains(p.x, p.y);
    }

    // Copy selection on double-click when configured.
    fn handle_double_click(self: *OverlaySession) void {
        if (self.phase != .editing or !self.cfg.auto_copy_on_double_click or self.is_editing_text()) return;
        if (self.over_bar(self.cursor) or !self.contains_cursor()) return;
        switch (self.canvas_target(self.cursor)) {
            .box, .endpoint, .resize => return,
            .item => |idx| {
                if (self.annotations.items.items[idx].tool == .text) self.begin_typing(idx);
            },
            else => self.confirm_image(),
        }
    }

    // Step through nested snapped UI elements or fine-tune annotation size / lens zoom on scroll.
    fn handle_wheel(self: *OverlaySession, event: *const types.PointerEvent) void {
        if (self.phase == .choosing and self.snap_count > 1) {
            self.snap_manual = true;
            if (event.wheel_delta_y > 0.0) {
                self.snap_index = @min(self.snap_index + 1, self.snap_count - 1);
            } else if (event.wheel_delta_y < 0.0 and self.snap_index > 0) {
                self.snap_index -= 1;
            }
            self.selection = self.snap_rects[self.snap_index];
            self.dirty_layers = true;
            self.dirty_badge = true;
        } else if (self.phase == .editing) {
            const step: i32 = if (event.wheel_delta_y > 0.0) 1 else if (event.wheel_delta_y < 0.0) -1 else 0;
            if (step == 0) return;

            const state = self.current_prop_state();
            if (state.tool == .none or state.tool == .spot) return;
            if (self.picked_anno) |idx| if (!self.capture_edit_snapshot(idx)) return;
            self.set_size(state.size_value() + step * (if (state.tool == .lens) @as(i32, 100) else 1));
            if (self.tooltip_visible and self.hover.item == .slider) self.dirty_tooltip = true;
            self.commit_edit_snapshot();
            self.dirty_toolbar = true;
        }
    }

    fn set_size(self: *OverlaySession, value: i32) void {
        const state = self.current_prop_state();
        const limits = state.size_range();
        const size = std.math.clamp(value, limits[0], limits[1]);
        if (state.tool == .lens) self.lens_zoom_milli = size else self.custom_sizes[@backingInt(state.tool)] = size;
        if (self.picked_anno) |i| {
            const a = &self.annotations.items.items[i];
            if (a.tool == .lens) a.lens_zoom_milli = size else a.custom_size = size;
            self.measure_text(a);
            self.dirty_canvas = true;
        }
        self.dirty_toolbar = true;
    }

    fn move_slider(self: *OverlaySession, x: i32) void {
        const state = self.current_prop_state();
        const range = state.size_range();
        const track = toolbar.slider_track(self.tb_layout.slider, state.tool == .lens);
        const distance = @max(1, track[1] - track[0]);
        const offset = std.math.clamp(x - track[0], 0, distance);
        self.set_size(range[0] + @as(i32, @intCast(@divTrunc(@as(i64, offset) * (range[1] - range[0]) + @divTrunc(distance, 2), distance))));
    }

    fn end_slider(self: *OverlaySession) void {
        self.sliding = false;
        self.commit_edit_snapshot();
        self.dirty_toolbar = true;
    }

    fn step_popup(self: *OverlaySession, next: bool) void {
        const p = &self.popup;
        const i = p.hover orelse p.selected;
        p.hover = if (next) (i + 1) % p.count else (i + p.count - 1) % p.count;
    }

    // Keep the active icon, selected annotation and persistent defaults in sync.
    fn remember(self: *OverlaySession, tool: ToolKind) void {
        self.groups.remember(tool, self.line_style, self.cfg.uniform_arrow);
        if (self.cfg.remember_tools) {
            self.cfg.shape_tool = @backingInt(self.groups.shape);
            self.cfg.brush_tool = @backingInt(self.groups.brush);
            self.cfg.stroke_choice = self.groups.stroke;
        }
    }

    fn choose_variant(self: *OverlaySession, index: u8) void {
        const state = self.current_prop_state();
        const opacity = self.popup.opacity;
        const tool = if (opacity) state.tool else state.variant_tool(index);
        if (opacity) self.marker_alpha = @intCast(@divTrunc((@as(u16, index) + 1) * 255 + 5, 10));
        if (tool == .line or tool == .arrow) {
            self.line_style = @fromBackingInt(@intCast(index % 3));
            if (tool == .arrow) self.cfg.uniform_arrow = index >= 6;
        }
        const target = self.picked_anno orelse self.recent_brush;
        if (target) |idx| {
            if (idx < self.annotations.items.items.len) {
                const a = &self.annotations.items.items[idx];
                if ((self.picked_anno != null or ((a.tool == .pen or a.tool == .marker) and (tool == .pen or tool == .marker))) and
                    (a.tool != tool or opacity or (state.variant() != index and state.variant_count() == 9)))
                {
                    const before = a.clone(self.allocator) catch return;
                    a.tool = tool;
                    a.line_style = self.line_style;
                    a.uniform_arrow = self.cfg.uniform_arrow;
                    a.alpha = if (tool == .marker) self.marker_alpha else 255;
                    self.annotations.record_edit(self.allocator, idx, before) catch {};
                    self.dirty_canvas = true;
                }
            }
        }
        self.active_tool = tool;
        self.emit(.tool, @backingInt(tool));
        self.remember(tool);
        self.dirty_toolbar = true;
        self.dirty_layers = true;
    }

    // Apply size preset to picked annotation (with undo) or default tool state.
    fn apply_size_preset(self: *OverlaySession, sz: u8) void {
        self.custom_sizes[@backingInt(self.current_prop_state().tool)] = 0;
        self.size_index = sz;
        if (self.picked_anno) |idx| {
            if (idx < self.annotations.items.items.len) {
                const before = self.annotations.items.items[idx].clone(self.allocator) catch return;
                self.annotations.items.items[idx].size_index = sz;
                self.annotations.items.items[idx].custom_size = 0;
                self.measure_text(&self.annotations.items.items[idx]);
                self.annotations.record_edit(self.allocator, idx, before) catch {};
                self.dirty_canvas = true;
            }
        }
        self.dirty_toolbar = true;
    }

    // Apply palette swatch color to picked annotation (with undo) or default tool state.
    fn apply_color_swatch(self: *OverlaySession, col_idx: u8) void {
        self.color_index = col_idx;
        if (self.picked_anno) |idx| {
            if (idx < self.annotations.items.items.len) {
                const before = self.annotations.items.items[idx].clone(self.allocator) catch return;
                self.annotations.items.items[idx].color_rgb = self.cfg.palette[col_idx];
                self.annotations.record_edit(self.allocator, idx, before) catch {};
                self.dirty_canvas = true;
            }
        }
        self.dirty_toolbar = true;
    }

    // The wide selector edits the current object and also sets the next tool.
    fn trigger_prop_action(self: *OverlaySession, act: toolbar.PropActionId) void {
        const state = self.current_prop_state();
        self.emit(.property, @backingInt(act));
        self.dirty_toolbar = true;
        switch (act) {
            .variants, .opacity => {
                const display = &self.displays.displays[@intCast(self.active_display)];
                self.popup = self.tb_layout.popup(.{ .right = display.pixel_width, .bottom = display.pixel_height }, self.selection, state, act == .opacity);
                self.dirty_popup = true;
                return;
            },
            .bring_front, .send_back => {
                if (self.picked_anno) |idx| {
                    if (act == .bring_front and !state.can_front or act == .send_back and !state.can_back) return;
                    self.picked_anno = self.annotations.reorder(self.allocator, idx, act == .bring_front) catch return;
                    self.dirty_canvas = true;
                }
                return;
            },
            .color_sampler => {
                self.sampling_color = !self.sampling_color;
                self.dirty_magnifier = true;
                return;
            },
            .text_bold, .text_italic, .text_shadow, .text_outline => {
                const flag: u8 = switch (act) {
                    .text_bold => annotation.TEXT_BOLD,
                    .text_italic => annotation.TEXT_ITALIC,
                    .text_outline => annotation.TEXT_OUTLINE,
                    else => annotation.TEXT_SHADOW,
                };
                self.text_style = state.text_style ^ flag;
                if (self.cfg.remember_tools) self.cfg.text_style = self.text_style;
            },
            .outline, .solid, .bordered => {
                if (act == .bordered) {
                    var color = if (state.fill_style == .bordered) self.stroke_color else self.cfg.palette[self.color_index];
                    if (self.platform.choose_color) |choose| {
                        if (!choose(self.platform.context, &color) or self.phase != .editing) return;
                    }
                    self.stroke_color = color;
                }
                self.fill_style = switch (act) {
                    .outline => .outline,
                    .solid => .solid,
                    else => .bordered,
                };
            },
            .random_mosaic => self.random_mosaic = !state.random_mosaic,
            .none => return,
        }
        if (self.picked_anno) |idx| {
            const a = &self.annotations.items.items[idx];
            const before = a.clone(self.allocator) catch return;
            switch (act) {
                .outline, .solid, .bordered => {
                    a.fill_style = self.fill_style;
                    a.stroke_color_rgb = self.stroke_color;
                },
                .text_bold, .text_italic, .text_shadow, .text_outline => {
                    a.text_style = self.text_style;
                    self.measure_text(a);
                },
                .random_mosaic => {
                    self.mosaic_seed_counter +%= 1;
                    a.mosaic_seed = if (self.random_mosaic) @max(self.mosaic_seed_counter, 1) else 0;
                },
                else => unreachable,
            }
            self.annotations.record_edit(self.allocator, idx, before) catch {};
            self.dirty_canvas = true;
        }
    }

    // Sample pixel color from frozen screenshot directly into active palette slot.
    fn sample_color_into_swatch(self: *OverlaySession) void {
        self.sampling_color = false;
        const disp = self.ensure_cpu_pixels() orelse return;
        const cx = @max(0, @min(self.cursor.x, disp.pixel_width - 1));
        const cy = @max(0, @min(self.cursor.y, disp.pixel_height - 1));
        const px = disp.pixels_bgra.?[@as(usize, @intCast(cy)) * @as(usize, @intCast(disp.stride_pixels)) + @as(usize, @intCast(cx))];
        self.cfg.palette[self.color_index] = px & 0x00FFFFFF;
        if (self.picked_anno) |idx| {
            if (idx < self.annotations.items.items.len) {
                const before = self.annotations.items.items[idx].clone(self.allocator) catch return;
                self.annotations.items.items[idx].color_rgb = px & 0x00FFFFFF;
                self.annotations.record_edit(self.allocator, idx, before) catch {};
                self.dirty_canvas = true;
            }
        }
        self.dirty_toolbar = true;
        self.dirty_layers = true;
    }

    fn place_text_cursor(self: *OverlaySession, extend: bool) void {
        const a = &self.annotations.items.items[self.picked_anno.?];
        const scale = self.displays.displays[@intCast(self.active_display)].scale_factor;
        self.text_cursor.move(TextCursor.hit(a, self.platform, scale, self.cursor.x), extend);
        self.dirty_canvas = true;
    }

    // Measure at the active insertion point, including after restyling.
    pub fn text_caret(self: *const OverlaySession, display: i32) ?Rect {
        if (display != self.active_display or self.phase != .editing or self.size_editor != null or
            self.bar_grab != null or self.popup.count != 0 or self.sampling_color or !self.is_editing_text()) return null;
        return self.caret_rect(self.picked_anno.?);
    }

    fn caret_rect(self: *const OverlaySession, idx: usize) Rect {
        const a = &self.annotations.items.items[idx];
        const scale = self.displays.displays[@intCast(self.active_display)].scale_factor;
        const x = a.text_x(self.platform, scale, self.text_cursor.offset);
        return .{ .left = x, .top = a.start.y, .right = x + 2, .bottom = a.bounds(scale).bottom };
    }

    fn begin_typing(self: *OverlaySession, idx: usize) void {
        self.picked_anno = idx;
        self.typing_text = true;
        self.active_tool = .text;
        self.text_cursor = .{};
        self.place_text_cursor(false);
        self.dirty_toolbar = true;
        self.dirty_layers = true;
    }

    // Begin drawing a new annotation of the active tool type.
    fn start_live_annotation(self: *OverlaySession) void {
        self.clear_live_anno();
        var seed: u32 = 0;
        if (self.active_tool == .mosaic and self.random_mosaic) {
            self.mosaic_seed_counter +%= 1;
            if (self.mosaic_seed_counter == 0) self.mosaic_seed_counter = 1;
            seed = self.mosaic_seed_counter;
        }

        var anno = annotation.Annotation{
            .tool = self.active_tool,
            .color_rgb = self.cfg.palette[self.color_index],
            .stroke_color_rgb = if (self.active_tool == .text) self.cfg.text_outline_color else self.stroke_color,
            .custom_size = self.custom_sizes[@backingInt(self.active_tool)],
            .size_index = self.size_index,
            .alpha = if (self.active_tool == .marker) self.marker_alpha else 255,
            .fill_style = self.fill_style,
            .line_style = self.line_style,
            .uniform_arrow = self.cfg.uniform_arrow,
            .text_style = self.text_style,
            .lens_zoom_milli = self.lens_zoom_milli,
            .mosaic_seed = seed,
            .start = self.cursor,
            .end = self.cursor,
        };

        if (self.active_tool == .number) {
            anno.number_value = self.annotations.next_number;
            self.annotations.next_number += 1;
            self.annotations.push(self.allocator, anno) catch return;
            self.dirty_canvas = true;
            self.dirty_toolbar = true;
            return;
        }

        if (self.active_tool == .text) {
            // Anchor the line at the center of the I-beam.
            const scale = self.displays.displays[@intCast(self.active_display)].scale_factor;
            const half: i32 = @intFromFloat(@round(anno.effective_stroke_px(scale) * 0.625));
            anno.start.y -= half;
            anno.end = anno.start;
            self.annotations.push(self.allocator, anno) catch return;
            self.begin_typing(self.annotations.items.items.len - 1);
            self.text_cursor.undo_len = self.annotations.undo_ops.items.len;
            return;
        }

        if (self.active_tool == .pen or self.active_tool == .marker) {
            anno.append_point(self.allocator, self.cursor);
        }

        self.live_anno = anno;
        self.phase = .drawing_anno;
        self.dirty_canvas = true;
    }

    // Execute an action triggered by clicking a toolbar button.
    pub fn trigger_toolbar_button(self: *OverlaySession, btn: toolbar.ToolbarButtonId) void {
        if (self.phase != .editing or self.sliding) return;
        self.set_hover(.{}, false);
        self.recent_brush = null;
        if (toolbar.button_to_tool(btn)) |tool| {
            self.remember(tool);
            if (self.picked_anno != null) self.dirty_canvas = true;
            self.active_tool = if (self.active_tool == tool) .none else tool;
            self.emit(.tool, @backingInt(self.active_tool));
            self.picked_anno = null;
            self.typing_text = false;
            self.dirty_toolbar = true;
            self.dirty_layers = true;
            return;
        }
        switch (btn) {
            .action_undo => {
                if (self.annotations.undo(self.allocator)) {
                    self.picked_anno = null;
                    self.typing_text = false;
                    self.dirty_canvas = true;
                    self.dirty_toolbar = true;
                    self.dirty_layers = true;
                }
            },
            .action_redo => {
                if (self.annotations.redo(self.allocator)) {
                    self.picked_anno = null;
                    self.typing_text = false;
                    self.dirty_canvas = true;
                    self.dirty_toolbar = true;
                    self.dirty_layers = true;
                }
            },
            .action_pin => self.finish_pin(),
            .action_save => self.finish_save(),
            .action_ocr => self.finish_ocr(false),
            .action_ocr_copy => self.finish_ocr(true),
            .action_rec => self.finish_record(self.cfg.rec_format == .gif),
            .action_long => self.finish_long_capture(),
            .action_close => self.cancel(),
            .action_ok => self.confirm_image(),
            else => {},
        }
    }

    // Nudge either the picked annotation or the selection box by (dx, dy) pixels.
    fn nudge_active(self: *OverlaySession, dx: i32, dy: i32) void {
        if (self.picked_anno) |idx| {
            if (idx < self.annotations.items.items.len) {
                const before = self.annotations.items.items[idx].clone(self.allocator) catch return;
                self.annotations.items.items[idx].translate(dx, dy);
                self.annotations.record_edit(self.allocator, idx, before) catch {};
                self.dirty_canvas = true;
                return;
            }
        }
        if (self.pin_edit) return;
        const disp = &self.displays.displays[@intCast(self.active_display)];
        const w = self.selection.width();
        const h = self.selection.height();
        const nx = @max(0, @min(self.selection.left + dx, disp.pixel_width - w));
        const ny = @max(0, @min(self.selection.top + dy, disp.pixel_height - h));
        self.selection = .{ .left = nx, .top = ny, .right = nx + w, .bottom = ny + h };
        self.dirty_layers = true;
    }

    fn resize_box(initial: Rect, handle: ResizeHandle, dx: i32, dy: i32) Rect {
        var r = initial;
        switch (handle) {
            .top_left => {
                r.left += dx;
                r.top += dy;
            },
            .top => r.top += dy,
            .top_right => {
                r.right += dx;
                r.top += dy;
            },
            .right => r.right += dx,
            .bottom_right => {
                r.right += dx;
                r.bottom += dy;
            },
            .bottom => r.bottom += dy,
            .bottom_left => {
                r.left += dx;
                r.bottom += dy;
            },
            .left => r.left += dx,
            .none => {},
        }
        if (r.left > r.right) std.mem.swap(i32, &r.left, &r.right);
        if (r.top > r.bottom) std.mem.swap(i32, &r.top, &r.bottom);
        return r;
    }

    fn hit_handle(r: Rect, x: i32, y: i32, hit: u32) ResizeHandle {
        const mx = @divTrunc(r.left + r.right, 2);
        const my = @divTrunc(r.top + r.bottom, 2);

        const near_l = @abs(x - r.left) <= hit;
        const near_r = @abs(x - r.right) <= hit;
        const near_t = @abs(y - r.top) <= hit;
        const near_b = @abs(y - r.bottom) <= hit;
        const near_mx = @abs(x - mx) <= hit;
        const near_my = @abs(y - my) <= hit;

        if (near_l and near_t) return .top_left;
        if (near_r and near_t) return .top_right;
        if (near_l and near_b) return .bottom_left;
        if (near_r and near_b) return .bottom_right;
        if (near_mx and near_t) return .top;
        if (near_mx and near_b) return .bottom;
        if (near_l and near_my) return .left;
        if (near_r and near_my) return .right;
        return .none;
    }

    // Ensure CPU-readable background pixels are available on the active display.
    fn ensure_cpu_pixels(self: *OverlaySession) ?*types.Display {
        const disp = &self.displays.displays[@intCast(self.active_display)];
        if (disp.pixels_bgra == null) {
            if (self.platform.capture_map_cpu) |map_fn| {
                _ = map_fn(self.platform.context, self.active_display, disp);
            }
        }
        if (disp.pixel_width <= 0 or disp.pixel_height <= 0 or disp.stride_pixels < disp.pixel_width) return null;
        return if (disp.pixels_bgra != null) disp else null;
    }

    // Compose the selected region plus all annotations into a newly allocated BGRA image.
    const Image = struct { pixels: []u32, width: i32, height: i32 };

    pub fn build_output_image(self: *OverlaySession) ?Image {
        if (self.pin_edit) {
            if (self.displays.pin_pixels) |pixels| return self.compose_pin(pixels);
        }
        return self.compose(false);
    }

    // Render scaled pins once at source resolution. Never resample the
    // preview into the saved image or change the editor's undo snapshots.
    fn compose_pin(self: *OverlaySession, pixels: [*]const u32) ?Image {
        const size = self.displays.pin_size;
        const w = size.width;
        const h = size.height;
        const sel = self.selection;
        const sx = @as(f32, @floatFromInt(w)) / @as(f32, @floatFromInt(sel.width()));
        const sy = @as(f32, @floatFromInt(h)) / @as(f32, @floatFromInt(sel.height()));
        const scale = self.displays.displays[0].scale_factor * (if (w >= h) sx else sy);
        var scaled = annotation.AnnotationList{};
        defer scaled.deinit(self.allocator);
        scaled.items.ensureTotalCapacity(self.allocator, self.annotations.items.items.len) catch return null;
        for (self.annotations.items.items) |*a| {
            var copy = a.clone(self.allocator) catch return null;
            copy.translate(-sel.left, -sel.top);
            copy.start = scale_point(copy.start, sx, sy);
            copy.end = scale_point(copy.end, sx, sy);
            if (a.lens_at) |pt| copy.lens_at = scale_point(.{ .x = pt.x - sel.left, .y = pt.y - sel.top }, sx, sy);
            for (copy.stroke_points.items, 0..) |*v, i| v.* *= if (i % 2 == 0) sx else sy;
            copy.measure_text(self.platform, scale);
            scaled.items.appendAssumeCapacity(copy);
        }
        const out = self.allocator.dupe(u32, pixels[0 .. @as(usize, @intCast(w)) * @as(usize, @intCast(h))]) catch return null;
        var dst = draw.Surface{ .pixels = out.ptr, .stride = w, .clip = .{ .right = w, .bottom = h } };
        var bg = dst;
        bg.pixels = @constCast(pixels);
        scaled.render_all(null, &dst, &bg, scale, self.platform);
        return .{ .pixels = out, .width = w, .height = h };
    }

    fn scale_point(p: Point, sx: f32, sy: f32) Point {
        return .{
            .x = @intFromFloat(@round(@as(f32, @floatFromInt(p.x)) * sx)),
            .y = @intFromFloat(@round(@as(f32, @floatFromInt(p.y)) * sy)),
        };
    }

    pub fn compose(self: *OverlaySession, transparent: bool) ?Image {
        const disp = self.ensure_cpu_pixels() orelse return null;
        const sel = self.rotation.bounds(self.selection, .{ .left = 0, .top = 0, .right = disp.pixel_width, .bottom = disp.pixel_height });
        const w = sel.width();
        const h = sel.height();
        if (w <= 0 or h <= 0) return null;

        const out = self.allocator.alloc(u32, @as(usize, @intCast(w)) * @as(usize, @intCast(h))) catch return null;
        const src_pixels = disp.pixels_bgra.?;
        const src_stride: usize = @intCast(disp.stride_pixels);
        const w_u: usize = @intCast(w);

        var y: i32 = 0;
        if (transparent) {
            @memset(out, 0);
        } else while (y < h) : (y += 1) {
            const sy: usize = @intCast(sel.top + y);
            const sx: usize = @intCast(sel.left);
            const dst_row = out[@as(usize, @intCast(y)) * w_u ..][0..w_u];
            const src_row = src_pixels[sy * src_stride + sx ..][0..w_u];
            @memcpy(dst_row, src_row);
        }

        var dst_surf = draw.Surface{
            .pixels = out.ptr,
            .stride = w,
            .origin_x = sel.left,
            .origin_y = sel.top,
            .clip = sel,
        };
        const bg_surf = draw.Surface{
            .pixels = @constCast(src_pixels),
            .stride = disp.stride_pixels,
            .clip = .{ .left = 0, .top = 0, .right = disp.pixel_width, .bottom = disp.pixel_height },
        };

        if (transparent) dst_surf.background = &bg_surf;
        self.annotations.render_all(null, &dst_surf, &bg_surf, disp.scale_factor, self.platform);
        if (self.rotation.radians != 0) {
            defer self.allocator.free(out);
            const ow = self.selection.width();
            const oh = self.selection.height();
            const cropped = self.allocator.alloc(u32, @intCast(ow * oh)) catch return null;
            self.rotation.crop(self.selection, sel, out, cropped);
            return .{ .pixels = cropped, .width = ow, .height = oh };
        }
        return .{ .pixels = out, .width = w, .height = h };
    }

    const Destination = enum(i32) { automatic, dialog, clipboard };

    fn confirm_image(self: *OverlaySession) void {
        if (self.pin_edit) self.finish_pin() else self.finish_copy();
    }

    fn finish_copy(self: *OverlaySession) void {
        if (self.sink) |notify| {
            const idx = self.active_display;
            const rect = self.selection;
            const ctx = self.sink_ctx;
            const disp = &self.displays.displays[@intCast(idx)];
            const img = self.build_output_image() orelse return;
            defer self.allocator.free(img.pixels);
            const png = if (self.cfg.hdr_output and disp.hdr_rgba16f != null) self.encode_hdr(disp) catch return else null;
            defer if (png) |data| self.allocator.free(data);
            self.emit(.output, @backingInt(toolbar.ToolbarButtonId.action_ok));
            self.sink = null;
            self.sink_ctx = null;
            self.cancel();
            notify(ctx, idx, rect, img.pixels.ptr, if (png) |data| data.ptr else null, if (png) |data| data.len else 0);
            return;
        }
        _ = self.output(.clipboard);
    }

    pub fn finish_quick_save(self: *OverlaySession) bool {
        return self.output(.automatic);
    }

    pub fn finish_save(self: *OverlaySession) void {
        _ = self.output(.dialog);
    }

    fn encode_hdr(self: *OverlaySession, disp: *const types.Display) ![]u8 {
        const layer = if (self.annotations.items.items.len == 0) null else self.compose(true) orelse return error.NoLayer;
        defer if (layer) |img| self.allocator.free(img.pixels);
        return hdr_png.encode(self.allocator, disp, self.selection, self.rotation, if (layer) |img| img.pixels else null);
    }

    fn end_output(self: *OverlaySession, dest: Destination) void {
        const id: toolbar.ToolbarButtonId = if (dest == .clipboard) .action_ok else .action_save;
        self.emit(.output, @backingInt(id));
        self.cancel();
    }

    // A modal save panel can process a display change. Never close another
    // session or discard the current annotations on cancel or write failure.
    fn output(self: *OverlaySession, dest: Destination) bool {
        const keep = dest == .dialog and self.platform.save_before_close;
        const session = self.stream.session;
        const ok = self.write_output(dest, keep);
        if (ok and keep and self.is_active() and session == self.stream.session) self.end_output(dest);
        return ok;
    }

    // Freeze both representations before releasing the platform's frame. Keep
    // the 8-bit path for SDR-only clipboard readers, even in HDR mode.
    fn write_output(self: *OverlaySession, dest: Destination, keep: bool) bool {
        const ctx = self.platform.context;
        const also_save = self.cfg.also_save_on_copy;
        const format = self.cfg.default_format;
        const hdr = if (!self.pin_edit and self.cfg.hdr_output) self.platform.hdr_output else null;
        const disp = &self.displays.displays[@intCast(self.active_display)];
        if (hdr != null and disp.is_hdr and disp.hdr_rgba16f == null) {
            _ = self.ensure_cpu_pixels() orelse return false;
        }
        if (hdr != null and disp.hdr_rgba16f != null) {
            const send = hdr.?;
            const png = self.encode_hdr(disp) catch {
                _ = send(ctx, null, 0, 4, null, 0, 0);
                return false;
            };
            defer self.allocator.free(png);
            const sdr = if (dest == .clipboard) self.build_output_image() orelse return false else null;
            defer if (sdr) |img| self.allocator.free(img.pixels);
            const w = self.selection.width();
            const h = self.selection.height();
            if (!keep) self.end_output(dest);
            if (!send(ctx, png.ptr, png.len, @backingInt(dest), if (sdr) |img| img.pixels.ptr else null, w, h)) return false;
            if (dest != .clipboard or !also_save) return true;
            return send(ctx, png.ptr, png.len, @backingInt(Destination.automatic), null, w, h);
        }
        const img = self.build_output_image() orelse return false;
        defer self.allocator.free(img.pixels);
        if (!keep) self.end_output(dest);
        if (hdr) |send| _ = send(ctx, null, 0, 3, null, 0, 0);
        switch (dest) {
            .clipboard => {
                const copy = self.platform.clipboard_write_image orelse return false;
                if (!copy(ctx, img.pixels.ptr, img.width, img.height, img.width)) return false;
                if (!also_save) return true;
            },
            .dialog => {
                const save = self.platform.image_save_dialog orelse return false;
                return save(ctx, "", img.pixels.ptr, img.width, img.height, img.width);
            },
            .automatic => {},
        }
        const save = self.platform.image_save_file orelse return false;
        return save(ctx, "", format, img.pixels.ptr, img.width, img.height, img.width);
    }

    // Hide overlay and create a floating pin window at the exact selection frame.
    fn finish_pin(self: *OverlaySession) void {
        self.emit(.output, @backingInt(toolbar.ToolbarButtonId.action_pin));
        const sel = self.selection;
        const disp_idx = self.active_display;
        const img = self.build_output_image() orelse return;
        defer self.allocator.free(img.pixels);
        if (self.pin_edit) {
            const replace = self.platform.pin_create orelse return;
            if (replace(self.platform.context, disp_idx, sel, img.pixels.ptr, img.width, img.height, img.width)) self.cancel();
            return;
        }
        const save = self.cfg.also_save_on_copy;
        const hdr = if (save and self.cfg.hdr_output) self.platform.hdr_output else null;
        const disp = &self.displays.displays[@intCast(disp_idx)];
        const png = if (hdr != null and disp.hdr_rgba16f != null) self.encode_hdr(disp) catch {
            _ = hdr.?(self.platform.context, null, 0, 4, null, 0, 0);
            return;
        } else null;
        defer if (png) |bytes| self.allocator.free(bytes);
        self.cancel();
        const create = self.platform.pin_create orelse return;
        const ctx = self.platform.context;
        if (!create(ctx, disp_idx, sel, img.pixels.ptr, img.width, img.height, img.width) or !save) return;
        if (png) |bytes| {
            _ = hdr.?(ctx, bytes.ptr, bytes.len, 0, null, img.width, img.height);
        } else {
            if (hdr) |send| _ = send(ctx, null, 0, 3, null, 0, 0);
            if (self.platform.image_save_file) |write| {
                _ = write(ctx, "", self.cfg.default_format, img.pixels.ptr, img.width, img.height, img.width);
            }
        }
    }

    // Hide overlay and begin interactive screen recording (MP4 or GIF) on the selection.
    pub fn finish_record(self: *OverlaySession, as_gif: bool) void {
        if (self.pin_edit) return;
        self.emit(.output, @backingInt(toolbar.ToolbarButtonId.action_rec));
        const disp = &self.displays.displays[@intCast(self.active_display)];
        const sel = self.rotation.bounds(self.selection, .{ .right = disp.pixel_width, .bottom = disp.pixel_height });
        const disp_idx = self.active_display;
        self.cancel();
        if (sel.width() >= 16 and sel.height() >= 16) {
            if (self.platform.record_start) |rec_fn| {
                rec_fn(self.platform.context, disp_idx, sel, as_gif);
            }
        }
    }

    // Hide overlay and begin interactive scrolling long-screenshot capture on the selection.
    pub fn finish_long_capture(self: *OverlaySession) void {
        if (self.pin_edit) return;
        self.emit(.output, @backingInt(toolbar.ToolbarButtonId.action_long));
        const disp = &self.displays.displays[@intCast(self.active_display)];
        const sel = self.rotation.bounds(self.selection, .{ .right = disp.pixel_width, .bottom = disp.pixel_height });
        const disp_idx = self.active_display;
        self.cancel();
        if (sel.width() >= 16 and sel.height() >= 16) {
            if (self.platform.long_capture_start) |start_fn| {
                start_fn(self.platform.context, disp_idx, sel);
            }
        }
    }

    // Run local OCR on the selected region and either show panel or copy directly.
    fn finish_ocr(self: *OverlaySession, copy_only: bool) void {
        self.emit(.output, @backingInt(if (copy_only) toolbar.ToolbarButtonId.action_ocr_copy else toolbar.ToolbarButtonId.action_ocr));
        if (!self.cfg.ocr_enabled or self.platform.ocr_recognize_async == null) return;
        if (!copy_only and self.platform.ocr_panel != null) {
            if (self.ocr_open) return self.dismiss_ocr(true);
            self.ocr_open = true;
            self.dirty_toolbar = true;
            return;
        }
        if (self.ocr_busy) {
            self.ocr_copy_pending = true;
            self.ocr_open = true;
            return;
        }
        const img = self.build_output_image() orelse return;
        defer self.allocator.free(img.pixels);
        if (self.platform.ocr_recognize_async) |ocr_fn| {
            const cb: types.OcrCallback = if (copy_only) ocr_copy_trampoline else ocr_show_trampoline;
            if (ocr_fn(self.platform.context, img.pixels.ptr, img.width, img.height, img.width, cb, @constCast(self.platform))) self.cancel();
        }
    }

    pub fn dismiss_ocr(self: *OverlaySession, notify: bool) void {
        if (!self.ocr_open) return;
        self.ocr_open = false;
        self.ocr_copy_pending = false;
        self.ocr_revision = 0;
        if (notify) {
            if (self.platform.ocr_panel) |panel| panel(self.platform.context, -1, .{}, null, 0);
        }
    }

    // One outstanding request per session. Coalesce changes while a worker runs
    // and re-read only after the user finishes dragging or editing.
    fn follow_ocr(self: *OverlaySession) void {
        if (!self.ocr_open or self.ocr_busy or self.phase != .editing or self.sliding or
            self.is_editing_text() or self.selection.is_empty()) return;
        const panel = self.platform.ocr_panel orelse return;
        if (self.ocr_copy_pending) {
            self.ocr_copy_pending = false;
            return self.finish_ocr(true);
        }
        if (self.ocr_revision == self.revision and self.ocr_session == self.stream.session) return;
        const recognize = self.platform.ocr_recognize_async orelse return;
        if (self.ocr_revision != 0) panel(self.platform.context, -1, .{}, null, 0);
        self.ocr_session = self.stream.session;
        self.ocr_revision = self.revision;
        const img = self.build_output_image() orelse return self.dismiss_ocr(true);
        defer self.allocator.free(img.pixels);
        self.ocr_busy = true;
        if (!recognize(self.platform.context, img.pixels.ptr, img.width, img.height, img.width, panel_result, self)) {
            panel_result("", 0, false, self);
        }
    }

    fn panel_result(text: [*]const u8, len: usize, ok: bool, ctx: ?*anyopaque) callconv(.c) void {
        const self: *OverlaySession = @ptrCast(@alignCast(ctx orelse return));
        self.ocr_busy = false;
        if (!self.ocr_open) return;
        if (self.phase != .editing or self.sliding or self.is_editing_text()) {
            self.ocr_revision = 0;
            return;
        }
        if (self.ocr_session != self.stream.session or self.ocr_revision != self.revision)
            return self.follow_ocr();
        if (self.ocr_copy_pending) {
            self.ocr_copy_pending = false;
            if (ok and len != 0) {
                if (self.platform.clipboard_write_text) |copy| {
                    if (copy(self.platform.context, text, len)) return self.cancel();
                }
            }
        }
        const display = self.displays.displays[@intCast(self.active_display)];
        const bounds = self.rotation.bounds(self.selection, .{ .right = display.pixel_width, .bottom = display.pixel_height });
        const panel = self.platform.ocr_panel orelse return;
        panel(self.platform.context, self.active_display, bounds, text, if (ok) len else 0);
    }

    fn display_cursor(self: *const OverlaySession) Point {
        const d = &self.displays.displays[@intCast(self.active_display)];
        return .{
            .x = std.math.clamp(self.cursor.x, 0, d.pixel_width - 1),
            .y = std.math.clamp(self.cursor.y, 0, d.pixel_height - 1),
        };
    }

    // A clipped tile has the same edge behavior as a frozen display. Retain
    // full display coordinates for placement and use local ones for sampling.
    fn picker_source(self: *OverlaySession, point: *Point) ?types.Display {
        const d = &self.displays.displays[@intCast(self.active_display)];
        point.* = self.display_cursor();
        if ((self.color_pick_only and self.cfg.picker_live) or
            (d.pixels_bgra == null and d.native_texture != null))
        {
            if (self.platform.picker_sample) |read| {
                const tile = Rect{
                    .left = @max(0, point.x - 12),
                    .right = @min(d.pixel_width, point.x + 13),
                    .top = @max(0, point.y - 9),
                    .bottom = @min(d.pixel_height, point.y + 10),
                };
                if (self.picker_ready or read(self.platform.context, self.active_display, tile, &self.picker_tile)) {
                    self.picker_ready = false;
                    point.x -= tile.left;
                    point.y -= tile.top;
                    return .{ .pixels_bgra = &self.picker_tile, .stride_pixels = tile.width(), .pixel_width = tile.width(), .pixel_height = tile.height() };
                }
            }
        }
        return (self.ensure_cpu_pixels() orelse return null).*;
    }

    // Stationary cursors still sample animated content. Avoid re-rasterizing
    // the readout unless a pixel changed or the copy confirmation expired.
    pub fn refresh_picker(self: *OverlaySession) void {
        if (!self.color_pick_only or self.phase == .idle) return;
        if (self.picker_length != 0 and self.picker_feedback().len == 0) self.dirty_magnifier = true;
        if (!self.cfg.picker_live or self.platform.picker_sample == null) return;
        const previous = self.picker_tile;
        var pt: Point = undefined;
        const d = self.picker_source(&pt) orelse return;
        if (d.pixels_bgra.? != self.picker_tile[0..].ptr) return;
        const count: usize = @intCast(d.pixel_width * d.pixel_height);
        if (!std.mem.eql(u32, self.picker_tile[0..count], previous[0..count])) self.dirty_magnifier = true;
        self.picker_ready = self.dirty_magnifier;
    }

    fn picker_feedback(self: *OverlaySession) []const u8 {
        if (self.picker_length != 0) {
            if (self.platform.now_ms) |clock| {
                if (clock(self.platform.context) < self.picker_until) return self.picker_copied[0..self.picker_length];
            }
            self.picker_length = 0;
        }
        return "";
    }

    // Copy HEX or RGB color string under cursor to clipboard.
    fn copy_cursor_color(self: *OverlaySession) void {
        var pt: Point = undefined;
        const disp = self.picker_source(&pt) orelse return;
        const cx = pt.x;
        const cy = pt.y;
        const px = disp.pixels_bgra.?[@as(usize, @intCast(cy)) * @as(usize, @intCast(disp.stride_pixels)) + @as(usize, @intCast(cx))];
        const r = (px >> 16) & 0xFF;
        const g = (px >> 8) & 0xFF;
        const b = px & 0xFF;

        var buf: [32]u8 = undefined;
        const text = if (self.show_hex)
            std.fmt.bufPrint(&buf, "#{X:0>2}{X:0>2}{X:0>2}", .{ r, g, b }) catch return
        else
            std.fmt.bufPrint(&buf, "{d}, {d}, {d}", .{ r, g, b }) catch return;

        if (self.platform.clipboard_write_text) |copy_txt| {
            if (copy_txt(self.platform.context, text.ptr, text.len) and self.color_pick_only) {
                @memcpy(self.picker_copied[0..text.len], text);
                self.picker_length = text.len;
                if (self.platform.now_ms) |clock| self.picker_until = clock(self.platform.context) + 950;
            }
        }
    }

    fn tilt_badge(self: *OverlaySession, full: Rect, scale: f32, badge: types.LayerHandle, direction: types.LayerHandle, upload: anytype, set_box: anytype) void {
        const ctx = self.platform.context;
        const sel = self.selection;
        const rot = self.rotation;
        const moving = self.phase == .rotating;
        const least: f32 = @floatFromInt(@min(sel.width(), sel.height()));
        const radius = @min(least * 0.45, if (moving) std.math.clamp(least * 0.24, 10 * scale, 24 * scale) else std.math.clamp(least * 0.16, 8 * scale, 14 * scale));
        const side: i32 = @intFromFloat(@ceil(radius) * 2 + 2);
        const off: i32 = @intFromFloat(@round(radius + 6 * scale));
        const mid_y = @divTrunc(sel.top + sel.bottom, 2);
        const center = rot.map(sel, .{ .x = @divTrunc(sel.left + sel.right, 2), .y = if (moving) mid_y else @min(mid_y, sel.top + off) }, false);
        const half = @divTrunc(side, 2);
        const degrees: i32 = @intFromFloat(@round(rot.radians * (1800.0 / std.math.pi)));
        if (degrees != self.last_badge_angle or sel.width() != self.last_badge_w or sel.height() != self.last_badge_h)
            self.badge_width = toolbar.badge_width(self.platform, sel.width(), sel.height(), degrees, scale);
        const w = self.badge_width;
        const h: i32 = @intFromFloat(@round(22 * scale));
        const wf: f32 = @floatFromInt(w);
        const hf: f32 = @floatFromInt(h);
        const rw: i32 = @intFromFloat(@ceil(@abs(rot.c) * wf + @abs(rot.s) * hf));
        const rh: i32 = @intFromFloat(@ceil(@abs(rot.s) * wf + @abs(rot.c) * hf));
        const gap: i32 = @intFromFloat(@round(4 * scale));
        const pos = rot.map(sel, .{ .x = sel.left + @divTrunc(w, 2), .y = sel.top - gap - @divTrunc(h, 2) }, false);
        const x = std.math.clamp(pos.x - @divTrunc(rw, 2), 0, @max(0, full.right - rw));
        const y = std.math.clamp(pos.y - @divTrunc(rh, 2), 0, @max(0, full.bottom - rh));
        if (degrees != self.last_badge_angle or sel.width() != self.last_badge_w or sel.height() != self.last_badge_h or side != self.last_arrow_size) {
            const label_len: usize = @intCast(w * h);
            const needed: usize = @intCast(@max(w * h + rw * rh, side * side));
            if (self.badge_buf.len < needed) self.badge_buf = self.allocator.realloc(self.badge_buf, needed) catch return;
            toolbar.render_size_badge(self.badge_buf, w, h, sel.width(), sel.height(), degrees, scale, self.platform);
            const dest = self.badge_buf[label_len..];
            rotation_ui.rotate_label(rot, self.badge_buf[0..label_len], w, h, dest, rw, rh);
            upload(ctx, badge, .{ .right = rw, .bottom = rh }, dest.ptr, rw, rh, rw);
            rotation_ui.arrow(rot, self.badge_buf, side);
            upload(ctx, direction, .{ .right = side, .bottom = side }, self.badge_buf.ptr, side, side, side);
            self.last_badge_w = sel.width();
            self.last_badge_h = sel.height();
            self.last_badge_angle = degrees;
            self.last_arrow_size = side;
        }
        const bx = x + @divTrunc(rw - w, 2);
        const by = y + @divTrunc(rh - h, 2);
        self.badge_rect = .{ .left = bx, .top = by, .right = bx + w, .bottom = by + h };
        set_box(ctx, badge, .{ .left = x, .top = y, .right = x + rw, .bottom = y + rh }, 255, true);
        set_box(ctx, direction, .{ .left = center.x - half, .top = center.y - half, .right = center.x + half, .bottom = center.y + half }, 255, least >= 10);
    }

    // Synchronize retained compositor layers with collision-free UI placement.
    pub fn flush_layers(self: *OverlaySession) void {
        if (self.phase == .idle) return;
        if (!self.dirty_layers and !self.dirty_canvas and !self.dirty_toolbar and !self.hover_main and !self.hover_prop and !self.dirty_popup and !self.dirty_tooltip and !self.dirty_magnifier and !self.dirty_badge) {
            return;
        }

        if (self.dirty_canvas) {
            if (self.platform.ime_set_caret) |ime| {
                if (self.text_caret(self.active_display)) |caret| ime(self.platform.context, self.active_display, caret);
            }
        }
        const layer_get = self.platform.layer_get orelse return;
        const set_box = self.platform.layer_set_box orelse return;
        const upload = self.platform.layer_upload_dirty;
        const pal = self.current_palette();
        const pstate = self.current_prop_state();

        const disp_idx = self.active_display;
        const disp = &self.displays.displays[@intCast(disp_idx)];
        const full = Rect{ .left = 0, .top = 0, .right = disp.pixel_width, .bottom = disp.pixel_height };
        const s = disp.scale_factor;
        const rotated = self.rotation.radians != 0;
        const sel = self.rotation.bounds(self.selection, full);
        const has_sel = !sel.is_empty();

        // 1. Update 4 zero-upload dim rectangles, 4 frame borders, toolbar, propbar, and 8 handles.
        if (self.dirty_layers or self.dirty_toolbar) {
            const dim_t = layer_get(self.platform.context, disp_idx, .dim_top);
            const dim_b = layer_get(self.platform.context, disp_idx, .dim_bottom);
            const dim_l = layer_get(self.platform.context, disp_idx, .dim_left);
            const dim_r = layer_get(self.platform.context, disp_idx, .dim_right);

            if (has_sel and !rotated and !self.pin_edit) {
                set_box(self.platform.context, dim_t, .{ .left = 0, .top = 0, .right = full.right, .bottom = sel.top }, 255, sel.top > 0);
                set_box(self.platform.context, dim_b, .{ .left = 0, .top = sel.bottom, .right = full.right, .bottom = full.bottom }, 255, sel.bottom < full.bottom);
                set_box(self.platform.context, dim_l, .{ .left = 0, .top = sel.top, .right = sel.left, .bottom = sel.bottom }, 255, sel.left > 0);
                set_box(self.platform.context, dim_r, .{ .left = sel.right, .top = sel.top, .right = full.right, .bottom = sel.bottom }, 255, sel.right < full.right);
            } else {
                set_box(self.platform.context, dim_t, full, 255, !self.color_pick_only and !self.pin_edit);
                set_box(self.platform.context, dim_b, .{}, 255, false);
                set_box(self.platform.context, dim_l, .{}, 255, false);
                set_box(self.platform.context, dim_r, .{}, 255, false);
            }

            const bw: i32 = @max(@as(i32, @intFromFloat(@round(1.5 * s))), 1);
            set_box(self.platform.context, layer_get(self.platform.context, disp_idx, .frame_top), .{ .left = sel.left - bw, .top = sel.top - bw, .right = sel.right + bw, .bottom = sel.top }, 255, has_sel and !rotated);
            set_box(self.platform.context, layer_get(self.platform.context, disp_idx, .frame_bottom), .{ .left = sel.left - bw, .top = sel.bottom, .right = sel.right + bw, .bottom = sel.bottom + bw }, 255, has_sel and !rotated);
            set_box(self.platform.context, layer_get(self.platform.context, disp_idx, .frame_left), .{ .left = sel.left - bw, .top = sel.top, .right = sel.left, .bottom = sel.bottom }, 255, has_sel and !rotated);
            set_box(self.platform.context, layer_get(self.platform.context, disp_idx, .frame_right), .{ .left = sel.right, .top = sel.top, .right = sel.right + bw, .bottom = sel.bottom }, 255, has_sel and !rotated);

            const show_tb = (self.phase == .editing or self.phase == .drawing_anno or self.phase == .moving_anno or self.phase == .grabbing_endpoint);
            const show_props = show_tb and (self.active_tool != .none or self.picked_anno != null);
            if (show_tb) self.tb_layout = toolbar.ToolbarLayout.compute(sel, full, s, show_props, pstate, self.bar_position);
            if (self.phase == .choosing or self.phase == .dragging_select) self.tb_layout = .{};

            set_box(self.platform.context, layer_get(self.platform.context, disp_idx, .toolbar), self.tb_layout.bar_rect, 255, show_tb);
            set_box(self.platform.context, layer_get(self.platform.context, disp_idx, .propbar), self.tb_layout.prop_rect, 255, show_props and !self.tb_layout.prop_rect.is_empty());

            // All eight handles share one tiny tile. Moving or resizing the
            // selection only changes their layer positions.
            const edge = @max(3, @as(i32, @intFromFloat(@round(7 * s))) | 1);
            const tilt = self.rotation.c != 0 and self.rotation.s != 0;
            const angle = if (tilt) self.rotation.radians else 0;
            const side = if (tilt) @as(i32, @intFromFloat(@ceil(1.414214 * @as(f32, @floatFromInt(edge))))) | 1 else edge;
            const half = @divTrunc(side, 2);
            const tile = Rect{ .right = side, .bottom = side };
            const redraw = show_tb and (self.handle_size != edge or self.handle_display != disp_idx or self.handle_angle != angle);
            if (redraw) {
                const len: usize = @intCast(side * side);
                const src_len: usize = @intCast(edge * edge);
                const needed = if (tilt) len + src_len else len;
                if (self.handles_buf.len < needed)
                    self.handles_buf = self.allocator.realloc(self.handles_buf, needed) catch return;
                const src = if (tilt) self.handles_buf[len..][0..src_len] else self.handles_buf[0..src_len];
                const frame = Rect{ .right = edge, .bottom = edge };
                @memset(src, 0xff000000 | pal.frame_blue);
                draw.draw_frame(&.{ .pixels = src.ptr, .stride = edge, .clip = frame }, frame, 1, 0xffffff, 255);
                if (tilt) rotation_ui.rotate_label(self.rotation, src, edge, edge, self.handles_buf[0..len], side, side);
                self.handle_size = edge;
                self.handle_display = disp_idx;
                self.handle_angle = angle;
            }
            for (annotation.box_handles(self.selection), 0..) |coord, i| {
                const pt = self.rotation.map(self.selection, coord, false);
                const h = layer_get(self.platform.context, disp_idx, @fromBackingInt(@intCast(@backingInt(types.LayerKind.handles) + i)));
                if (redraw) {
                    if (upload) |fn_up| fn_up(self.platform.context, h, tile, self.handles_buf.ptr, side, side, side);
                }
                set_box(self.platform.context, h, .{ .left = pt.x - half, .top = pt.y - half, .right = pt.x - half + side, .bottom = pt.y - half + side }, 255, show_tb and has_sel and !self.pin_edit);
            }
            if (!sel.equals(self.canvas_area)) self.dirty_canvas = true;
        }

        // 2. Empty selections never allocate an annotation backing store.
        const live_ptr: ?*const annotation.Annotation = if (self.live_anno) |*l| l else null;
        // An async result may outlive an edit or rotation at identical bounds.
        const updated = self.dirty_canvas;
        if (updated or self.dirty_badge) self.revision +%= 1;
        const area = if (self.dirty_canvas and has_sel) self.annotations.preview_bounds(live_ptr, sel, s) else Rect{};
        if (self.dirty_canvas and area.is_empty()) {
            set_box(self.platform.context, layer_get(self.platform.context, disp_idx, .canvas), .{}, 255, false);
            self.canvas_area = sel;
            self.dirty_canvas = false;
        }
        if (self.dirty_canvas and has_sel) {
            if (upload) |fn_up| {
                const cw = area.width();
                const ch = area.height();
                const needed: usize = @intCast(cw * ch);
                if (self.canvas_buf.len < needed) {
                    self.canvas_buf = self.allocator.realloc(self.canvas_buf, needed) catch return;
                }
                if (self.canvas_buf.len >= needed) {
                    @memset(self.canvas_buf[0..needed], 0);
                    var surf = draw.Surface{
                        .pixels = self.canvas_buf.ptr,
                        .stride = cw,
                        .origin_x = area.left,
                        .origin_y = area.top,
                        .clip = area,
                    };
                    var bg_surf_val: draw.Surface = undefined;
                    var bg_ptr: ?*const draw.Surface = null;
                    const source = if (disp.pixels_bgra != null or self.annotations.needs_background(live_ptr))
                        self.ensure_cpu_pixels()
                    else
                        null;
                    if (source) |cpu_d| {
                        bg_surf_val = .{
                            .pixels = @constCast(cpu_d.pixels_bgra.?),
                            .stride = cpu_d.stride_pixels,
                            .clip = full,
                        };
                        bg_ptr = &bg_surf_val;
                        surf.background = bg_ptr;
                    }
                    self.annotations.render_all(live_ptr, &surf, bg_ptr, s, self.platform);
                    if (self.picked_anno) |p_idx| {
                        if (p_idx < self.annotations.items.items.len) {
                            const picked = &self.annotations.items.items[p_idx];
                            picked.render_pick_handles(&surf, s);
                            // Editing feedback belongs only on the preview canvas.
                            if (self.is_editing_text()) {
                                const caret = self.caret_rect(p_idx);
                                if (self.text_cursor.anchor != self.text_cursor.offset) {
                                    const x = picked.text_x(self.platform, s, self.text_cursor.anchor);
                                    draw.fill_rect_alpha(&surf, .{
                                        .left = @min(x, caret.left),
                                        .right = @max(x, caret.left),
                                        .top = caret.top,
                                        .bottom = picked.end.y,
                                    }, 0x1a8cff, 96);
                                } else if (self.platform.ime_set_caret != null) {
                                    // AppKit draws its own caret with the composition layer.
                                    draw.fill_rect(&surf, caret, 0x1a8cff);
                                }
                            }
                        }
                    }
                    const layer = layer_get(self.platform.context, disp_idx, .canvas);
                    fn_up(self.platform.context, layer, .{ .left = 0, .top = 0, .right = cw, .bottom = ch }, self.canvas_buf.ptr, cw, ch, cw);
                    self.canvas_area = sel;
                    set_box(self.platform.context, layer, area, 255, true);
                }
            }
        }

        // 3. Upload toolbar & property bar only when UI state changes.
        if ((self.dirty_toolbar or self.hover_main or self.hover_prop) and self.phase != .choosing) {
            if (upload) |fn_up| {
                const bw = self.tb_layout.bar_rect.width();
                const bh = self.tb_layout.bar_rect.height();
                if ((self.dirty_toolbar or self.hover_main) and bw > 0 and bh > 0) {
                    const needed: usize = @intCast(bw * bh);
                    if (self.toolbar_buf.len < needed) {
                        if (self.toolbar_buf.len > 0) self.allocator.free(self.toolbar_buf);
                        self.toolbar_buf = self.allocator.alloc(u32, needed) catch &.{};
                    }
                    if (self.toolbar_buf.len >= needed) {
                        toolbar.render_toolbar(
                            self.toolbar_buf,
                            &self.tb_layout,
                            self.active_tool,
                            self.hover.button(),
                            self.pressed,
                            self.annotations.can_undo(),
                            self.annotations.can_redo(),
                            pal,
                        );
                        fn_up(self.platform.context, layer_get(self.platform.context, disp_idx, .toolbar), .{ .left = 0, .top = 0, .right = bw, .bottom = bh }, self.toolbar_buf.ptr, bw, bh, bw);
                    }
                }

                const pw = self.tb_layout.prop_rect.width();
                const ph = self.tb_layout.prop_rect.height();
                if ((self.dirty_toolbar or self.hover_prop) and pw > 0 and ph > 0) {
                    const needed: usize = @intCast(pw * ph);
                    if (self.propbar_buf.len < needed) {
                        if (self.propbar_buf.len > 0) self.allocator.free(self.propbar_buf);
                        self.propbar_buf = self.allocator.alloc(u32, needed) catch &.{};
                    }
                    if (self.propbar_buf.len >= needed) {
                        toolbar.render_propbar(self.propbar_buf, &self.tb_layout, pstate, &self.cfg.palette, pal, self.platform, self.hover.rect);
                        fn_up(self.platform.context, layer_get(self.platform.context, disp_idx, .propbar), .{ .left = 0, .top = 0, .right = pw, .bottom = ph }, self.propbar_buf.ptr, pw, ph, pw);
                    }
                }
            }
        }

        // 4. Retain the menu while its description appears on a separate layer.
        // The host copies each upload, so both use one scratch buffer.
        if (self.dirty_popup) {
            const layer = layer_get(self.platform.context, disp_idx, .popup);
            const r = if (self.size_editor) |editor| editor.rect else self.popup.rect;
            if (!r.is_empty()) {
                const needed: usize = @intCast(r.width() * r.height());
                if (self.tooltip_buf.len < needed) self.tooltip_buf = self.allocator.realloc(self.tooltip_buf, needed) catch return;
                if (self.size_editor) |editor| editor.render(self.tooltip_buf, pal, s, self.platform) else toolbar.render_popup(self.tooltip_buf, self.popup, pstate, pal, self.platform);
                if (upload) |fn_up| fn_up(self.platform.context, layer, .{ .right = r.width(), .bottom = r.height() }, self.tooltip_buf.ptr, r.width(), r.height(), r.width());
            }
            set_box(self.platform.context, layer, r, 255, !r.is_empty());
        }
        if (self.dirty_tooltip) {
            const layer = layer_get(self.platform.context, disp_idx, .tooltip);
            var r = Rect{};
            if (self.tooltip_visible and self.phase == .editing) {
                var buf: [96]u8 = undefined;
                const label = self.hover.label(self.cfg, pstate, &buf);
                const font = types.Font{ .pixel_size = 12.0 * s };
                const sz = if (self.platform.text_measure) |measure| measure(self.platform.context, &font, label.ptr, label.len) else types.Size{};
                const w = sz.width + @as(i32, @intFromFloat(@round(14.0 * s)));
                const h = sz.height + @as(i32, @intFromFloat(@round(8.0 * s)));
                if (sz.width > 0 and sz.height > 0) r = self.tb_layout.tooltip_rect(self.hover.rect, self.popup.rect, full, w, h, @intFromFloat(@round(6.0 * s)));
                if (!r.is_empty()) {
                    const needed: usize = @intCast(w * h);
                    if (self.tooltip_buf.len < needed) self.tooltip_buf = self.allocator.realloc(self.tooltip_buf, needed) catch return;
                    toolbar.render_tooltip(self.tooltip_buf, w, h, label, &font, sz, pal, self.platform);
                    if (upload) |fn_up| fn_up(self.platform.context, layer, .{ .right = w, .bottom = h }, self.tooltip_buf.ptr, w, h, w);
                }
            }
            set_box(self.platform.context, layer, r, 255, !r.is_empty());
        }

        // 5. Magnifier (avoiding toolbar & screen edge collisions — fixes Issue #103).
        const show_mag = (self.phase == .choosing or self.phase == .dragging_select or self.sampling_color);
        const mag_layer = layer_get(self.platform.context, disp_idx, .magnifier);
        if (show_mag and self.dirty_magnifier) {
            const cell: i32 = @max(@as(i32, @intFromFloat(@round((if (self.color_pick_only) @as(f32, 6) else 5) * s))), 3);
            const mw: i32 = 25 * cell + 2;
            const mh: i32 = 19 * cell + 2 + @as(i32, @intFromFloat(@round((if (self.color_pick_only) @as(f32, 64) else 46) * s)));
            const off: i32 = @intFromFloat(@round(18.0 * s));
            var mx = self.cursor.x + off;
            var my = self.cursor.y + off;
            if (mx + mw > full.right) mx = self.cursor.x - mw - off;
            if (my + mh > full.bottom) my = self.cursor.y - mh - off;
            mx = @max(0, mx);
            my = @max(0, my);

            // Avoid colliding with the floating toolbar while sampling color.
            const cand = Rect{ .left = mx, .top = my, .right = mx + mw, .bottom = my + mh };
            if (self.color_pick_only) {
                my = @max(0, @min(self.cursor.y - @divTrunc(mh, 2), full.bottom - mh));
            } else if (!self.tb_layout.bar_rect.is_empty() and !cand.intersect(self.tb_layout.bar_rect).is_empty()) {
                const alt_y = self.cursor.y - mh - off;
                if (alt_y >= 0) my = alt_y;
            }

            if (upload) |fn_up| {
                var point: Point = undefined;
                if (self.picker_source(&point)) |cpu_d| {
                    const needed: usize = @intCast(mw * mh);
                    if (self.magnifier_buf.len < needed) {
                        if (self.magnifier_buf.len > 0) self.allocator.free(self.magnifier_buf);
                        self.magnifier_buf = self.allocator.alloc(u32, needed) catch &.{};
                    }
                    if (self.magnifier_buf.len >= needed) {
                        toolbar.render_magnifier(
                            self.magnifier_buf,
                            mw,
                            mh,
                            &cpu_d,
                            point,
                            self.display_cursor(),
                            s,
                            self.show_hex,
                            if (self.color_pick_only) .{ .copied = self.picker_feedback(), .lang = @intCast(@backingInt(self.cfg.active_language())) } else null,
                            self.platform,
                        );
                        fn_up(self.platform.context, mag_layer, .{ .left = 0, .top = 0, .right = mw, .bottom = mh }, self.magnifier_buf.ptr, mw, mh, mw);
                    }
                }
            }
            self.magnifier_rect = .{ .left = mx, .top = my, .right = mx + mw, .bottom = my + mh };
            set_box(self.platform.context, mag_layer, self.magnifier_rect, 255, true);
        } else if (!show_mag) {
            self.magnifier_rect = .{};
            set_box(self.platform.context, mag_layer, .{}, 255, false);
        }

        // Small retained layers follow the selection's local axes.
        const badge_layer = layer_get(self.platform.context, disp_idx, .size_badge);
        const arrow_layer = layer_get(self.platform.context, disp_idx, .direction);
        if (has_sel and (rotated or self.phase == .rotating)) {
            if (upload) |up| self.tilt_badge(full, s, badge_layer, arrow_layer, up, set_box);
        } else if (has_sel) {
            if (self.last_arrow_size != 0) {
                set_box(self.platform.context, arrow_layer, .{}, 255, false);
                self.last_arrow_size = 0;
                self.last_badge_angle = null;
                self.last_badge_w = -1;
                self.dirty_badge = true;
            }
            if (self.selection.width() != self.last_badge_w or self.selection.height() != self.last_badge_h)
                self.badge_width = toolbar.badge_width(self.platform, self.selection.width(), self.selection.height(), null, s);
            const bw = self.badge_width;
            const bh: i32 = @intFromFloat(@round(22.0 * s));
            const gap: i32 = @intFromFloat(@round(4.0 * s));
            var bx = @max(gap, @min(sel.left, full.right - bw - gap));
            var by = if (sel.top - bh - gap >= 0) sel.top - bh - gap else sel.top + gap;

            // If toolbar or propbar flipped above selection and collides with badge, move badge clear of them.
            const badge_cand = Rect{ .left = bx, .top = by, .right = bx + bw, .bottom = by + bh };
            const hits_bar = !self.tb_layout.bar_rect.is_empty() and !badge_cand.intersect(self.tb_layout.bar_rect).is_empty();
            const hits_prop = !self.tb_layout.prop_rect.is_empty() and !badge_cand.intersect(self.tb_layout.prop_rect).is_empty();
            // A late snap can change the badge without a new pointer event.
            const mag = self.magnifier_rect;
            if ((self.phase == .choosing or self.phase == .dragging_select) and !badge_cand.intersect(mag).is_empty()) {
                if (mag.right + gap + bw <= full.right) {
                    bx = mag.right + gap;
                } else if (mag.left >= bw + gap) {
                    bx = mag.left - bw - gap;
                } else if (mag.top >= bh + gap) {
                    by = mag.top - bh - gap;
                } else if (mag.bottom + gap + bh <= full.bottom) {
                    by = mag.bottom + gap;
                }
            } else if (hits_bar or hits_prop) {
                var top_bar = self.tb_layout.bar_rect.top;
                if (!self.tb_layout.prop_rect.is_empty()) {
                    top_bar = @min(top_bar, self.tb_layout.prop_rect.top);
                }
                if (top_bar - bh - gap >= 0) {
                    by = top_bar - bh - gap;
                } else if (sel.left - bw - gap >= 0) {
                    bx = sel.left - bw - gap;
                    by = @max(gap, @min(sel.top, full.bottom - bh - gap));
                }
            }

            if (self.dirty_badge and (self.selection.width() != self.last_badge_w or self.selection.height() != self.last_badge_h)) {
                if (upload) |fn_up| {
                    const needed: usize = @intCast(bw * bh);
                    if (self.badge_buf.len < needed) {
                        if (self.badge_buf.len > 0) self.allocator.free(self.badge_buf);
                        self.badge_buf = self.allocator.alloc(u32, needed) catch &.{};
                    }
                    if (self.badge_buf.len >= needed) {
                        toolbar.render_size_badge(self.badge_buf, bw, bh, self.selection.width(), self.selection.height(), null, s, self.platform);
                        fn_up(self.platform.context, badge_layer, .{ .left = 0, .top = 0, .right = bw, .bottom = bh }, self.badge_buf.ptr, bw, bh, bw);
                        self.last_badge_w = self.selection.width();
                        self.last_badge_h = self.selection.height();
                    }
                }
            }
            self.badge_rect = .{ .left = bx, .top = by, .right = bx + bw, .bottom = by + bh };
            set_box(self.platform.context, badge_layer, self.badge_rect, 255, true);
        } else {
            self.badge_rect = .{};
            set_box(self.platform.context, badge_layer, .{}, 255, false);
            set_box(self.platform.context, arrow_layer, .{}, 255, false);
            self.last_arrow_size = 0;
        }

        if (self.platform.layer_commit) |commit_fn| commit_fn(self.platform.context);

        if (updated and self.phase == .editing) self.emit(.edit, @intCast(self.annotations.items.items.len));
        self.dirty_layers = false;
        self.dirty_canvas = false;
        self.dirty_toolbar = false;
        self.hover_main = false;
        self.hover_prop = false;
        self.dirty_popup = false;
        self.dirty_tooltip = false;
        self.dirty_magnifier = false;
        self.dirty_badge = false;
        if (self.ocr_open) self.follow_ocr();
    }

    // Snapshot annotation before a drag/endpoint edit so the whole drag is 1 undo op.
    fn capture_edit_snapshot(self: *OverlaySession, idx: usize) bool {
        self.clear_edit_snapshot();
        if (idx >= self.annotations.items.items.len) return false;
        self.edit_snapshot = self.annotations.items.items[idx].clone(self.allocator) catch return false;
        return true;
    }

    // Commit saved drag snapshot into undo history.
    fn commit_edit_snapshot(self: *OverlaySession) void {
        if (self.edit_snapshot) |snap| {
            self.edit_snapshot = null;
            if (self.picked_anno) |idx| {
                self.annotations.record_edit(self.allocator, idx, snap) catch {
                    // The list restored the original annotation. Repaint over the drag preview.
                    self.dirty_canvas = true;
                };
            } else {
                var owned = snap;
                owned.deinit(self.allocator);
            }
        }
    }

    fn clear_edit_snapshot(self: *OverlaySession) void {
        if (self.edit_snapshot) |*s| {
            s.deinit(self.allocator);
            self.edit_snapshot = null;
        }
    }

    fn clear_live_anno(self: *OverlaySession) void {
        if (self.live_anno) |*anno| {
            anno.deinit(self.allocator);
            self.live_anno = null;
        }
    }
};

fn snap_trampoline(display_index: i32, rects: [*]const Rect, rect_count: i32, user_data: ?*anyopaque) callconv(.c) void {
    const ptr = user_data orelse return;
    const session: *OverlaySession = @ptrCast(@alignCast(ptr));
    session.on_snap_result(display_index, rects, rect_count);
}

pub fn ocr_copy_trampoline(text_utf8: [*]const u8, text_len: usize, ok: bool, user_data: ?*anyopaque) callconv(.c) void {
    if (!ok or text_len == 0) return;
    const ptr = user_data orelse return;
    const plat: *const types.Platform = @ptrCast(@alignCast(ptr));
    if (plat.clipboard_write_text) |copy_fn| {
        _ = copy_fn(plat.context, text_utf8, text_len);
    }
}

pub fn ocr_show_trampoline(text_utf8: [*]const u8, text_len: usize, ok: bool, user_data: ?*anyopaque) callconv(.c) void {
    if (!ok or text_len == 0) return;
    const ptr = user_data orelse return;
    const plat: *const types.Platform = @ptrCast(@alignCast(ptr));
    if (plat.ocr_show_result) |show_fn| {
        show_fn(plat.context, text_utf8, text_len);
    } else if (plat.clipboard_write_text) |copy_fn| {
        _ = copy_fn(plat.context, text_utf8, text_len);
    }
}

// Recording workers draw into their own BGRA frame without touching UI state.
pub export fn snip_core_click_ring(pixels: [*]u32, w: i32, h: i32, x: f32, y: f32, r: f32, weight: f32, color: u32, alpha: u8) callconv(.c) void {
    const surf = draw.Surface{ .pixels = pixels, .stride = w, .clip = .{ .right = w, .bottom = h } };
    draw.draw_disc(&surf, x, y, r, color, alpha / 4);
    draw.draw_ellipse(&surf, x, y, r, r, weight, color, alpha);
}
