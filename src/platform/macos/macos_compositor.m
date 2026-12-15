/*
 * macos_compositor.m
 *
 * Per-display borderless NSPanel overlays and retained CALayer visual trees.
 */

#import "macos_platform.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

/* Encode (display_index, layer_kind) into an opaque non-zero handle. */
static inline snip_layer_handle_t encode_layer_handle(int32_t display_index, snip_layer_kind_t kind) {
    return ((uint64_t)(display_index + 1) << 16) | (uint64_t)kind;
}

/* Decode an opaque layer handle back to its backing CALayer pointer. */
static CALayer *resolve_layer(macos_context_t *mac, snip_layer_handle_t handle, int32_t *out_display) {
    int32_t disp_idx = (int32_t)(handle >> 16) - 1;
    int32_t kind = (int32_t)(handle & 0xFFFF);
    if (disp_idx < 0 || disp_idx >= mac->display_count || kind < 0 || kind >= SNIP_LAYER_COUNT) {
        return nil;
    }
    if (out_display != NULL) {
        *out_display = disp_idx;
    }
    return (__bridge CALayer *)mac->slots[disp_idx].layers[kind];
}

/* Map macOS NSEvent modifier flags into core modifier bitmask. */
static uint32_t translate_modifiers(NSEventModifierFlags flags) {
    uint32_t out = SNIP_MOD_NONE;
    if (flags & NSEventModifierFlagShift) out |= SNIP_MOD_SHIFT;
    if (flags & NSEventModifierFlagControl) out |= SNIP_MOD_CTRL;
    if (flags & NSEventModifierFlagOption) out |= SNIP_MOD_ALT;
    if (flags & NSEventModifierFlagCommand) out |= SNIP_MOD_SUPER;
    return out;
}

/* Map macOS virtual keyCode into normalized snip_key_code_t. */
static snip_key_code_t translate_keycode(unsigned short code) {
    switch (code) {
        case 53: return SNIP_KEY_ESCAPE;
        case 36:
        case 76: return SNIP_KEY_ENTER;
        case 51: return SNIP_KEY_BACKSPACE;
        case 117: return SNIP_KEY_DELETE;
        case 48: return SNIP_KEY_TAB;
        case 123: return SNIP_KEY_LEFT;
        case 124: return SNIP_KEY_RIGHT;
        case 126: return SNIP_KEY_UP;
        case 125: return SNIP_KEY_DOWN;
        case 0: return SNIP_KEY_A;
        case 8: return SNIP_KEY_C;
        case 2: return SNIP_KEY_D;
        case 5: return SNIP_KEY_G;
        case 37: return SNIP_KEY_L;
        case 31: return SNIP_KEY_O;
        case 15: return SNIP_KEY_R;
        case 1: return SNIP_KEY_S;
        case 17: return SNIP_KEY_T;
        case 13: return SNIP_KEY_W;
        case 16: return SNIP_KEY_Y;
        case 6: return SNIP_KEY_Z;
        case 18: return SNIP_KEY_1;
        case 19: return SNIP_KEY_2;
        case 20: return SNIP_KEY_3;
        case 21: return SNIP_KEY_4;
        case 23: return SNIP_KEY_5;
        case 22: return SNIP_KEY_6;
        case 26: return SNIP_KEY_7;
        case 28: return SNIP_KEY_8;
        case 25: return SNIP_KEY_9;
        default: return SNIP_KEY_UNKNOWN;
    }
}

/* Cache a single rotation cursor across displays. AppKit can select its
 * native 1x or 2x bitmap without resampling a cursor from the last screen. */
static NSCursor *tool_cursor(snip_cursor_t kind, float scale, int32_t width) {
    static NSCursor *cache[3];
    static int sides[3];
    int i = kind - SNIP_CURSOR_ROTATE;
    BOOL rotate = kind == SNIP_CURSOR_ROTATE;
    int side = rotate ? 24 : kind == SNIP_CURSOR_MARKER ? MAX(1, MIN(width, 508)) + 4 : (int)lround(32 * scale);
    CGFloat points = rotate ? 24 : side / (CGFloat)scale;
    if (sides[i] == side && cache[i].image.size.width == points) return cache[i];

    NSImage *icon = [[NSImage alloc] initWithSize:NSMakeSize(points, points)];
    for (int n = side; n <= (rotate ? 48 : side); n *= 2) {
        uint32_t *pixels = malloc((size_t)n * n * sizeof(*pixels));
        if (!pixels) return NSCursor.crosshairCursor;
        snip_core_draw_cursor(kind, pixels, n);
        CGImageRef image = macos_take_bgra(pixels, n, n);
        if (!image) return NSCursor.crosshairCursor;
        NSBitmapImageRep *rep = [[NSBitmapImageRep alloc] initWithCGImage:image];
        CGImageRelease(image);
        rep.size = icon.size;
        [icon addRepresentation:rep];
    }
    CGFloat center = rotate ? 12 : (side / 2) / (CGFloat)scale;
    NSPoint hot = kind == SNIP_CURSOR_PICKER ? NSMakePoint(4, 28) : NSMakePoint(center, center);
    cache[i] = [[NSCursor alloc] initWithImage:icon hotSpot:hot];
    sides[i] = side;
    return cache[i];
}

/* macOS 14 has no public diagonal frame cursors. Rotate its horizontal
 * resize image once per direction, retaining the native keyline. */
static NSCursor *diagonal_cursor(BOOL descending) {
    static NSCursor *cache[2];
    if (!cache[descending]) {
        NSImage *source = NSCursor.resizeLeftRightCursor.image;
        CGFloat side = ceil(hypot(source.size.width, source.size.height));
        NSImage *image = [NSImage imageWithSize:NSMakeSize(side, side) flipped:NO drawingHandler:^BOOL(NSRect rect) {
            NSAffineTransform *transform = [NSAffineTransform transform];
            [transform translateXBy:NSMidX(rect) yBy:NSMidY(rect)];
            [transform rotateByDegrees:descending ? -45 : 45];
            [transform concat];
            [source drawAtPoint:NSMakePoint(-source.size.width / 2, -source.size.height / 2)
                       fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1];
            return YES;
        }];
        cache[descending] = [[NSCursor alloc] initWithImage:image hotSpot:NSMakePoint(side / 2, side / 2)];
    }
    return cache[descending];
}

