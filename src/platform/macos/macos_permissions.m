/*
 * macos_permissions.m
 *
 * Native privacy controls and a non-activating guide beside System Settings.
 */

#import "macos_platform.h"
#import <ApplicationServices/ApplicationServices.h>
#import <AVFoundation/AVFoundation.h>
#include <sys/stat.h>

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

static NSImageView *image(NSView *parent, NSRect rect, NSImage *icon) {
    NSImageView *view = [[NSImageView alloc] initWithFrame:rect];
    view.image = icon;
    view.imageScaling = NSImageScaleProportionallyUpOrDown;
    [parent addSubview:view];
    return view;
}

/* Finder can replace the bundle while the old process is still running.
 * Remember the launch file before the first capture or permission check. */
static struct stat launched;

void macos_permissions_init(void) {
    stat(NSBundle.mainBundle.executablePath.fileSystemRepresentation, &launched);
}

bool macos_app_replaced(void) {
    struct stat disk;
    return launched.st_ino && (stat(NSBundle.mainBundle.executablePath.fileSystemRepresentation, &disk) ||
        disk.st_dev != launched.st_dev || disk.st_ino != launched.st_ino ||
        disk.st_mtimespec.tv_sec != launched.st_mtimespec.tv_sec ||
        disk.st_mtimespec.tv_nsec != launched.st_mtimespec.tv_nsec);
}

static BOOL temporary_copy(NSURL *url) {
    NSNumber *readOnly = nil;
    [url getResourceValue:&readOnly forKey:NSURLVolumeIsReadOnlyKey error:nil];
    return readOnly.boolValue || [url.pathComponents containsObject:@"AppTranslocation"];
}

/* The whole blue area, including its icon and text, starts a file drag.
 * A drop only delivers a URL. Only the system checks can confirm access. */
@interface SnipAppTile : NSView <NSDraggingSource>
@property (nonatomic, weak) NSTextField *hint;
@end

@implementation SnipAppTile
- (NSView *)hitTest:(NSPoint)p { return [super hitTest:p] ? self : nil; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { (void)event; return YES; }
- (void)resetCursorRects { [self addCursorRect:self.bounds cursor:NSCursor.openHandCursor]; }
- (void)mouseDown:(NSEvent *)event {
    (void)event;
    self.alphaValue = 0.75;
    [NSCursor.closedHandCursor set];
}
- (void)mouseUp:(NSEvent *)event {
    (void)event;
    self.alphaValue = 1;
    [NSCursor.openHandCursor set];
}
- (NSDragOperation)draggingSession:(NSDraggingSession *)session sourceOperationMaskForDraggingContext:(NSDraggingContext)context {
    (void)session;
    return context == NSDraggingContextOutsideApplication ? NSDragOperationCopy | NSDragOperationLink | NSDragOperationGeneric : NSDragOperationNone;
}
- (void)draggingSession:(NSDraggingSession *)session endedAtPoint:(NSPoint)p operation:(NSDragOperation)op {
    (void)session;
    (void)p;
    self.alphaValue = 1;
    self.hint.stringValue = op ? macos_label("Turn on sniplite and follow the system prompts.") :
                                 macos_label("Already listed? Turn on sniplite.");
}
- (void)mouseDragged:(NSEvent *)event {
    NSURL *url = NSBundle.mainBundle.bundleURL;
    if (![url.pathExtension isEqualToString:@"app"] || macos_app_replaced()) return;
    NSDraggingItem *item = [[NSDraggingItem alloc] initWithPasteboardWriter:url];
    NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
    [item setDraggingFrame:NSMakeRect(p.x - 32, p.y - 32, 64, 64) contents:NSApp.applicationIconImage];
    self.hint.stringValue = macos_label("Drop in the app list.");
    [self beginDraggingSessionWithItems:@[item] event:event source:self];
}
@end

/* Enumerate only when acquiring the window. The cached ID is also checked
 * against its owner, layer and visibility after a close or a Space change. */
static CGRect settings_window(pid_t pid, CGWindowID *window) {
    CGWindowListOption options = *window ? kCGWindowListOptionIncludingWindow :
        kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements;
    NSArray *list = CFBridgingRelease(CGWindowListCopyWindowInfo(options, *window));
    for (NSDictionary *w in list) {
        if ([w[(__bridge NSString *)kCGWindowOwnerPID] intValue] != pid ||
            [w[(__bridge NSString *)kCGWindowLayer] intValue] != 0 ||
            ![w[(__bridge NSString *)kCGWindowIsOnscreen] boolValue]) continue;
        CGRect rect;
        if (!CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)w[(__bridge NSString *)kCGWindowBounds], &rect) ||
            rect.size.width < 480 || rect.size.height < 300) continue;
        *window = [w[(__bridge NSString *)kCGWindowNumber] unsignedIntValue];
        return rect;
    }
    *window = kCGNullWindowID;
    return CGRectZero;
}

