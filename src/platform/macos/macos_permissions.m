/*
 * macos_permissions.m
 *
 * Native privacy controls and a non-activating guide beside System Settings.
 */

#import "macos_platform.h"
#import <ApplicationServices/ApplicationServices.h>

bool macos_has_screen_permission(macos_context_t *mac) {
    (void)mac;
    return CGPreflightScreenCaptureAccess();
}

bool macos_has_accessibility_permission(void) {
    return AXIsProcessTrusted();
}

static BOOL prompt_only(void) {
    if (@available(macOS 27.3, *)) return YES;
    return NO;
}

static NSString *access_title(void) {
    if (prompt_only()) return macos_label("System & App Protection Override");
    if (@available(macOS 27, *)) return macos_label("Device Control and Data Access");
    return macos_label("Accessibility");
}

static NSTextField *label(NSView *parent, NSRect frame, NSString *text, CGFloat size, BOOL bold) {
    NSTextField *field = [NSTextField wrappingLabelWithString:text];
    field.frame = frame;
    field.font = [NSFont systemFontOfSize:size weight:bold ? NSFontWeightSemibold : NSFontWeightRegular];
    if (!bold) field.textColor = NSColor.secondaryLabelColor;
    [parent addSubview:field];
    return field;
}

static NSButton *button(NSView *parent, NSRect frame, NSString *title, id target, SEL action) {
    NSButton *btn = [NSButton buttonWithTitle:title target:target action:action];
    btn.frame = frame;
    [parent addSubview:btn];
    return btn;
}

/* The whole tile is the drag source, including its icon and labels. */
@interface SnipAppTile : NSView <NSDraggingSource>
@end

@implementation SnipAppTile
- (NSView *)hitTest:(NSPoint)p { return [super hitTest:p] ? self : nil; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { (void)event; return YES; }
- (void)resetCursorRects { [self addCursorRect:self.bounds cursor:NSCursor.openHandCursor]; }
- (void)mouseDown:(NSEvent *)event { (void)event; [NSCursor.closedHandCursor set]; }
- (void)mouseUp:(NSEvent *)event { (void)event; [NSCursor.openHandCursor set]; }
- (NSDragOperation)draggingSession:(NSDraggingSession *)session sourceOperationMaskForDraggingContext:(NSDraggingContext)context {
    (void)session;
    return context == NSDraggingContextOutsideApplication ? NSDragOperationCopy | NSDragOperationLink : NSDragOperationNone;
}
- (void)mouseDragged:(NSEvent *)event {
    NSURL *url = NSBundle.mainBundle.bundleURL;
    if (![url.pathExtension isEqualToString:@"app"]) return;
    NSDraggingItem *item = [[NSDraggingItem alloc] initWithPasteboardWriter:url];
    NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
    [item setDraggingFrame:NSMakeRect(p.x - 24, p.y - 24, 48, 48) contents:NSApp.applicationIconImage];
    [self beginDraggingSessionWithItems:@[item] event:event source:self];
}
@end

/* Core Graphics uses the top left of the first display as its origin. */
static NSRect settings_window(pid_t pid) {
    NSArray *list = CFBridgingRelease(CGWindowListCopyWindowInfo(
        kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID));
    for (NSDictionary *w in list) {
        if ([w[(__bridge NSString *)kCGWindowOwnerPID] intValue] != pid ||
            [w[(__bridge NSString *)kCGWindowLayer] intValue] != 0) continue;
        CGRect rect;
        if (!CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)w[(__bridge NSString *)kCGWindowBounds], &rect) ||
            rect.size.width < 480 || rect.size.height < 300) continue;
        rect.origin.y = NSMaxY(NSScreen.screens.firstObject.frame) - CGRectGetMaxY(rect);
        return rect;
    }
    return NSZeroRect;
}

/* Prefer the space under the list, then the sides, then its lower edge. */
static NSRect guide_frame(NSRect box, NSSize size) {
    NSRect area = NSScreen.mainScreen.visibleFrame;
    CGFloat largest = 0;
    for (NSScreen *screen in NSScreen.screens) {
        NSRect part = NSIntersectionRect(screen.frame, box);
        CGFloat overlap = NSWidth(part) * NSHeight(part);
        if (overlap > largest) {
            largest = overlap;
            area = screen.visibleFrame;
        }
    }
    CGFloat x = NSMidX(box) + 110 - size.width / 2;
    CGFloat y = NSMinY(box) - 10 - size.height;
    if (y < NSMinY(area)) {
        y = NSMidY(box) - size.height / 2;
        if (NSMaxX(box) + 10 + size.width <= NSMaxX(area)) x = NSMaxX(box) + 10;
        else if (NSMinX(box) - 10 - size.width >= NSMinX(area)) x = NSMinX(box) - 10 - size.width;
        else y = NSMinY(box) + 10;
    }
    return NSMakeRect(round(MAX(NSMinX(area), MIN(x, NSMaxX(area) - size.width))),
                      round(MAX(NSMinY(area), MIN(y, NSMaxY(area) - size.height))), size.width, size.height);
}