NSCursor *macos_cursor(snip_cursor_t kind, float scale, int32_t width) {
    switch (kind) {
        case SNIP_CURSOR_CROSS: return NSCursor.crosshairCursor;
        case SNIP_CURSOR_HAND:
        case SNIP_CURSOR_HELP: return NSCursor.pointingHandCursor;
        case SNIP_CURSOR_TEXT: return NSCursor.IBeamCursor;
        case SNIP_CURSOR_MOVE: return (NSEvent.pressedMouseButtons & 1) ? NSCursor.closedHandCursor : NSCursor.openHandCursor;
        case SNIP_CURSOR_RESIZE_WE:
        case SNIP_CURSOR_RESIZE_NS:
        case SNIP_CURSOR_RESIZE_NWSE:
        case SNIP_CURSOR_RESIZE_NESW:
            if (@available(macOS 15.0, *)) {
                static const NSCursorFrameResizePosition positions[] = {
                    NSCursorFrameResizePositionLeft, NSCursorFrameResizePositionTopLeft,
                    NSCursorFrameResizePositionTop, NSCursorFrameResizePositionTopRight
                };
                return [NSCursor frameResizeCursorFromPosition:positions[kind - SNIP_CURSOR_RESIZE_WE]
                                                   inDirections:NSCursorFrameResizeDirectionsAll];
            }
            if (kind == SNIP_CURSOR_RESIZE_WE) return NSCursor.resizeLeftRightCursor;
            if (kind == SNIP_CURSOR_RESIZE_NS) return NSCursor.resizeUpDownCursor;
            return diagonal_cursor(kind == SNIP_CURSOR_RESIZE_NWSE);
        case SNIP_CURSOR_ROTATE:
        case SNIP_CURSOR_MARKER:
        case SNIP_CURSOR_PICKER: return tool_cursor(kind, scale, width);
        default: return NSCursor.arrowCursor;
    }
}

/* A first click can arrive on any display before AppKit delivers focus. */
static BOOL overlay_engaged, overlay_dragging;
static NSTimeInterval leave_time;
static NSPoint leave_point;

/* Layer-hosted view forwarding mouse, wheel, keyboard, and IME text events to Zig core. */
@interface SnipOverlayView : NSView <NSTextInputClient> {
    BOOL _contextClick;
    BOOL _shiftDown;
    CGFloat _wheel;
    NSRange _markedSelection;
    CATextLayer *_input;
    NSString *_markedString;
}
@property (nonatomic, assign) int32_t displayIndex;
@property (nonatomic, assign) float scaleFactor;
@property (nonatomic, assign) macos_context_t *picker;
@end

@implementation SnipOverlayView

- (BOOL)isFlipped {
    return YES;
}

- (BOOL)acceptsFirstResponder {
    return YES;
}

- (BOOL)acceptsFirstMouse:(NSEvent *)event {
    (void)event;
    return YES;
}

- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    for (NSTrackingArea *area in self.trackingAreas) {
        [self removeTrackingArea:area];
    }
    NSTrackingAreaOptions opts =
        NSTrackingCursorUpdate | NSTrackingMouseMoved | NSTrackingActiveInActiveApp | NSTrackingInVisibleRect;
    NSTrackingArea *area = [[NSTrackingArea alloc] initWithRect:self.bounds options:opts owner:self userInfo:nil];
    [self addTrackingArea:area];
}

- (void)updateCursorX:(int32_t)x y:(int32_t)y {
    if (!self.window.visible || macos_dialog_active()) return;
    int32_t width = 0;
    snip_cursor_t kind = snip_core_overlay_cursor(_displayIndex, x, y, &width);
    [macos_cursor(kind, _scaleFactor, width) set];
}

/* AppKit can reset the cursor on entry. A key can change the tool while
 * the pointer is still. Never overwrite a floating OCR panel's cursor. */
- (void)refreshCursor {
    NSWindow *window = self.window;
    if (!window.visible || [NSWindow windowNumberAtPoint:NSEvent.mouseLocation belowWindowWithWindowNumber:0] != window.windowNumber) return;
    NSPoint p = [self convertPoint:window.mouseLocationOutsideOfEventStream fromView:nil];
    [self updateCursorX:(int32_t)floor(p.x * _scaleFactor) y:(int32_t)floor(p.y * _scaleFactor)];
}

- (void)cursorUpdate:(NSEvent *)event {
    (void)event;
    [self refreshCursor];
}