/* Stay on the chosen side until it runs out of space. On narrow displays
 * use the sidebar, leaving the app list and add/remove controls uncovered. */
static NSPoint guide_origin(NSRect box, NSSize size, NSRect area, BOOL *right) {
    CGFloat leftX = NSMinX(box) - size.width - 10;
    CGFloat rightX = NSMaxX(box) + 10;
    if (rightX + size.width > NSMaxX(area)) *right = NO;
    else if (leftX < NSMinX(area)) *right = YES;
    CGFloat x = *right ? rightX : leftX;
    CGFloat y = NSMaxY(box) - MIN(220, NSHeight(box) * 0.5) - size.height * 0.5;
    return NSMakePoint(round(MAX(NSMinX(area), MIN(x, NSMaxX(area) - size.width))),
                       round(MAX(NSMinY(area), MIN(y, NSMaxY(area) - size.height))));
}

static NSRect work_area(NSRect box) {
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
    return NSInsetRect(area, 6, 6);
}

enum { ScreenAccess, ControlAccess, MicAccess, AccessCount };
enum { RowHeight = 90 };

@interface SnipPermissions : NSView {
    NSTextField *status[AccessCount], *help, *detail, *micName, *micHint;
    NSButton *allow[AccessCount], *restart;
    NSPanel *guide;
    NSImageView *arrow;
    NSTimer *watch, *follow;
    CGWindowID windowID;
    pid_t owner;
    double lastSeen, nextSample, movingUntil;
    CGRect previous;
    NSInteger target;
    BOOL attempted[2], granted[2], temporary, stale, right, confirmed;
    BOOL micAvailable, requesting;
    AVAuthorizationStatus micStatus;
}
- (void)stop;
@end

static void place_text(NSTextField *name, NSTextField *desc, CGFloat width, CGFloat y) {
    NSRect bounds = NSMakeRect(0, 0, width, 48);
    CGFloat h = ceil([name.cell cellSizeForBounds:bounds].height);
    CGFloat d = ceil([desc.cell cellSizeForBounds:bounds].height);
    CGFloat baseline = y + floor((RowHeight - h - d - 5) / 2);
    name.frame = NSMakeRect(60, baseline + d + 5, width, h);
    desc.frame = NSMakeRect(60, baseline, width, d);
}

@implementation SnipPermissions
- (BOOL)isFlipped { return YES; }

