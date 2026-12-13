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

uint32_t macos_pref_key(unsigned short code);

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
static BOOL overlay_engaged;

/* Layer-hosted view forwarding mouse, wheel, keyboard, and IME text events to Zig core. */
@interface SnipOverlayView : NSView <NSTextInputClient> {
    BOOL _contextClick;
    CGFloat _wheel;
    NSRange _markedSelection;
    CATextLayer *_input;
    NSString *_markedString;
}
@property (nonatomic, assign) int32_t displayIndex;
@property (nonatomic, assign) float scaleFactor;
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
    if (macos_dialog_active()) return;
    if (kind == SNIP_POINTER_DOWN || kind == SNIP_POINTER_DOUBLE_CLICK) overlay_engaged = YES;
    NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
    snip_pointer_event_t ev = {
        .display_index = _displayIndex, .kind = kind, .button = button,
        .x = (int32_t)floor(p.x * _scaleFactor), .y = (int32_t)floor(p.y * _scaleFactor),
        .modifiers = translate_modifiers(event.modifierFlags)
    };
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
        [self.inputContext discardMarkedText];
        [self unmarkText];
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
        if ((key == 'A' || key == 'C' || key == 'X' || key == 'V') && snip_core_text_caret(_displayIndex, &caret)) {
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
    uint32_t key = macos_pref_key(event.keyCode);
    if (event.keyCode == 115) key = 36; // Home
    if (event.keyCode == 119) key = 35; // End

    /* Don't start composition for a tool shortcut or a size field. Once
     * composing, navigation and Enter belong to the input method. */
    BOOL printable = !(mods & (SNIP_MOD_CTRL | SNIP_MOD_SUPER)) && key != 35 && key != 36 && !(key >= 0x70 && key <= 0x87) &&
                     (code == SNIP_KEY_UNKNOWN || code >= SNIP_KEY_A);
    snip_rect_t caret;
    if (!_markedString.length && key == 'V' && (mods & (SNIP_MOD_CTRL | SNIP_MOD_SUPER)) && !(mods & SNIP_MOD_ALT) &&
        snip_core_text_caret(_displayIndex, &caret)) {
        NSString *text = [NSPasteboard.generalPasteboard stringForType:NSPasteboardTypeString];
        if (text.length) [self insertText:text replacementRange:NSMakeRange(NSNotFound, 0)];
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
    if (macos_dialog_active()) return;
    int mode = snip_core_picker_mode();
    if ((mode == 1 || mode == 2) && (event.keyCode == 56 || event.keyCode == 60) &&
        (event.modifierFlags & NSEventModifierFlagShift)) {
        snip_key_event_t ev = { self.displayIndex, SNIP_KEY_TAB, SNIP_MOD_SHIFT, true, 0x10 };
        snip_core_on_key(&ev);
    } else {
        [super flagsChanged:event];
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
    _markedString = nil;
    [self syncTextInput];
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
    (void)selector;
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

bool macos_confirm_exit(void *ctx) {
    (void)ctx;
    if (macos_dialog_active()) return false;
    NSAlert *alert = [NSAlert new];
    alert.messageText = macos_label("Leave this capture?");
    [alert addButtonWithTitle:macos_label("Leave")];
    [alert addButtonWithTitle:macos_label("Keep capturing")].keyEquivalent = @"\033";
    return macos_run_dialog(alert) == NSAlertFirstButtonReturn;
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
        panel.backgroundColor = snip_core_picker_mode() == 2 ?
            [NSColor colorWithWhite:0 alpha:0.005] : NSColor.clearColor;
        panel.hasShadow = NO;
        panel.acceptsMouseMovedEvents = YES;
        panel.collectionBehavior =
            NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary;

        SnipOverlayView *view = [[SnipOverlayView alloc] initWithFrame:NSMakeRect(0, 0, frame.size.width, frame.size.height)];
        view.displayIndex = i;
        view.scaleFactor = slot->scale_factor;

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

    [focus makeKeyAndOrderFront:nil];
    [CATransaction commit];
    [NSApp activateIgnoringOtherApps:YES];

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
                if (!panel.visible || macos_dialog_active()) return;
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
    (void)dirty_rect;
    macos_context_t *mac = (macos_context_t *)ctx;
    CALayer *layer = resolve_layer(mac, handle, NULL);
    if (layer == nil || pixels_bgra == NULL || full_width <= 0 || full_height <= 0) {
        return;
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
        sync_rotation(&mac->slots[i], i);
        NSPanel *panel = (__bridge NSPanel *)mac->slots[i].overlay_panel;
        [(SnipOverlayView *)panel.contentView syncTextInput];
    }
    [CATransaction flush];
}