- (void)sendPointer:(NSEvent *)event kind:(snip_pointer_kind_t)kind button:(snip_button_t)button {
    if (macos_dialog_active() || !self.window.visible) return;
    BOOL press = kind == SNIP_POINTER_DOWN || kind == SNIP_POINTER_DOUBLE_CLICK;
    /* A different app or a modal menu can consume mouseUp. Never join
     * the old stroke to a new press or to ordinary pointer movement. */
    BOOL hover = kind == SNIP_POINTER_MOVE && button == SNIP_BUTTON_NONE;
    if (overlay_dragging && (hover || (press && button == SNIP_BUTTON_LEFT))) {
        if (hover && (NSEvent.pressedMouseButtons & 1)) return;
        overlay_dragging = NO;
        snip_core_pointer_capture_lost();
    }
    if (button == SNIP_BUTTON_LEFT) {
        if (!press && !overlay_dragging) return;
        overlay_dragging = kind != SNIP_POINTER_UP;
    }
    if (press) overlay_engaged = YES;
    NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
    snip_pointer_event_t ev = {
        .display_index = _displayIndex, .kind = kind, .button = button,
        .x = (int32_t)floor(p.x * _scaleFactor), .y = (int32_t)floor(p.y * _scaleFactor),
        .modifiers = translate_modifiers(event.modifierFlags)
    };
    // AppKit keeps a drag in its original window. Convert points before
    // applying the destination screen's scale, including on mouseUp.
    if (_picker && button == SNIP_BUTTON_LEFT && !press && !NSPointInRect(p, self.bounds)) {
        NSPoint at = [self.window convertPointToScreen:event.locationInWindow];
        int32_t i = 0;
        for (; i < _picker->display_count; ++i) {
            macos_display_slot_t *slot = &_picker->slots[i];
            NSRect f = slot->screen.frame;
            int32_t x = (int32_t)floor((at.x - NSMinX(f)) * slot->scale_factor);
            int32_t y = (int32_t)floor((NSMaxY(f) - at.y) * slot->scale_factor);
            if (x < 0 || x >= slot->pixel_width || y < 0 || y >= slot->pixel_height) continue;
            ev.display_index = i;
            ev.x = x;
            ev.y = y;
            break;
        }
        if (i == _picker->display_count) {
            if (kind == SNIP_POINTER_UP) snip_core_pointer_capture_lost();
            return;
        }
    }
    /* Control-click opens the context menu on macOS. Command-click
     * selects across tools, including the second press of a double-click. */
    if (button == SNIP_BUTTON_LEFT && (ev.modifiers & SNIP_MOD_SUPER)) ev.modifiers |= SNIP_MOD_CTRL;
    if (kind == SNIP_POINTER_WHEEL) {
        CGFloat dy = event.scrollingDeltaY;
        if (event.hasPreciseScrollingDeltas) {
            /* The core steps snap targets or brush widths once per detent. */
            if (event.momentumPhase != NSEventPhaseNone) return;
            if (event.phase == NSEventPhaseBegan || dy * _wheel < 0) _wheel = 0;
            _wheel += dy;
            if (fabs(_wheel) < 8) return;
            dy = _wheel;
            _wheel = fmod(_wheel, 8);
        }
        if (!dy) return;
        ev.wheel_delta_y = (float)dy;
    }
    if (_markedString.length && (kind == SNIP_POINTER_DOWN || kind == SNIP_POINTER_DOUBLE_CLICK)) {
        _markedString = nil;
        [self.inputContext discardMarkedText];
        [self syncTextInput];
    }
    snip_core_on_pointer(&ev);
    if (snip_core_is_capturing()) [self updateCursorX:ev.x y:ev.y];
}

- (void)mouseMoved:(NSEvent *)event {
    [self sendPointer:event kind:SNIP_POINTER_MOVE button:SNIP_BUTTON_NONE];
}

- (void)mouseDragged:(NSEvent *)event {
    if (!_contextClick) [self sendPointer:event kind:SNIP_POINTER_MOVE button:SNIP_BUTTON_LEFT];
}

- (void)mouseDown:(NSEvent *)event {
    if (leave_time) {
        NSTimeInterval since = event.timestamp - leave_time;
        leave_time = 0;
        NSPoint p = NSEvent.mouseLocation;
        if (since <= NSEvent.doubleClickInterval && fabs(p.x - leave_point.x) < 4 &&
            fabs(p.y - leave_point.y) < 4) return;
    }
    _contextClick = (event.modifierFlags & NSEventModifierFlagControl) != 0;
    if (_contextClick) return;
    snip_pointer_kind_t kind = event.clickCount == 2 ? SNIP_POINTER_DOUBLE_CLICK : SNIP_POINTER_DOWN;
    [self sendPointer:event kind:kind button:SNIP_BUTTON_LEFT];
}

- (void)mouseUp:(NSEvent *)event {
    if (_contextClick) {
        _contextClick = NO;
        [self rightMouseUp:event];
    } else {
        [self sendPointer:event kind:SNIP_POINTER_UP button:SNIP_BUTTON_LEFT];
    }
}

- (void)rightMouseUp:(NSEvent *)event {
    [self sendPointer:event kind:SNIP_POINTER_DOWN button:SNIP_BUTTON_RIGHT];
}

- (void)otherMouseUp:(NSEvent *)event {
    if (event.buttonNumber == 2) [self sendPointer:event kind:SNIP_POINTER_DOWN button:SNIP_BUTTON_MIDDLE];
}

- (void)scrollWheel:(NSEvent *)event {
    [self sendPointer:event kind:SNIP_POINTER_WHEEL button:SNIP_BUTTON_NONE];
}

- (BOOL)performKeyEquivalent:(NSEvent *)event {
    if ((event.modifierFlags & NSEventModifierFlagCommand) && !_markedString.length) {
        uint32_t key = macos_pref_key(event.keyCode);
        snip_rect_t caret;
        /* Select All also belongs to the numeric editors, which do not
         * expose a composition caret. */
        if (key == 'A' || ((key == 13 || key == 'C' || key == 'X' || key == 'V') &&
                          snip_core_text_caret(_displayIndex, &caret))) {
            [self keyDown:event];
            return YES;
        }
    }
    return [super performKeyEquivalent:event];
}

- (void)keyDown:(NSEvent *)event {
    if (macos_dialog_active()) return;
    uint32_t mods = translate_modifiers(event.modifierFlags);
    snip_key_code_t code = translate_keycode(event.keyCode);
    if (event.isARepeat && (code == SNIP_KEY_ESCAPE || code == SNIP_KEY_ENTER)) return;
    uint32_t key = macos_pref_key(event.keyCode);

    /* Don't start composition for a tool shortcut or a size field. Once
     * composing, navigation and Enter belong to the input method. */
    BOOL printable = !(mods & (SNIP_MOD_CTRL | SNIP_MOD_SUPER)) && key != 35 && key != 36 && !(key >= 0x70 && key <= 0x87) &&
                     (code == SNIP_KEY_UNKNOWN || code >= SNIP_KEY_A);
    snip_rect_t caret;
    if (!_markedString.length && key == 'V' && (mods & (SNIP_MOD_CTRL | SNIP_MOD_SUPER)) && !(mods & SNIP_MOD_ALT) &&
        snip_core_text_caret(_displayIndex, &caret)) {
        NSString *text = [NSPasteboard.generalPasteboard stringForType:NSPasteboardTypeString];
        NSData *utf8 = [text dataUsingEncoding:NSUTF8StringEncoding];
        if (utf8.length) snip_core_paste_text(utf8.bytes, utf8.length);
        return;
    }
    if ((printable || _markedString.length) && snip_core_text_caret(_displayIndex, &caret)) {
        [self interpretKeyEvents:@[ event ]];
        return;
    }

    snip_key_event_t ev = { _displayIndex, code, mods, true, key };
    snip_core_on_key(&ev);
    if (snip_core_is_capturing()) [self refreshCursor];
}