- (instancetype)initWithFrame:(NSRect)frame {
    if (!(self = [super initWithFrame:frame])) return nil;
    CGFloat width = NSWidth(frame);
    CGFloat height = RowHeight * AccessCount + 2;
    NSBox *box = [[NSBox alloc] initWithFrame:NSMakeRect(0, 0, width, height)];
    box.boxType = NSBoxCustom;
    box.titlePosition = NSNoTitle;
    box.contentViewMargins = NSZeroSize;
    box.cornerRadius = 12;
    box.borderColor = NSColor.separatorColor;
    box.fillColor = NSColor.controlBackgroundColor;
    [self addSubview:box];
    NSView *row = box.contentView;
    NSString *titles[] = {macos_label("Screen Recording"), access_title(), macos_label("Microphone")};
    NSString *symbols[] = {@"rectangle.dashed.badge.record", @"accessibility", @"mic"};
    NSColor *colors[] = {NSColor.systemBlueColor, NSColor.systemIndigoColor, NSColor.systemOrangeColor};
    for (int i = 0; i < AccessCount; i++) {
        CGFloat y = (AccessCount - i - 1) * RowHeight;
        if (y) {
            NSBox *line = [[NSBox alloc] initWithFrame:NSMakeRect(60, y, width - 76, 1)];
            line.boxType = NSBoxSeparator;
            [row addSubview:line];
        }
        NSImage *symbol = [NSImage imageWithSystemSymbolName:symbols[i] accessibilityDescription:nil];
        NSImageView *icon = image(row, NSMakeRect(16, y + 30, 30, 30), symbol);
        icon.symbolConfiguration = [NSImageSymbolConfiguration configurationWithPointSize:24 weight:NSFontWeightMedium];
        icon.contentTintColor = colors[i];
        NSTextField *name = label(row, NSZeroRect, titles[i], 14, YES);
        NSTextField *desc = label(row, NSZeroRect, @"", 12, NO);
        if (i == MicAccess) {
            micName = name;
            micHint = desc;
        } else {
            desc.stringValue = i ? macos_label("Optional for top row keys, control detection and automatic scrolling.") :
                macos_label("Required for screenshots, color picking, scrolling capture and recording.");
            place_text(name, desc, width - 198, y);
        }
        status[i] = label(row, NSMakeRect(width - 138, y + 52, 124, 18), @"", 12, YES);
        status[i].alignment = NSTextAlignmentCenter;
        allow[i] = button(row, NSMakeRect(width - 134, y + 14, 116, 32), @"", self, @selector(open:));
        allow[i].accessibilityLabel = titles[i];
        allow[i].accessibilityHelp = desc.stringValue;
    }

    NSURL *url = NSBundle.mainBundle.bundleURL;
    temporary = temporary_copy(url);
    micAvailable = [[NSBundle.mainBundle objectForInfoDictionaryKey:@"NSMicrophoneUsageDescription"] length] > 0;
    image(self, NSMakeRect(0, height + 20, 40, 40), NSApp.applicationIconImage);
    label(self, NSMakeRect(48, height + 19, width - 222, 20), url.lastPathComponent, 13, YES);
    NSTextField *path = label(self, NSMakeRect(48, height + 41, width - 222, 18), url.path.stringByAbbreviatingWithTildeInPath, 12, NO);
    path.lineBreakMode = NSLineBreakByTruncatingMiddle;
    path.toolTip = url.path;
    button(self, NSMakeRect(width - 166, height + 24, 166, 32), macos_label("Show in Finder"), self, @selector(reveal:));
    help = label(self, NSMakeRect(0, height + 82, width, 22), @"", 13, YES);
    detail = label(self, NSMakeRect(0, height + 108, width, 54), @"", 12, NO);
    restart = button(self, NSMakeRect(0, height + 166, 178, 32), macos_label("Restart to recheck"), self, @selector(relaunch:));
    [self refresh];
    return self;
}

/* Reading the status does not request access. Unbundled builds have no
 * purpose string and must never ask macOS to open the microphone. */
- (AVAuthorizationStatus)audioAuthorization {
    return [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio];
}

- (void)requestAudio:(void (^)(BOOL))completion {
    [AVCaptureDevice requestAccessForMediaType:AVMediaTypeAudio completionHandler:completion];
}

- (void)refreshMicrophone:(BOOL)force {
    AVAuthorizationStatus current = micAvailable ? [self audioAuthorization] : AVAuthorizationStatusNotDetermined;
    if (!force && current == micStatus) return;
    micStatus = current;
    BOOL ok = current == AVAuthorizationStatusAuthorized;
    BOOL restricted = current == AVAuthorizationStatusRestricted;
    NSTextField *state = status[MicAccess];
    NSButton *action = allow[MicAccess];
    state.stringValue = stale ? macos_label("Restart needed") : temporary ? macos_label("Install first") :
        !micAvailable ? macos_label("Unavailable") : restricted ? macos_label("Restricted") :
        ok ? macos_label("Allowed") : current == AVAuthorizationStatusDenied ? macos_label("Denied") : macos_label("Inactive");
    state.textColor = ok && !stale && !temporary ? NSColor.systemGreenColor : NSColor.secondaryLabelColor;
    action.enabled = micAvailable && !temporary && !stale && !restricted && !requesting;
    action.title = current == AVAuthorizationStatusNotDetermined ? macos_label("Allow…") : macos_label("Manage…");
    micHint.stringValue = restricted ? macos_label("Microphone access is restricted by system policy.") :
        macos_label("Optional to include your voice in screen recordings.");
    action.accessibilityHelp = [NSString stringWithFormat:@"%@ %@", state.stringValue, micHint.stringValue];
    place_text(micName, micHint, NSWidth(self.bounds) - 198, 0);
}