@interface SnipPermissions : NSView {
    NSTextField *status[2];
    NSButton *allow[2];
    NSButton *restart;
    NSTimer *watch;
    NSPanel *guide;
    NSInteger target;
    double lastSeen;
    BOOL attempted[2];
    BOOL granted[2];
}
- (void)stop;
@end

@implementation SnipPermissions
- (BOOL)isFlipped { return YES; }

- (instancetype)initWithFrame:(NSRect)frame {
    if (!(self = [super initWithFrame:frame])) return nil;
    CGFloat width = NSWidth(frame);
    label(self, NSMakeRect(0, 1, width, 38),
          macos_label("Allow screen recording to capture your screen. You can change access in System Settings at any time."), 13, NO);
    for (int i = 0; i < 2; i++) {
        NSBox *box = [[NSBox alloc] initWithFrame:NSMakeRect(0, 47 + 121 * i, width, 108)];
        box.boxType = NSBoxCustom;
        box.titlePosition = NSNoTitle;
        box.contentViewMargins = NSZeroSize;
        box.cornerRadius = 12;
        box.borderColor = NSColor.separatorColor;
        box.fillColor = NSColor.controlBackgroundColor;
        [self addSubview:box];
        NSView *row = box.contentView;
        NSString *title = i ? access_title() : macos_label("Screen Recording");
        NSImageView *icon = [[NSImageView alloc] initWithFrame:NSMakeRect(16, 61, 28, 28)];
        icon.image = [NSImage imageWithSystemSymbolName:i ? @"accessibility" : @"rectangle.dashed.badge.record" accessibilityDescription:nil];
        if (!icon.image) icon.image = [NSImage imageWithSystemSymbolName:@"display" accessibilityDescription:nil];
        icon.symbolConfiguration = [NSImageSymbolConfiguration configurationWithPointSize:22 weight:NSFontWeightRegular];
        icon.contentTintColor = NSColor.controlAccentColor;
        [row addSubview:icon];
        label(row, NSMakeRect(56, 67, width - 70, 23), title, 15, YES);
        NSString *purpose = i ?
            macos_label("Optional for top row keys, control detection and automatic scrolling.") :
            macos_label("Required for screenshots, color picking, scrolling capture and recording.");
        label(row, NSMakeRect(56, 30, width - 175, 36), purpose, 12, NO);
        status[i] = label(row, NSMakeRect(56, 9, width - 175, 20), @"", 12, YES);
        allow[i] = button(row, NSMakeRect(width - 116, 30, 104, 32), @"", self, @selector(open:));
        allow[i].tag = i;
        allow[i].accessibilityLabel = title;
    }
    label(self, NSMakeRect(0, 300, width, 48),
          macos_label("Follow the floating guide in System Settings. If the app is already listed, turn on its switch. If a previous build is listed, remove it and add this copy."), 12, NO);
    button(self, NSMakeRect(-6, 359, 184, 32), macos_label("Show in Finder"), self, @selector(reveal:));
    restart = button(self, NSMakeRect(width - 188, 359, 192, 32), macos_label("Restart to recheck"), self, @selector(relaunch:));
    restart.hidden = YES;
    [self refresh];
    return self;
}

- (void)refresh {
    for (int i = 0; i < 2; i++) {
        BOOL ok = i ? macos_has_accessibility_permission() : macos_has_screen_permission(NULL);
        if (status[i].stringValue.length && granted[i] == ok) continue;
        if (granted[i] && !ok) attempted[i] = YES;
        granted[i] = ok;
        status[i].textColor = ok ? NSColor.systemGreenColor : i ? NSColor.secondaryLabelColor : NSColor.systemOrangeColor;
        status[i].stringValue = ok ? macos_label("Allowed") :
            macos_label("Not allowed");
        allow[i].title = ok ? macos_label("Manage…") : attempted[i] ?
            macos_label("Try again…") : macos_label("Allow…");
        allow[i].bezelColor = ok || i ? nil : NSColor.controlAccentColor;
        if (i) macos_sync_event_tap();
    }
}

- (void)schedule {
    [watch invalidate];
    watch = [NSTimer timerWithTimeInterval:guide ? 0.3 : 1.5 target:self selector:@selector(check:) userInfo:nil repeats:YES];
    watch.tolerance = guide ? 0.05 : 0.4;
    [NSRunLoop.mainRunLoop addTimer:watch forMode:NSRunLoopCommonModes];
}

- (void)viewDidMoveToWindow {
    [super viewDidMoveToWindow];
    if (self.window) [self schedule];
    else [self stop];
}

- (void)stop {
    [watch invalidate];
    watch = nil;
    [guide orderOut:nil];
    guide = nil;
}