- (void)flagsChanged:(NSEvent *)event {
    uint32_t mods = translate_modifiers(event.modifierFlags);
    snip_key_event_t ev = { self.displayIndex, SNIP_KEY_UNKNOWN, mods, false, 0 };
    switch (event.keyCode) {
        case 56: case 60: /* Shift. Holding both sides toggles the picker once. */
            ev.virtual_key = 0x10;
            ev.is_down = (mods & SNIP_MOD_SHIFT) != 0;
            if (_shiftDown && ev.is_down) return;
            _shiftDown = ev.is_down;
            break;
        case 58: case 61: /* Option */
            ev.virtual_key = 0x12;
            ev.is_down = (mods & SNIP_MOD_ALT) != 0;
            break;
        default:
            [super flagsChanged:event];
            return;
    }
    if (!macos_dialog_active()) {
        snip_core_on_key(&ev);
        [self refreshCursor];
    }
}

/* The caret and uncommitted text stay on a temporary layer. Neither can
 * enter an exported image, the undo history, or an OCR snapshot. */
- (void)syncTextInput {
    snip_rect_t c;
    if (!snip_core_text_caret(_displayIndex, &c)) {
        if (_input) {
            [_input removeFromSuperlayer];
            _input = nil;
            if (_markedString.length) {
                _markedString = nil;
                [self.inputContext discardMarkedText];
            }
        }
        return;
    }
    CGFloat height = MAX(10, (c.bottom - c.top) / (CGFloat)_scaleFactor);
    CGRect frame = CGRectMake(c.left / _scaleFactor, c.top / _scaleFactor, 1.5, height);
    if (_input && !_markedString.length && !_input.string && CGRectEqualToRect(_input.frame, frame)) return;
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    if (!_input) {
        _input = [CATextLayer layer];
        _input.contentsScale = _scaleFactor;
        _input.foregroundColor = NSColor.whiteColor.CGColor;
        _input.backgroundColor = NSColor.systemBlueColor.CGColor;
        _input.alignmentMode = kCAAlignmentCenter;
        [self.layer addSublayer:_input];
    }
    if (_markedString.length) {
        NSFont *font = [NSFont systemFontOfSize:MIN(24, MAX(13, height * 0.72))];
        _input.font = (__bridge CFTypeRef)font;
        _input.fontSize = font.pointSize;
        frame.size.height = ceil(font.pointSize * 1.4);
        frame.size.width = ceil([_markedString sizeWithAttributes:@{ NSFontAttributeName:font }].width) + 6;
        frame.origin.x = MAX(0, MIN(frame.origin.x, NSWidth(self.bounds) - frame.size.width));
        frame.origin.y = MAX(0, MIN(frame.origin.y, NSHeight(self.bounds) - frame.size.height));
    }
    _input.string = _markedString;
    _input.frame = frame;
    [CATransaction commit];
    [self.inputContext invalidateCharacterCoordinates];
}

/* NSTextInputClient: commit composed UTF-8 text from macOS IME into Zig core. */
- (void)insertText:(id)string replacementRange:(NSRange)replacementRange {
    (void)replacementRange;
    NSString *str = [string isKindOfClass:NSAttributedString.class] ? [string string] : string;
    _markedString = nil;
    if (str.length) {
        NSData *utf8 = [str dataUsingEncoding:NSUTF8StringEncoding];
        snip_core_on_text_input(utf8.bytes, utf8.length);
    } else {
        [self syncTextInput];
    }
}

- (void)setMarkedText:(id)string selectedRange:(NSRange)selectedRange replacementRange:(NSRange)replacementRange {
    (void)replacementRange;
    _markedString = [string isKindOfClass:NSAttributedString.class] ? [string string] : [string copy];
    _markedSelection = selectedRange;
    [self syncTextInput];
}

- (void)unmarkText {
    /* An input method can finalize the marked string without replacing it. */
    if (_markedString.length) [self insertText:_markedString replacementRange:NSMakeRange(NSNotFound, 0)];
}

- (NSRange)selectedRange {
    return _markedString.length ? _markedSelection : NSMakeRange(0, 0);
}

- (NSRange)markedRange {
    return _markedString.length ? NSMakeRange(0, _markedString.length) : NSMakeRange(NSNotFound, 0);
}

- (BOOL)hasMarkedText {
    return _markedString.length > 0;
}

- (NSAttributedString *)attributedSubstringForProposedRange:(NSRange)range actualRange:(NSRangePointer)actualRange {
    if (range.location >= _markedString.length) return nil;
    range = NSIntersectionRange(range, self.markedRange);
    if (actualRange) *actualRange = range;
    return [[NSAttributedString alloc] initWithString:[_markedString substringWithRange:range]];
}

- (NSArray<NSAttributedStringKey> *)validAttributesForMarkedText {
    return @[];
}

- (NSInteger)windowLevel {
    return self.window.level;
}

- (NSRect)firstRectForCharacterRange:(NSRange)range actualRange:(NSRangePointer)actualRange {
    if (actualRange) *actualRange = range;
    if (!_input) return NSZeroRect;
    return [self.window convertRectToScreen:[self convertRect:_input.frame toView:nil]];
}

- (NSUInteger)characterIndexForPoint:(NSPoint)point {
    (void)point;
    return 0;
}

- (void)doCommandBySelector:(SEL)selector {
    /* A Return interpreted while composing may arrive as a selector. It
     * accepts the candidate only. Plain Return goes directly to the core. */
    if (selector == @selector(insertNewline:)) [self unmarkText];
}

@end

/* Borderless panel subclass allowing key focus without activating title bars. */
@interface SnipOverlayPanel : NSPanel
@end