- (void)refresh {
    BOOL changed = macos_app_replaced();
    BOOL dirty = changed != stale;
    stale = changed;
    for (int i = 0; i < 2; i++) {
        BOOL ok = i ? macos_has_accessibility_permission() : macos_has_screen_permission(NULL);
        if (!dirty && status[i].stringValue.length && granted[i] == ok) continue;
        if (granted[i] && !ok) attempted[i] = YES;
        granted[i] = ok;
        dirty = YES;
        status[i].textColor = stale || temporary ? NSColor.secondaryLabelColor :
            ok ? NSColor.systemGreenColor : i ? NSColor.secondaryLabelColor : NSColor.systemOrangeColor;
        status[i].stringValue = stale ? macos_label("Restart needed") : temporary ? macos_label("Install first") :
            ok ? macos_label("Allowed") : macos_label("Inactive");
        allow[i].enabled = !temporary && !stale;
        allow[i].title = ok ? macos_label("Manage…") : attempted[i] ? macos_label("Try again…") : macos_label("Allow…");
        allow[i].bezelColor = ok || i || !allow[i].enabled ? nil : NSColor.controlAccentColor;
        if (i) macos_sync_event_tap();
    }
    [self refreshMicrophone:dirty];
    if (!dirty) return;
    BOOL ready = granted[0] && granted[1];
    help.hidden = detail.hidden = ready && !temporary && !stale;
    restart.hidden = temporary || (ready && !stale);
    help.stringValue = temporary ? macos_label("Install first") :
        stale ? macos_label("Restart needed") : macos_label("Switch already on?");
    detail.stringValue = temporary ? macos_label("Move sniplite to Applications and open it there before granting access.") :
        stale ? macos_label("The app was replaced. Restart to check the installed version.") :
        macos_label("Restart first. If access still fails, remove the old entry in System Settings and add this copy.");
}

/* The permissions page is event driven. Poll for changes only during a trip
 * to Settings. Never run permission checks at the animation frame rate. */
- (void)viewDidMoveToWindow {
    [super viewDidMoveToWindow];
    NSNotificationCenter *center = NSWorkspace.sharedWorkspace.notificationCenter;
    [center removeObserver:self];
    [self stop];
    if (self.window) {
        [center addObserver:self selector:@selector(activated:) name:NSWorkspaceDidActivateApplicationNotification object:nil];
        [self activated:nil];
    }
}

- (void)stop {
    [watch invalidate];
    [follow invalidate];
    watch = follow = nil;
    owner = 0;
    windowID = 0;
    [guide orderOut:nil];
    guide = nil;
    arrow = nil;
}

- (void)cancel:(id)sender {
    [self stop];
    [self refresh];
    if (sender && !snip_core_is_capturing()) {
        [self.window makeKeyAndOrderFront:nil];
        [NSApp activate];
    }
}

- (void)activated:(NSNotification *)note {
    NSRunningApplication *front = NSWorkspace.sharedWorkspace.frontmostApplication;
    pid_t pid = [front.bundleIdentifier isEqualToString:@"com.apple.systempreferences"] ? front.processIdentifier : 0;
    if (front.processIdentifier == getpid() && (note || !guide)) {
        [self cancel:nil];
        return;
    }
    [self observeSettings:pid];
}