- (void)cancel:(id)sender {
    (void)sender;
    [self stop];
    [self schedule];
    [self refresh];
}

- (void)check:(NSTimer *)timer {
    (void)timer;
    [self refresh];
    if (!guide) return;
    if (granted[target]) {
        [self cancel:nil];
        if (!snip_core_is_capturing()) [self.window orderFront:nil];
        return;
    }
    NSRunningApplication *front = NSWorkspace.sharedWorkspace.frontmostApplication;
    NSRect box = [front.bundleIdentifier isEqualToString:@"com.apple.systempreferences"] ?
        settings_window(front.processIdentifier) : NSZeroRect;
    if (NSIsEmptyRect(box)) {
        [guide orderOut:nil];
        if (CACurrentMediaTime() - lastSeen > 5) [self cancel:nil];
        return;
    }
    lastSeen = CACurrentMediaTime();
    NSRect rect = guide_frame(box, guide.frame.size);
    if (!NSEqualRects(guide.frame, rect)) [guide setFrame:rect display:YES];
    if (!guide.visible) [guide orderFrontRegardless];
}

- (void)reveal:(id)sender {
    (void)sender;
    [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:@[NSBundle.mainBundle.bundleURL]];
}

- (void)relaunch:(id)sender {
    (void)sender;
    NSAlert *alert = [NSAlert new];
    if (snip_core_is_capturing() || macos_record_state() || macos_long_active()) {
        alert.messageText = macos_label("Finish the current capture before restarting.");
        [alert beginSheetModalForWindow:self.window completionHandler:nil];
        return;
    }

    NSError *error = nil;
    if (macos_relaunch(@"--recheck-permissions", &error)) {
        [NSApp terminate:nil];
    } else {
        alert.messageText = error.localizedDescription;
        [alert beginSheetModalForWindow:self.window completionHandler:nil];
    }
}

- (void)open:(NSButton *)sender {
    [self cancel:nil];
    target = sender.tag;
    BOOL prompt = target && prompt_only();
    if (!granted[target]) {
        if (prompt) {
            NSDictionary *opts = @{ (__bridge NSString *)kAXTrustedCheckOptionPrompt: @YES };
            AXIsProcessTrustedWithOptions((__bridge CFDictionaryRef)opts);
        }
        attempted[target] = YES;
        status[target].stringValue = @"";
        if (!target) restart.hidden = NO;
        [self refresh];
    }
    NSString *url = target ?
        @"x-apple.systempreferences:com.apple.settings.PrivacySecurity.extension?Privacy_Accessibility" :
        @"x-apple.systempreferences:com.apple.settings.PrivacySecurity.extension?Privacy_ScreenCapture";
    if (![NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:url]]) {
        status[target].stringValue = macos_label("Could not open System Settings");
        return;
    }
    if (granted[target]) return;
    guide = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 360, 98)
        styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
        backing:NSBackingStoreBuffered defer:NO];
    guide.level = NSFloatingWindowLevel;
    guide.opaque = NO;
    guide.hasShadow = YES;
    guide.backgroundColor = NSColor.clearColor;
    guide.hidesOnDeactivate = NO;
    guide.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary;
    NSVisualEffectView *glass = [[NSVisualEffectView alloc] initWithFrame:guide.contentView.bounds];
    glass.material = NSVisualEffectMaterialPopover;
    glass.state = NSVisualEffectStateActive;
    glass.wantsLayer = YES;
    glass.layer.cornerRadius = 16;
    glass.layer.masksToBounds = YES;
    guide.contentView = glass;
    NSView *tile = prompt ? [NSView new] : [SnipAppTile new];
    tile.frame = NSMakeRect(0, 0, 332, 98);
    [glass addSubview:tile];
    NSImageView *icon = [[NSImageView alloc] initWithFrame:NSMakeRect(12, 21, 56, 56)];
    icon.image = NSApp.applicationIconImage;
    icon.imageScaling = NSImageScaleProportionallyUpOrDown;
    [tile addSubview:icon];
    label(tile, NSMakeRect(78, 60, 250, 22), @"sniplite.app", 14, YES);
    NSString *tip = prompt ? macos_label("Turn on sniplite in the list. If missing, ask again from Preferences.") :
        macos_label("Drag this app into the list and switch it on. Already listed? Just turn it on.");
    label(tile, NSMakeRect(78, 11, 250, 47), tip, 12, NO);
    NSButton *close = button(glass, NSMakeRect(330, 67, 24, 24), @"", self, @selector(cancel:));
    close.bordered = NO;
    close.image = [NSImage imageWithSystemSymbolName:@"xmark.circle.fill" accessibilityDescription:macos_label("Close")];
    lastSeen = CACurrentMediaTime();
    [self schedule];
}
@end

NSView *macos_permission_view(NSRect frame) {
    return [[SnipPermissions alloc] initWithFrame:frame];
}