@implementation SnipOverlayPanel
- (void)becomeKeyWindow {
    [super becomeKeyWindow];
    overlay_engaged = YES;
}
- (BOOL)canBecomeKeyWindow {
    return YES;
}
- (BOOL)canBecomeMainWindow {
    return YES;
}
@end

/* AppKit selects its own level when a modal session begins. Lower every
 * capture window instead of trying to out-rank the window server. */
static unsigned dialog_depth;

bool macos_dialog_active(void) {
    return dialog_depth || NSApp.modalWindow != nil;
}

void macos_list_fonts(void (*add)(void *, const char *), void *user) {
    for (NSString *name in NSFontManager.sharedFontManager.availableFontFamilies) {
        if (![name hasPrefix:@"."] && name.UTF8String) add(user, name.UTF8String);
    }
}

static NSWindow *set_dialog_levels(BOOL presenting) {
    NSWindow *focus = nil;
    NSPoint mouse = presenting ? NSZeroPoint : NSEvent.mouseLocation;
    for (NSWindow *window in NSApp.windows) {
        if (![window isKindOfClass:SnipOverlayPanel.class]) continue;
        window.level = presenting ? NSNormalWindowLevel : NSStatusWindowLevel;
        if (!presenting && window.visible && (!focus || NSPointInRect(mouse, window.frame))) focus = window;
    }
    macos_ocr_set_dialog(presenting);
    return focus;
}

/* Save panels may live in another process. Let AppKit run them normally.
 * A nested error or a display change can close the original owner. */
NSModalResponse macos_run_dialog(id dialog) {
    NSWindow *owner = NSApp.keyWindow;
    if (dialog_depth++ == 0) {
        set_dialog_levels(YES);
        [NSCursor.arrowCursor set];
        [NSApp activate];
    }
    NSModalResponse result;
    @try {
        if ([dialog isKindOfClass:NSColorPanel.class]) {
            @try {
                result = [NSApp runModalForWindow:dialog];
            } @finally {
                [dialog orderOut:nil];
            }
        } else result = [dialog runModal];
    } @finally {
        if (--dialog_depth == 0) {
            NSWindow *fallback = set_dialog_levels(NO);
            if (![owner isKindOfClass:SnipOverlayPanel.class] || !owner.visible) owner = fallback;
            if (owner) {
                [owner makeKeyAndOrderFront:nil];
                [(SnipOverlayView *)owner.contentView refreshCursor];
            }
        }
    }
    return result;
}

bool macos_confirm_exit(void *ctx, snip_exit_source_t source, bool editing) {
    (void)ctx;
    if (macos_dialog_active()) return false;
    NSAlert *alert = [NSAlert new];
    alert.messageText = macos_label(editing ? "Discard changes and leave the editor?" : "Leave this capture?");
    [alert addButtonWithTitle:macos_label(editing ? "Keep editing" : "Keep capturing")];
    [alert addButtonWithTitle:macos_label("Leave")];
    if (source != SNIP_EXIT_CLOSE) {
        alert.showsSuppressionButton = YES;
        alert.suppressionButton.title = macos_label(source == SNIP_EXIT_RIGHT ?
            "Confirm exit with a right click" : "Confirm next time I exit with Esc");
        alert.suppressionButton.state = NSControlStateValueOn;
    }
    alert.window.appearance = [NSAppearance appearanceNamed:snip_core_is_dark_theme() ?
        NSAppearanceNameDarkAqua : NSAppearanceNameAqua];

    /* Return and Escape must both preserve the capture. An NSButton can
     * only have one key equivalent, so handle Escape in this alert alone. */
    id keys = [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown handler:^NSEvent *(NSEvent *e) {
        if (NSApp.modalWindow == alert.window && e.keyCode == 53) {
            [NSApp stopModalWithCode:NSModalResponseCancel];
            return nil;
        }
        return e;
    }];
    NSModalResponse result;
    @try {
        result = macos_run_dialog(alert);
    } @finally {
        if (keys) [NSEvent removeMonitor:keys];
    }
    if (NSApp.currentEvent.type == NSEventTypeLeftMouseUp) {
        leave_time = NSApp.currentEvent.timestamp;
        leave_point = NSEvent.mouseLocation;
    }
    if (source != SNIP_EXIT_CLOSE && alert.suppressionButton.state == NSControlStateValueOff &&
        !snip_core_disable_exit_ask(source)) macos_notice(macos_label("Save failed"));
    return result == NSAlertSecondButtonReturn;
}

/* Keep the swatch and its buttons in one key window. A second modal alert
 * would own keyboard focus and could hide behind the system color panel. */