- (void)observeSettings:(pid_t)pid {
    if (owner != pid) {
        owner = pid;
        windowID = 0;
        [follow invalidate];
        follow = nil;
        if (!pid) [guide orderOut:nil];
    }
    if (!pid && !guide) {
        [watch invalidate];
        watch = nil;
        return;
    }
    if (!watch) {
        watch = [NSTimer timerWithTimeInterval:0.65 target:self selector:@selector(check:) userInfo:nil repeats:YES];
        watch.tolerance = 0.1;
        [NSRunLoop.mainRunLoop addTimer:watch forMode:NSRunLoopCommonModes];
    }
    if (pid && guide && !follow) {
        nextSample = movingUntil = 0;
        previous = CGRectZero;
        follow = [NSTimer timerWithTimeInterval:1.0 / 60 target:self selector:@selector(track:) userInfo:nil repeats:YES];
        [NSRunLoop.mainRunLoop addTimer:follow forMode:NSRunLoopCommonModes];
        [self track:follow];
    }
}

- (void)check:(NSTimer *)timer {
    (void)timer;
    [self refresh];
    if (!guide) return;
    if (granted[target] && guide.visible && !stale && !confirmed) {
        confirmed = YES;
        for (NSView *view in guide.contentView.subviews) view.hidden = YES;
        NSImage *check = [NSImage imageWithSystemSymbolName:@"checkmark.circle.fill" accessibilityDescription:nil];
        image(guide.contentView, NSMakeRect(85, 80, 52, 52), check).contentTintColor = NSColor.systemGreenColor;
        label(guide.contentView, NSMakeRect(10, 42, 202, 24), macos_label("Allowed"), 15, YES).alignment = NSTextAlignmentCenter;
        return;
    }
    if (confirmed || stale || CACurrentMediaTime() - lastSeen > 6) {
        BOOL show = owner && granted[target] && guide.visible && !snip_core_is_capturing();
        [self stop];
        if (show) [self.window orderFront:nil];
    }
}

/* Keep the single-window read and frame update on the same run loop.
 * Concurrent window queries can block AppKit's own transaction commit. */
- (void)track:(NSTimer *)timer {
    double now = CACurrentMediaTime();
    if (NSEvent.pressedMouseButtons & 1) movingUntil = now + 0.15;
    if (now < nextSample && (now > movingUntil || !windowID)) {
        timer.fireDate = [NSDate dateWithTimeIntervalSinceNow:MIN(nextSample - now, 1.0 / 30)];
        return;
    }
    nextSample = now + (!windowID && now - lastSeen < 0.5 ? 0.05 : 0.2);
    CGRect rect = settings_window(owner, &windowID);
    if (!windowID) {
        [guide orderOut:nil];
        return;
    }
    lastSeen = now;
    if (!CGRectEqualToRect(rect, previous)) movingUntil = now + 0.15;
    previous = rect;
    rect.origin.y = NSMaxY(NSScreen.screens.firstObject.frame) - CGRectGetMaxY(rect);
    BOOL wasRight = right;
    NSPoint origin = guide_origin(rect, guide.frame.size, work_area(rect), &right);
    if (wasRight != right || !arrow.image)
        arrow.image = [NSImage imageWithSystemSymbolName:right ? @"arrow.left" : @"arrow.right" accessibilityDescription:nil];
    if (!NSEqualPoints(origin, guide.frame.origin)) [guide setFrameOrigin:origin];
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

- (void)showGuide:(BOOL)prompt {
    guide = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 222, 180)
        styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
        backing:NSBackingStoreBuffered defer:NO];
    guide.level = NSFloatingWindowLevel;
    guide.opaque = NO;
    guide.hasShadow = YES;
    guide.backgroundColor = NSColor.clearColor;
    guide.hidesOnDeactivate = NO;
    guide.animationBehavior = NSWindowAnimationBehaviorNone;
    guide.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary;
    NSView *card = guide.contentView;
    card.wantsLayer = YES;
    card.layer.cornerRadius = 16;
    [self.effectiveAppearance performAsCurrentDrawingAppearance:^{
        card.layer.backgroundColor = NSColor.windowBackgroundColor.CGColor;
    }];
    guide.appearance = self.effectiveAppearance;
    NSTextField *title = label(card, NSMakeRect(14, 135, 172, 42), target ? access_title() : macos_label("Screen Recording"), 12, YES);
    CGFloat height = ceil([title.cell cellSizeForBounds:title.bounds].height);
    title.frame = NSMakeRect(14, 157 - floor(height / 2), 172, height);
    NSButton *close = button(card, NSMakeRect(186, 145, 26, 26), @"", self, @selector(cancel:));
    close.bordered = NO;
    close.image = [NSImage imageWithSystemSymbolName:@"xmark.circle.fill" accessibilityDescription:macos_label("Close")];
    if (prompt) {
        image(card, NSMakeRect(84, 82, 54, 54), NSApp.applicationIconImage);
        label(card, NSMakeRect(14, 8, 194, 70),
              macos_label("Turn on sniplite in the list. If missing, ask again from Preferences."), 12, NO);
    } else {
        SnipAppTile *tile = [[SnipAppTile alloc] initWithFrame:NSMakeRect(10, 59, 202, 76)];
        tile.wantsLayer = YES;
        tile.layer.cornerRadius = 11;
        tile.layer.backgroundColor = [NSColor colorWithSRGBRed:0.04 green:0.36 blue:0.82 alpha:1].CGColor;
        [card addSubview:tile];
        NSImage *grip = [NSImage imageWithSize:NSMakeSize(10, 16) flipped:NO drawingHandler:^BOOL(NSRect rect) {
            (void)rect;
            [NSColor.whiteColor setFill];
            for (int i = 0; i < 6; i++)
                [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(1 + i % 2 * 5, 1 + i / 2 * 5, 3, 3)] fill];
            return YES;
        }];
        image(tile, NSMakeRect(6, 30, 10, 16), grip);
        image(tile, NSMakeRect(16, 17, 42, 42), NSApp.applicationIconImage);
        label(tile, NSMakeRect(60, 44, 113, 20), @"sniplite.app", 13, YES).textColor = NSColor.whiteColor;
        label(tile, NSMakeRect(60, 6, 112, 36), macos_label("Drag to the list"), 12, YES).textColor = NSColor.whiteColor;
        arrow = image(tile, NSMakeRect(172, 26, 22, 24), nil);
        arrow.contentTintColor = NSColor.whiteColor;
        tile.hint = label(card, NSMakeRect(14, 5, 194, 44), macos_label("Already listed? Turn on sniplite."), 12, NO);
    }
    right = confirmed = NO;
    lastSeen = CACurrentMediaTime();
    [self activated:nil];
}