bool macos_choose_color(void *ctx, uint32_t *rgb) {
    (void)ctx;
    if (!rgb || macos_dialog_active()) return false;
    NSColorPanel *panel = NSColorPanel.sharedColorPanel;
    NSView *accessory = panel.accessoryView;
    BOOL alpha = panel.showsAlpha;
    BOOL hide = panel.hidesOnDeactivate;
    NSWindowCollectionBehavior behavior = panel.collectionBehavior;
    NSWindowLevel level = panel.level;
    NSColor *previous = panel.color;

    NSButton *cancel = [NSButton buttonWithTitle:macos_label("Cancel") target:NSApp action:@selector(abortModal)];
    NSButton *accept = [NSButton buttonWithTitle:macos_label("OK") target:NSApp action:@selector(stopModal)];
    cancel.keyEquivalent = @"\033";
    accept.keyEquivalent = @"\r";
    NSStackView *buttons = [NSStackView stackViewWithViews:@[cancel, accept]];
    buttons.edgeInsets = NSEdgeInsetsMake(4, 8, 8, 8);
    [buttons setFrameSize:buttons.fittingSize];
    panel.accessoryView = buttons;
    panel.showsAlpha = NO;
    panel.hidesOnDeactivate = NO;
    panel.collectionBehavior = NSWindowCollectionBehaviorMoveToActiveSpace | NSWindowCollectionBehaviorFullScreenAuxiliary;
    panel.color = [NSColor colorWithSRGBRed:((*rgb >> 16) & 255) / 255.0
                                    green:((*rgb >> 8) & 255) / 255.0
                                     blue:(*rgb & 255) / 255.0 alpha:1.0];
    NSScreen *screen = NSApp.keyWindow.screen ?: NSScreen.mainScreen;
    NSRect work = screen.visibleFrame;
    if (!NSContainsRect(work, panel.frame)) {
        NSRect frame = panel.frame;
        frame.origin = NSMakePoint(NSMidX(work) - NSWidth(frame) / 2, NSMidY(work) - NSHeight(frame) / 2);
        [panel setFrame:[panel constrainFrameRect:frame toScreen:screen] display:NO];
    }

    NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
    id close = [center addObserverForName:NSWindowWillCloseNotification object:panel queue:nil usingBlock:^(NSNotification *note) {
        if (NSApp.modalWindow == note.object) [NSApp stopModalWithCode:NSModalResponseCancel];
    }];
    /* The shared panel can consume Return without forwarding a button's
     * key equivalent. Leave edits and input method composition to AppKit. */
    id keys = [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown handler:^NSEvent *(NSEvent *event) {
        if (event.window != panel || NSApp.modalWindow != panel || panel.attachedSheet) return event;
        NSEventModifierFlags mods = event.modifierFlags & (NSEventModifierFlagCommand | NSEventModifierFlagShift |
                                                         NSEventModifierFlagControl | NSEventModifierFlagOption);
        BOOL editing = [panel.firstResponder isKindOfClass:NSTextView.class];
        if (editing && [(NSTextView *)panel.firstResponder hasMarkedText]) return event;
        if ((!mods && event.keyCode == 53) ||
            (mods == NSEventModifierFlagCommand && (event.keyCode == 13 || event.keyCode == 47))) {
            [NSApp stopModalWithCode:NSModalResponseCancel];
        } else if (!editing && !mods && (event.keyCode == 36 || event.keyCode == 76)) {
            [NSApp stopModal];
        } else return event;
        return nil;
    }];
    NSColor *color = nil;
    @try {
        if (macos_run_dialog(panel) == NSModalResponseStop)
            color = [panel.color colorUsingColorSpace:NSColorSpace.sRGBColorSpace];
    } @finally {
        [NSEvent removeMonitor:keys];
        [center removeObserver:close];
        panel.accessoryView = accessory;
        panel.showsAlpha = alpha;
        panel.hidesOnDeactivate = hide;
        panel.collectionBehavior = behavior;
        panel.level = level;
        if (!color) panel.color = previous;
    }
    if (!color) return false;
    *rgb = ((uint32_t)llround(color.redComponent * 255.0) << 16) |
           ((uint32_t)llround(color.greenComponent * 255.0) << 8) |
           (uint32_t)llround(color.blueComponent * 255.0);
    return true;
}

/* Create per-display overlay panels and populate their retained CALayer trees. */
bool macos_overlay_open(macos_context_t *mac) {
    assert(mac != NULL);
    if (macos_dialog_active()) return false;

    [CATransaction begin];
    [CATransaction setDisableActions:YES];

    NSPoint mouse = [NSEvent mouseLocation];
    int picker = snip_core_picker_mode();
    overlay_engaged = NO;
    NSPanel *focus = nil;
    NSNull *off = NSNull.null;
    NSDictionary *actions = @{
        @"position": off, @"bounds": off, @"frame": off, @"opacity": off,
        @"hidden": off, @"backgroundColor": off, @"contents": off
    };
    for (int32_t i = 0; i < mac->display_count; i++) {
        macos_display_slot_t *slot = &mac->slots[i];
        NSRect frame = slot->screen.frame;

        SnipOverlayPanel *panel = [[SnipOverlayPanel alloc]
            initWithContentRect:frame
                      styleMask:NSWindowStyleMaskBorderless
                        backing:NSBackingStoreBuffered
                          defer:NO];
        panel.level = NSStatusWindowLevel;
        panel.releasedWhenClosed = NO;
        panel.opaque = NO;
        panel.backgroundColor = picker == 2 ?
            [NSColor colorWithWhite:0 alpha:0.005] : NSColor.clearColor;
        panel.hasShadow = NO;
        panel.acceptsMouseMovedEvents = YES;
        panel.collectionBehavior =
            NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary;

        SnipOverlayView *view = [[SnipOverlayView alloc] initWithFrame:NSMakeRect(0, 0, frame.size.width, frame.size.height)];
        view.displayIndex = i;
        view.scaleFactor = slot->scale_factor;
        if (mac->display_count > 1 && (picker == 1 || picker == 2)) view.picker = mac;

        /* Create an explicit layer-hosting root CALayer so view.layer is guaranteed non-nil. */
        CALayer *root = [CALayer layer];
        root.frame = CGRectMake(0, 0, frame.size.width, frame.size.height);
        root.geometryFlipped = YES;
        root.contentsScale = slot->scale_factor;
        view.layer = root;
        view.wantsLayer = YES;
        panel.contentView = view;

        slot->overlay_panel = (__bridge_retained void *)panel;
        slot->root_layer = (__bridge void *)root;

        for (int32_t k = 0; k < SNIP_LAYER_COUNT; k++) {
            CALayer *layer = k == SNIP_LAYER_FRAME_TOP ? [CAShapeLayer layer] : [CALayer layer];
            layer.contentsScale = slot->scale_factor;
            layer.contentsGravity = kCAGravityResize;
            layer.actions = actions;
            layer.hidden = YES;
            [root addSublayer:layer];
            slot->layers[k] = (__bridge void *)layer;
        }

        [panel orderFrontRegardless];
        [panel makeFirstResponder:view];
        if (i == 0 || NSPointInRect(mouse, frame)) focus = panel;
    }

    if (mac->first.start) mac->first.ready = CACurrentMediaTime();
    [focus makeKeyAndOrderFront:nil];
    [CATransaction commit];
    [NSApp activateIgnoringOtherApps:YES];
    if (mac->first.start && focus.keyWindow) mac->first.focused = CACurrentMediaTime();

    /* macOS can decline activation while another app is receiving input.
     * Never leave a fresh, unfocused overlay covering the desktop. A weak
     * owner keeps this one-shot check from affecting a later capture. */
    if (!overlay_engaged) {
        __weak NSPanel *owner = focus;
        [NSTimer scheduledTimerWithTimeInterval:0.8 repeats:NO block:^(NSTimer *timer) {
            (void)timer;
            NSPanel *panel = owner;
            if (overlay_engaged || !panel.visible || macos_dialog_active()) return;
            if (NSApp.active) [panel makeKeyAndOrderFront:nil];
            if (!overlay_engaged && !panel.keyWindow) snip_core_cancel_capture();
        }];
    }

    /* Synthesize initial pointer move so magnifier and snap show immediately. */
    for (int32_t i = 0; i < mac->display_count; i++) {
        macos_display_slot_t *slot = &mac->slots[i];
        NSRect f = slot->screen.frame;
        if (NSPointInRect(mouse, f)) {
            snip_pointer_event_t ev;
            memset(&ev, 0, sizeof(ev));
            ev.display_index = i;
            ev.kind = SNIP_POINTER_MOVE;
            ev.x = (int32_t)floor((mouse.x - f.origin.x) * slot->scale_factor);
            ev.y = (int32_t)floor((f.origin.y + f.size.height - mouse.y) * slot->scale_factor);
            __weak NSPanel *owner = focus;
            dispatch_async(dispatch_get_main_queue(), ^{
                NSPanel *panel = owner;
                if (!panel.visible || overlay_dragging || macos_dialog_active()) return;
                snip_core_on_pointer(&ev);
                [(SnipOverlayView *)panel.contentView refreshCursor];
            });
            break;
        }
    }
    return true;
}

/* Close and release all active overlay panels and sublayers. */
void macos_overlay_close(macos_context_t *mac) {
    assert(mac != NULL);
    overlay_dragging = NO;
    for (int32_t i = 0; i < mac->display_count; i++) {
        macos_display_slot_t *slot = &mac->slots[i];
        if (slot->overlay_panel != NULL) {
            NSPanel *panel = (__bridge_transfer NSPanel *)slot->overlay_panel;
            [panel orderOut:nil];
            [panel close];
            slot->overlay_panel = NULL;
        }
        slot->root_layer = NULL;
        for (int32_t k = 0; k < SNIP_LAYER_COUNT; k++) {
            slot->layers[k] = NULL;
        }
    }
}

/* Return the opaque handle for a retained compositor layer. */
snip_layer_handle_t macos_layer_get(void *ctx, int32_t display_index, snip_layer_kind_t kind) {
    (void)ctx;
    return encode_layer_handle(display_index, kind);
}

/* Bind a captured CGImage directly to a CALayer without copying pixels. */
void macos_layer_bind_texture(void *ctx, snip_layer_handle_t handle, void *tex, int32_t w, int32_t h) {
    (void)w;
    (void)h;
    macos_context_t *mac = (macos_context_t *)ctx;
    CALayer *layer = resolve_layer(mac, handle, NULL);
    if (layer != nil && tex != NULL) {
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        layer.contents = (__bridge id)(CGImageRef)tex;
        [CATransaction commit];
    }
}

/* Assign a solid premultiplied BGRA color to a CALayer (zero texture upload). */
void macos_layer_set_solid(void *ctx, snip_layer_handle_t handle, uint32_t premul_bgra) {
    macos_context_t *mac = (macos_context_t *)ctx;
    CALayer *layer = resolve_layer(mac, handle, NULL);
    if (layer == nil) {
        return;
    }

    CGFloat a = (CGFloat)((premul_bgra >> 24) & 0xFF) / 255.0;
    CGFloat r = (CGFloat)((premul_bgra >> 16) & 0xFF) / 255.0;
    CGFloat g = (CGFloat)((premul_bgra >> 8) & 0xFF) / 255.0;
    CGFloat b = (CGFloat)(premul_bgra & 0xFF) / 255.0;
    CGColorRef color = CGColorCreateSRGB(r, g, b, a);

    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    layer.backgroundColor = color;
    [CATransaction commit];
    CGColorRelease(color);
}

/* Upload BGRA pixel data to a retained CALayer contents surface. */
void macos_layer_upload_dirty(void *ctx,
                              snip_layer_handle_t handle,
                              snip_rect_t dirty_rect,
                              const uint32_t *pixels_bgra,
                              int32_t full_width,
                              int32_t full_height,
                              int32_t stride_pixels) {
    macos_context_t *mac = (macos_context_t *)ctx;
    int32_t index;
    CALayer *layer = resolve_layer(mac, handle, &index);
    if (!layer || !pixels_bgra || full_width <= 0 || full_height <= 0 || stride_pixels < full_width) return;
    if ((handle & 0xffff) == SNIP_LAYER_CANVAS) {
        /* A CALayer retains its CGImage beyond this call. Copy just the
         * affected tiles, keeping contents and frames in one transaction. */
        macos_display_slot_t *slot = &mac->slots[index];
        const int side = 256;
        if ((int64_t)full_width * full_height > 4 * side * side) {
            int cols = (full_width + side - 1) / side, rows = (full_height + side - 1) / side;
            CGFloat scale = layer.contentsScale;
            NSArray<CALayer *> *tiles = layer.sublayers;
            [CATransaction begin];
            [CATransaction setDisableActions:YES];
            if (tiles.count != (NSUInteger)(rows * cols) ||
                lround(layer.bounds.size.width * scale) != full_width ||
                lround(layer.bounds.size.height * scale) != full_height) {
                memset(slot->uploaded_tiles, 0, sizeof slot->uploaded_tiles);
                layer.contents = nil;
                layer.sublayers = nil;
                for (int y = 0; y < full_height; y += side) {
                    for (int x = 0; x < full_width; x += side) {
                        CALayer *tile = [CALayer layer];
                        tile.actions = layer.actions;
                        tile.contentsScale = scale;
                        tile.frame = CGRectMake(x / scale, y / scale, MIN(side, full_width - x) / scale,
                                                 MIN(side, full_height - y) / scale);
                        [layer addSublayer:tile];
                    }
                }
                tiles = layer.sublayers;
                dirty_rect = (snip_rect_t){0, 0, full_width, full_height};
            }
            for (int r = MAX(0, dirty_rect.top) / side; r < rows && r * side < dirty_rect.bottom; ++r) {
                for (int c = MAX(0, dirty_rect.left) / side; c < cols && c * side < dirty_rect.right; ++c) {
                    unsigned tile = (unsigned)(r * cols + c);
                    uint64_t bit = UINT64_C(1) << (tile % 64);
                    bool tracked = tile / 64 < sizeof slot->uploaded_tiles / sizeof(uint64_t);
                    if (tracked && (slot->uploaded_tiles[tile / 64] & bit)) continue;
                    int x = c * side, y = r * side;
                    CGImageRef img = macos_create_cgimage_from_bgra(pixels_bgra + (size_t)y * stride_pixels + x,
                        MIN(side, full_width - x), MIN(side, full_height - y), stride_pixels);
                    if (!img) continue;
                    tiles[tile].contents = (__bridge id)img;
                    if (tracked) slot->uploaded_tiles[tile / 64] |= bit;
                    CGImageRelease(img);
                }
            }
            [CATransaction commit];
            return;
        }
        if (layer.sublayers.count) layer.sublayers = nil;
    }
    CGImageRef img = macos_create_cgimage_from_bgra(pixels_bgra, full_width, full_height, stride_pixels);
    if (img == NULL) {
        return;
    }
    layer.contents = (__bridge id)img;
    CGImageRelease(img);
}