- (BOOL)openSettings:(NSString *)url {
    if (![NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:url]]) {
        detail.stringValue = macos_label("Could not open System Settings");
        detail.hidden = NO;
        return NO;
    }
    [self.window orderBack:nil];
    return YES;
}

- (void)audioRequestFinished {
    requesting = NO;
    [self refreshMicrophone:YES];
}

- (void)open:(NSButton *)sender {
    [self cancel:nil];
    if (!sender.enabled || temporary || stale) return;
    if (sender == allow[MicAccess]) {
        if (micStatus == AVAuthorizationStatusNotDetermined) {
            requesting = YES;
            sender.enabled = NO;
            __weak SnipPermissions *pane = self;
            [self requestAudio:^(BOOL allowed) {
                (void)allowed;
                dispatch_async(dispatch_get_main_queue(), ^{ [pane audioRequestFinished]; });
            }];
        } else {
            [self openSettings:@"x-apple.systempreferences:com.apple.settings.PrivacySecurity.extension?Privacy_Microphone"];
        }
        return;
    }
    target = sender == allow[ScreenAccess] ? ScreenAccess : ControlAccess;
    BOOL prompt = target && prompt_only();
    if (!granted[target]) {
        if (prompt) {
            NSDictionary *opts = @{ (__bridge NSString *)kAXTrustedCheckOptionPrompt: @YES };
            AXIsProcessTrustedWithOptions((__bridge CFDictionaryRef)opts);
        }
        attempted[target] = YES;
        status[target].stringValue = @"";
        [self refresh];
    }
    NSString *url = target ?
        @"x-apple.systempreferences:com.apple.settings.PrivacySecurity.extension?Privacy_Accessibility" :
        @"x-apple.systempreferences:com.apple.settings.PrivacySecurity.extension?Privacy_ScreenCapture";
    if ([self openSettings:url] && !granted[target]) [self showGuide:prompt];
}
@end

NSView *macos_permission_view(NSRect frame) {
    return [[SnipPermissions alloc] initWithFrame:frame];
}