/* Reposition or hide a CALayer with implicit animations disabled (zero upload). */
void macos_layer_set_box(void *ctx,
                         snip_layer_handle_t handle,
                         snip_rect_t frame,
                         uint8_t opacity,
                         bool visible) {
    macos_context_t *mac = (macos_context_t *)ctx;
    int32_t disp_idx = 0;
    CALayer *layer = resolve_layer(mac, handle, &disp_idx);
    if (!layer || (!visible && layer.hidden)) return;

    CGFloat inv_scale = 1.0 / (CGFloat)mac->slots[disp_idx].scale_factor;
    CGRect pt_rect = CGRectMake((CGFloat)frame.left * inv_scale,
                                (CGFloat)frame.top * inv_scale,
                                (CGFloat)(frame.right - frame.left) * inv_scale,
                                (CGFloat)(frame.bottom - frame.top) * inv_scale);

    /* The layer tree disables these actions at creation. Let all updates
     * share the same transaction until macos_layer_commit. */
    if (layer.hidden == visible) layer.hidden = !visible;
    float alpha = (float)opacity / 255.0f;
    if (layer.opacity != alpha) layer.opacity = alpha;
    if (visible) layer.frame = pt_rect;
}

/* Keep the original display untouched. A path clips the annotation plane
 * and punches the same four-corner hole in the dim layer. */
static void sync_rotation(macos_display_slot_t *slot, int32_t index) {
    snip_point_t points[4];
    CALayer *dim = (__bridge CALayer *)slot->layers[SNIP_LAYER_DIM_TOP];
    CAShapeLayer *frame = (__bridge CAShapeLayer *)slot->layers[SNIP_LAYER_FRAME_TOP];
    CALayer *canvas = (__bridge CALayer *)slot->layers[SNIP_LAYER_CANVAS];
    bool active = snip_core_rotation(index, points);
    if (!active && !dim.mask) return;
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    if (!active) {
        dim.mask = nil;
        canvas.mask = nil;
        frame.path = nil;
        frame.backgroundColor = frame.strokeColor;
        [CATransaction commit];
        return;
    }
    CGFloat scale = slot->scale_factor;
    CGMutablePathRef shape = CGPathCreateMutable();
    CGPathMoveToPoint(shape, NULL, points[0].x / scale, points[0].y / scale);
    for (int i = 1; i < 4; ++i) CGPathAddLineToPoint(shape, NULL, points[i].x / scale, points[i].y / scale);
    CGPathCloseSubpath(shape);
    if (!dim.mask) {
        frame.strokeColor = frame.backgroundColor;
        frame.backgroundColor = nil;
        frame.fillColor = nil;
        frame.lineWidth = 1.5;
    }
    frame.path = shape;
    frame.frame = dim.frame;
    frame.hidden = NO;
    for (int i = 0; i < 2; i++) {
        CALayer *layer = i ? canvas : dim;
        CAShapeLayer *mask = (CAShapeLayer *)layer.mask ?: [CAShapeLayer layer];
        mask.frame = layer.bounds;
        mask.contentsScale = scale;
        mask.fillRule = kCAFillRuleEvenOdd;
        CGMutablePathRef clip = CGPathCreateMutable();
        if (!i) CGPathAddRect(clip, NULL, layer.bounds);
        CGAffineTransform offset = CGAffineTransformMakeTranslation(-layer.frame.origin.x, -layer.frame.origin.y);
        CGPathAddPath(clip, &offset, shape);
        mask.path = clip;
        CGPathRelease(clip);
        if (!layer.mask) layer.mask = mask;
    }
    CGPathRelease(shape);
    [CATransaction commit];
}

/* Flush queued CoreAnimation layer mutations atomically. */
void macos_layer_commit(void *ctx) {
    macos_context_t *mac = ctx;
    for (int32_t i = 0; i < mac->display_count; ++i) {
        memset(mac->slots[i].uploaded_tiles, 0, sizeof mac->slots[i].uploaded_tiles);
        sync_rotation(&mac->slots[i], i);
        NSPanel *panel = (__bridge NSPanel *)mac->slots[i].overlay_panel;
        [(SnipOverlayView *)panel.contentView syncTextInput];
    }
    [CATransaction flush];
    /* AppKit activates the overlay before the first shared layer commit.
     * Report CPU submission time only, never infer focus after a refusal. */
    if (mac->first.start) {
        if (mac->first.focused) mac->first.painted = CACurrentMediaTime();
        mac->last = mac->first;
        mac->first.start = 0;
    }
}
