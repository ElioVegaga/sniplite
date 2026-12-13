/*
 * macos_record.m
 *
 * Native host for the shared recording toolbar. ScreenCaptureKit sends selected
 * pixels directly to AVAssetWriter. Only GIF maps the pixels to the CPU.
 */

#import "macos_platform.h"
#import <AVFoundation/AVFoundation.h>
#import <AudioToolbox/AudioToolbox.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#import <Carbon/Carbon.h>

/* The ready bar takes local keys only. A live recording must leave keyboard
 * focus with the application being recorded. */
@interface SnipRecordPanel : NSPanel
@end

@implementation SnipRecordPanel
- (BOOL)canBecomeKeyWindow { return self.contentView.acceptsFirstResponder; }
@end

@interface SnipRecordView : NSView <SCStreamOutput, SCStreamDelegate> {
    snip_record_bar_t _bar;
    snip_settings_t _prefs;
    NSScreen *_screen;
    NSRect _region, _screenFrame, _selection;
    NSPanel *_guide[4], *_popup;
    NSPanel *_panel;
    NSTimer *_timer;
    CGFloat _scale;
    int _videoFPS, _gifFPS, _remaining;
    BOOL _formatChanged;
    double _deadline, _started, _pausedAt;

    SCStream *_stream;
    SCStreamConfiguration *_config;
    NSURL *_file;
    BOOL _starting, _discard, _quitting, _noticesPaused;

    /* Writer state and media timing are owned by the serial sample queue. */
    dispatch_queue_t _queue;
    AVAssetWriter *_writer;
    AVAssetWriterInput *_video, *_audio;
    AVAssetWriterInputPixelBufferAdaptor *_adaptor;
    CVPixelBufferRef _tail;
    CMBlockBufferRef _silence;
    FILE *_gifFile;
    int64_t _gifTicks;
    CMTime _origin, _cut, _pauseTime, _last;
    BOOL _gif, _paused, _muted, _failed, _closed;
}
- (void)present:(NSScreen *)screen region:(snip_rect_t)region gif:(BOOL)gif;
- (void)finish:(BOOL)discard;
- (BOOL)requestQuit;
- (void)performAction:(int)action;
- (int)recordingState;
- (BOOL)countingDown;
- (NSRect)frameSelection;
- (void)dragFrame:(int)edges selection:(NSRect)r dx:(CGFloat)dx dy:(CGFloat)dy;
- (void)positionBar;
- (void)updateFrame;
@end

static SnipRecordView *g_recording;

static CMTime host_time(void) {
    return CMClockGetTime(CMClockGetHostTimeClock());
}

/* H.264 consumes 4:2:0 directly. GIF needs packed pixels and ScreenCaptureKit
 * draws click rings only in BGRA, even when the cursor is toggled mid-take. */
static OSType recording_format(bool gif, bool clicks) {
    return gif || clicks ? kCVPixelFormatType_32BGRA : kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
}

/* Four thin windows leave the interior completely untouched, even when an
 * application below the selection accepts drag or wheel events. */
enum { EdgeLeft = 1, EdgeBottom = 2, EdgeRight = 4, EdgeTop = 8, EdgeMove = 15 };

@interface SnipRecordEdge : NSView {
@package
    __weak SnipRecordView *_owner;
    int _side;
    BOOL _edit, _paused;
}
@end

static NSColor *accent(void) {
    return [NSColor colorWithSRGBRed:26/255.0 green:140/255.0 blue:1 alpha:1];
}

@implementation SnipRecordEdge {
    NSPoint _start;
    NSRect _selection;
    int _drag;
}

- (BOOL)acceptsFirstMouse:(NSEvent *)event { (void)event; return YES; }

- (void)resetCursorRects {
    if (!_edit) return;
    BOOL horizontal = _side == EdgeTop || _side == EdgeBottom;
    [self addCursorRect:self.bounds cursor:horizontal ? NSCursor.resizeUpDownCursor : NSCursor.resizeLeftRightCursor];
    if (_side == EdgeTop) {
        [self addCursorRect:NSInsetRect(self.bounds, NSWidth(self.bounds) / 3, 0) cursor:NSCursor.openHandCursor];
    }
}

- (void)mouseDown:(NSEvent *)event {
    if (!_edit) return;
    _selection = [_owner frameSelection];
    _start = [self.window convertPointToScreen:event.locationInWindow];
    _drag = _side;
    if (_side == EdgeTop && fabs(_start.x - NSMidX(_selection)) <= NSWidth(_selection) / 6) _drag = EdgeMove;
    else if (_side == EdgeTop || _side == EdgeBottom) {
        if (_start.x < NSMinX(_selection) + 18) _drag |= EdgeLeft;
        else if (_start.x >= NSMaxX(_selection) - 18) _drag |= EdgeRight;
    } else {
        if (_start.y < NSMinY(_selection) + 18) _drag |= EdgeBottom;
        else if (_start.y >= NSMaxY(_selection) - 18) _drag |= EdgeTop;
    }
}

- (void)mouseDragged:(NSEvent *)event {
    if (!_edit || !_drag) return;
    NSPoint p = [self.window convertPointToScreen:event.locationInWindow];
    [_owner dragFrame:_drag selection:_selection dx:p.x - _start.x dy:p.y - _start.y];
}

- (void)drawRect:(NSRect)dirty {
    (void)dirty;
    NSRect r = self.bounds;
    NSColor *base = _edit ? NSColor.whiteColor : [NSColor colorWithWhite:0.23 alpha:1];
    [base setFill];
    NSRectFill(r);
    NSColor *ink = _edit ? accent() : _paused ? [NSColor colorWithSRGBRed:0.96 green:0.65 blue:0.14 alpha:1] :
        [_owner countingDown] ? accent() : [NSColor colorWithSRGBRed:0.90 green:0.28 blue:0.30 alpha:1];
    [ink setFill];
    if (!_edit && !_paused) {
        NSRectFill(r);
        return;
    }
    BOOL horizontal = _side == EdgeTop || _side == EdgeBottom;
    CGFloat length = horizontal ? NSWidth(r) : NSHeight(r);
    CGFloat width = horizontal ? NSHeight(r) : NSWidth(r);
    if (_edit) {
        CGFloat pad = MIN(16, length / 4);
        NSRectClip(NSInsetRect(r, horizontal ? pad : 0, horizontal ? 0 : pad));
    }
    NSBezierPath *path = NSBezierPath.bezierPath;
    for (CGFloat i = -16; i < length; i += 16) {
        [path moveToPoint:horizontal ? NSMakePoint(i, 0) : NSMakePoint(0, i)];
        [path relativeLineToPoint:horizontal ? NSMakePoint(8, 0) : NSMakePoint(0, 8)];
        [path relativeLineToPoint:NSMakePoint(width, width)];
        [path relativeLineToPoint:horizontal ? NSMakePoint(-8, 0) : NSMakePoint(0, -8)];
        [path closePath];
    }
    [path fill];
}
@end

static NSPanel *auxiliary_panel(NSInteger level) {
    NSPanel *p = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 1, 1)
        styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
        backing:NSBackingStoreBuffered defer:NO];
    p.level = level;
    p.hidesOnDeactivate = NO;
    p.collectionBehavior = NSWindowCollectionBehaviorFullScreenAuxiliary;
    p.hasShadow = NO;
    return p;
}


@implementation SnipRecordView

- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstResponder { return !_starting && !_bar.live && !_bar.finishing; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event {
    (void)event;
    return YES;
}

- (void)keyDown:(NSEvent *)event {
    NSEventModifierFlags mods = NSEventModifierFlagCommand | NSEventModifierFlagControl |
                                NSEventModifierFlagOption | NSEventModifierFlagShift;
    if (NSApp.active && _panel.keyWindow && self.acceptsFirstResponder && !(event.modifierFlags & mods)) {
        if (event.keyCode == kVK_Escape) return [self performAction:SNIP_REC_CANCEL];
        if (event.keyCode == kVK_Return || event.keyCode == kVK_ANSI_KeypadEnter) {
            if (!event.isARepeat) [self performAction:SNIP_REC_START];
            return;
        }
    }
    [super keyDown:event];
}

/* Both native hosts share control geometry and icon rendering. */
- (int)barHeight {
    return (int)(lround(30 * _scale) + 2 * lround(4 * _scale) + (_bar.missing_audio ? lround(22 * _scale) : 0));
}

- (void)drawRect:(NSRect)dirty {
    (void)dirty;
    int w = snip_core_record_bar(&_bar, _scale, -1, -1, NULL);
    int h = [self barHeight];
    if (w <= 0 || h <= 0) return;
    uint32_t *pixels = malloc((size_t)w * h * 4);
    if (!pixels) return;
    snip_core_record_bar(&_bar, _scale, 0, 0, pixels);
    CGImageRef image = macos_create_cgimage_from_bgra(pixels, w, h, w);
    free(pixels);
    if (!image) return;
    CGContextRef dc = NSGraphicsContext.currentContext.CGContext;
    CGContextSaveGState(dc);
    CGContextTranslateCTM(dc, 0, self.bounds.size.height);
    CGContextScaleCTM(dc, 1, -1);
    CGContextDrawImage(dc, self.bounds, image);
    CGContextRestoreGState(dc);
    CGImageRelease(image);
}

- (NSRect)frameSelection { return _selection; }
- (BOOL)countingDown { return _deadline != 0; }

- (void)dragFrame:(int)edges selection:(NSRect)r dx:(CGFloat)dx dy:(CGFloat)dy {
    if (!self.acceptsFirstResponder || _deadline) return;
    NSRect m = _screenFrame;
    CGFloat min = 32 / _scale;
    dx = round(dx * _scale) / _scale;
    dy = round(dy * _scale) / _scale;
    if (edges == EdgeMove) {
        _selection = NSOffsetRect(r, fmax(NSMinX(m) - NSMinX(r), fmin(dx, NSMaxX(m) - NSMaxX(r))),
                                    fmax(NSMinY(m) - NSMinY(r), fmin(dy, NSMaxY(m) - NSMaxY(r))));
    } else {
        CGFloat x = NSMinX(r), y = NSMinY(r), right = NSMaxX(r), top = NSMaxY(r);
        if (edges & EdgeLeft) x = fmax(NSMinX(m), fmin(x + dx, right - min));
        if (edges & EdgeRight) right = fmin(NSMaxX(m), fmax(right + dx, x + min));
        if (edges & EdgeBottom) y = fmax(NSMinY(m), fmin(y + dy, top - min));
        if (edges & EdgeTop) top = fmin(NSMaxY(m), fmax(top + dy, y + min));
        _selection = NSMakeRect(x, y, right - x, top - y);
    }
    [self updateFrame];
    [self positionBar];
}

- (void)updateFrame {
    BOOL edit = !_deadline && !_bar.live && !_starting;
    if (edit) {
        int mask = _bar.format == 1 ? ~0 : ~1;
        _bar.width = MAX(2, (int)lround(NSWidth(_selection) * _scale) & mask);
        _bar.height = MAX(2, (int)lround(NSHeight(_selection) * _scale) & mask);
        _region = NSMakeRect(NSMinX(_selection), NSMaxY(_selection) - _bar.height / _scale,
                             _bar.width / _scale, _bar.height / _scale);
    }
    CGFloat t = edit ? 6 : 3;
    CGFloat x = NSMinX(_region), y = NSMinY(_region), w = NSWidth(_region), h = NSHeight(_region);
    NSRect edges[] = {
        NSMakeRect(x - t, y, t, h), NSMakeRect(x - t, y - t, w + 2 * t, t),
        NSMakeRect(x + w, y, t, h), NSMakeRect(x - t, y + h, w + 2 * t, t)
    };
    for (int i = 0; i < 4; ++i) {
        NSPanel *p = _guide[i];
        if (!edit && !_prefs.rec_border) {
            [p orderOut:nil];
            continue;
        }
        SnipRecordEdge *v = (SnipRecordEdge *)p.contentView;
        v->_edit = edit;
        v->_paused = _bar.paused;
        p.ignoresMouseEvents = !edit;
        [p setFrame:edges[i] display:YES];
        [p invalidateCursorRectsForView:v];
        v.needsDisplay = YES;
        [p orderFrontRegardless];
    }
}

- (void)skipCountdown:(id)sender {
    (void)sender;
    if (_deadline) [self performAction:SNIP_REC_START];
}

- (void)updatePopup {
    int32_t cx = 0;
    BOOL cd = _deadline != 0;
    const char *hint = cd || _starting ? NULL : snip_core_record_hint(&_bar, _scale, &cx);
    if (!cd && !hint) {
        [_popup orderOut:nil];
        return;
    }
    NSButton *label = (NSButton *)_popup.contentView;
    label.font = cd ? [NSFont boldSystemFontOfSize:46] : [NSFont systemFontOfSize:12];
    label.title = cd ? [NSString stringWithFormat:@"%d", _remaining] : [NSString stringWithUTF8String:hint];
    BOOL dark = snip_core_is_dark_theme();
    _popup.ignoresMouseEvents = !cd;
    _popup.alphaValue = cd ? 232.0 / 255.0 : 1;
    _popup.backgroundColor = [NSColor colorWithWhite:dark ? 0.17 : 1 alpha:1];
    label.contentTintColor = [NSColor colorWithWhite:dark ? 0.94 : 0.12 alpha:1];
    label.layer.borderColor = cd ? accent().CGColor : [NSColor colorWithWhite:dark ? 0.35 : 0.55 alpha:1].CGColor;
    label.layer.borderWidth = cd ? 2 : 1 / _scale;
    NSRect r;
    if (cd) {
        r = NSMakeRect(NSMidX(_region) - 46, NSMidY(_region) - 46, 92, 92);
    } else {
        NSRect bar = _panel.frame, work = _screen.visibleFrame;
        CGFloat width = ceil([label.title sizeWithAttributes:@{NSFontAttributeName:label.font}].width) + 14;
        CGFloat x = NSMinX(bar) + cx / _scale - width / 2;
        CGFloat y = NSMinY(bar) - 28;
        if (y < NSMinY(work) + 4) y = NSMaxY(bar) + 4;
        r = NSMakeRect(fmax(NSMinX(work) + 4, fmin(x, NSMaxX(work) - width - 4)), y, width, 24);
    }
    [_popup setFrame:r display:YES];
    [_popup orderFrontRegardless];
}


- (void)positionBar {
    CGFloat w = snip_core_record_bar(&_bar, _scale, -1, -1, NULL) / _scale;
    CGFloat h = [self barHeight] / _scale;
    NSRect work = _screen.visibleFrame;
    CGFloat x = NSMaxX(_region) - w;
    CGFloat gap = _bar.live ? 9 : 12;
    CGFloat y = NSMinY(_region) - h - gap;
    if (y < NSMinY(work)) y = NSMaxY(_region) + gap;
    if (y + h > NSMaxY(work)) {
        x = NSMaxX(work) - w - 14;
        y = NSMinY(work) + 14;
    }
    x = fmax(NSMinX(work) + 4, fmin(x, NSMaxX(work) - w - 4));
    y = fmax(NSMinY(work) + 4, fmin(y, NSMaxY(work) - h - 4));
    [_panel setFrame:NSMakeRect(x, y, w, h) display:YES];
    self.needsDisplay = YES;
}

- (void)present:(NSScreen *)screen region:(snip_rect_t)region gif:(BOOL)gif {
    _screen = screen;
    _screenFrame = screen.frame;
    _scale = fmax(1, screen.backingScaleFactor);
    _prefs = snip_core_settings();
    _bar.width = region.right - region.left;
    _bar.height = region.bottom - region.top;
    _bar.format = gif || _prefs.rec_format == 1 ? 1 : 0;
    _videoFPS = _prefs.fps;
    _gifFPS = MIN(50, _prefs.fps);
    _bar.fps = _bar.format == 1 ? _gifFPS : _videoFPS;
    _bar.cursor = _prefs.rec_cursor;
    _bar.countdown = _prefs.rec_countdown;
    _bar.audio = _prefs.rec_audio == 1 ? 1 : 0;
    if (@available(macOS 15.0, *)) _bar.clicks = _prefs.rec_click_fx;
    _selection = NSMakeRect(NSMinX(screen.frame) + region.left / _scale,
                         NSMaxY(screen.frame) - region.bottom / _scale,
                         _bar.width / _scale, _bar.height / _scale);
    _queue = dispatch_queue_create("sniplite.record", DISPATCH_QUEUE_SERIAL);
    NSWindowStyleMask style = NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel;
    for (int i = 0; i < 4; ++i) {
        NSPanel *p = auxiliary_panel(NSFloatingWindowLevel);
        SnipRecordEdge *edge = [[SnipRecordEdge alloc] initWithFrame:p.contentView.bounds];
        edge->_owner = self;
        edge->_side = 1 << i;
        p.contentView = edge;
        _guide[i] = p;
    }
    _popup = auxiliary_panel(NSFloatingWindowLevel + 2);
    NSButton *label = [NSButton buttonWithTitle:@"" target:self action:@selector(skipCountdown:)];
    label.bordered = NO;
    label.wantsLayer = YES;
    label.focusRingType = NSFocusRingTypeNone;
    _popup.contentView = label;
    [self updateFrame];

    _panel = [[SnipRecordPanel alloc] initWithContentRect:NSMakeRect(0, 0, 1, 1)
                                               styleMask:style backing:NSBackingStoreBuffered defer:NO];
    _panel.level = NSFloatingWindowLevel + 1;
    _panel.hidesOnDeactivate = NO;
    _panel.collectionBehavior = NSWindowCollectionBehaviorFullScreenAuxiliary;
    _panel.contentView = self;
    _panel.acceptsMouseMovedEvents = YES;
    [self positionBar];
    [_panel makeFirstResponder:self];
    if (NSApp.active) [_panel makeKeyAndOrderFront:nil];
    else [_panel orderFrontRegardless];
}

- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    for (NSTrackingArea *area in self.trackingAreas) [self removeTrackingArea:area];
    NSTrackingAreaOptions options = NSTrackingMouseMoved | NSTrackingMouseEnteredAndExited |
                                     NSTrackingActiveAlways | NSTrackingInVisibleRect;
    [self addTrackingArea:[[NSTrackingArea alloc] initWithRect:self.bounds options:options owner:self userInfo:nil]];
}

- (int)controlAt:(NSEvent *)event {
    NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
    if (!NSPointInRect(p, self.bounds)) return 0;
    return snip_core_record_bar(&_bar, _scale, (int)(p.x * _scale), (int)(p.y * _scale), NULL);
}

- (void)mouseMoved:(NSEvent *)event {
    int hit = [self controlAt:event];
    [(hit ? NSCursor.arrowCursor : NSCursor.openHandCursor) set];
    if (_bar.hover == hit) return;
    _bar.hover = hit;
    [self updatePopup];
    self.needsDisplay = YES;
}

- (void)mouseExited:(NSEvent *)event {
    (void)event;
    [NSCursor.arrowCursor set];
    _bar.hover = 0;
    [self updatePopup];
    self.needsDisplay = YES;
}

- (void)mouseDown:(NSEvent *)event {
    _bar.pressed = [self controlAt:event];
    self.needsDisplay = YES;
    if (!_bar.pressed) {
        [_popup orderOut:nil];
        [NSCursor.closedHandCursor push];
        [_panel performWindowDragWithEvent:event];
        [NSCursor pop];
    }
}

- (void)mouseUp:(NSEvent *)event {
    int action = [self controlAt:event];
    int pressed = _bar.pressed;
    _bar.pressed = 0;
    self.needsDisplay = YES;
    if (action && action == pressed) [self performAction:action];
}

- (void)cleanup {
    [_timer invalidate];
    _timer = nil;
    if (_noticesPaused) macos_pause_notices(NO);
    for (int i = 0; i < 4; ++i) [_guide[i] close];
    [_popup close];
    [_panel close];
    _panel.contentView = nil;
    _panel = nil;
    _stream = nil;
    if (_quitting) dispatch_async(dispatch_get_main_queue(), ^{ [NSApp replyToApplicationShouldTerminate:YES]; });
    g_recording = nil;
}

/* NSFileManager refuses replacement. Retry only name collisions and keep
 * the completed temporary movie if the chosen folder becomes unavailable. */
- (void)saveRecording:(BOOL)ok {
    if (_noticesPaused) {
        macos_pause_notices(NO);
        _noticesPaused = NO;
    }
    for (int i = 0; i < 4; ++i) [_guide[i] orderOut:nil];
    [_popup orderOut:nil];
    [_panel orderOut:nil];
    NSFileManager *files = NSFileManager.defaultManager;
    NSError *error = nil;
    BOOL keep = NO;
    if (ok && !_discard) {
        NSString *folder = [NSString stringWithUTF8String:snip_core_output_dir(true)];
        NSString *stem = macos_capture_stem();
        keep = YES;
        for (int i = 0; folder.length && i < 1000; ++i) {
            NSString *name = i ? [NSString stringWithFormat:@"%@_%d", stem, i] : stem;
            NSString *path = [folder stringByAppendingPathComponent:[name stringByAppendingPathExtension:_file.pathExtension]];
            if ([files moveItemAtURL:_file toURL:[NSURL fileURLWithPath:path] error:&error]) {
                keep = NO;
                macos_notice(macos_label("Recording saved"));
                break;
            }
            if (![error.domain isEqualToString:NSCocoaErrorDomain] || error.code != NSFileWriteFileExistsError) break;
        }
    } else if (_file) [files removeItemAtURL:_file error:nil];
    if ((!ok && !_discard) || keep) {
        NSAlert *alert = [[NSAlert alloc] init];
        alert.messageText = macos_label("Recording failed");
        alert.informativeText = keep ? [NSString stringWithFormat:@"%@\n%@", error.localizedDescription ?: macos_label("Recording failed"), _file.path] :
            _writer.error.localizedDescription ?: macos_label("Check screen recording access and available space.");
        macos_run_dialog(alert);
    }
    [self cleanup];
}

- (BOOL)prepareWriter {
    NSString *extension = _gif ? @"gif" : @"mp4";
    NSString *name = [NSUUID.UUID.UUIDString stringByAppendingPathExtension:extension];
    _file = [NSURL fileURLWithPath:[NSTemporaryDirectory() stringByAppendingPathComponent:name]];
    _origin = _last = kCMTimeInvalid;
    _cut = kCMTimeZero;
    if (_gif) {
        if (!snip_core_rec_begin(_bar.width, _bar.height, _bar.fps)) return NO;
        _gifFile = fopen(_file.fileSystemRepresentation, "wbx");
        if (!_gifFile) snip_core_rec_cancel();
        return _gifFile != NULL;
    }

    _writer = [AVAssetWriter assetWriterWithURL:_file fileType:AVFileTypeMPEG4 error:nil];
    if (!_writer) return NO;
    double factor = _prefs.rec_quality == 1 ? 0.045 : _prefs.rec_quality == 2 ? 0.16 : 0.09;
    double bitrate = _prefs.rec_quality == 3 ? _prefs.rec_kbps * 1000.0 :
        fmax(300000, fmin(100000000, (double)_bar.width * _bar.height * _bar.fps * factor));
    NSDictionary *settings = @{
        AVVideoCodecKey: AVVideoCodecTypeH264, AVVideoWidthKey: @(_bar.width), AVVideoHeightKey: @(_bar.height),
        AVVideoCompressionPropertiesKey: @{
            AVVideoAverageBitRateKey: @((int)bitrate), AVVideoExpectedSourceFrameRateKey: @(_bar.fps),
            AVVideoMaxKeyFrameIntervalKey: @(_bar.fps * 2)
        }
    };
    _video = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo outputSettings:settings];
    _video.expectsMediaDataInRealTime = YES;
    if (![_writer canAddInput:_video]) return NO;
    [_writer addInput:_video];
    _adaptor = [AVAssetWriterInputPixelBufferAdaptor assetWriterInputPixelBufferAdaptorWithAssetWriterInput:_video
                                                                             sourcePixelBufferAttributes:nil];
    if (_bar.audio) {
        NSDictionary *audio = @{ AVFormatIDKey: @(kAudioFormatMPEG4AAC), AVSampleRateKey: @48000,
                                 AVNumberOfChannelsKey: @2, AVEncoderBitRateKey: @128000 };
        _audio = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeAudio outputSettings:audio];
        _audio.expectsMediaDataInRealTime = YES;
        if (![_writer canAddInput:_audio]) return NO;
        [_writer addInput:_audio];
    }
    return [_writer startWriting];
}

/* Round cumulative time, not each frame interval. At 30 fps the delay must
 * alternate between three and four centiseconds to stay in sync. */
- (BOOL)flushGIF:(CMTime)end final:(BOOL)final {
    int64_t ticks = CMTimeConvertScale(end, 100, kCMTimeRoundingMethod_Default).value;
    int64_t delay = MAX(2, ticks - _gifTicks);
    snip_core_rec_delay((uint32_t)MIN(delay, UINT16_MAX));
    _gifTicks += delay;
    return snip_core_rec_flush(_gifFile, final);
}

/* Dropping muted samples shortens the AAC track. Give the encoder silent
 * PCM of the same shape, without modifying ScreenCaptureKit's buffers. */
- (CMSampleBufferRef)copyAudio:(CMSampleBufferRef)sample timing:(CMSampleTimingInfo)timing CF_RETURNS_RETAINED {
    CMSampleBufferRef result = NULL;
    if (!_muted) {
        CMSampleBufferCreateCopyWithNewTiming(NULL, sample, 1, &timing, &result);
        return result;
    }
    CMBlockBufferRef block = CMSampleBufferGetDataBuffer(sample);
    size_t bytes = block ? CMBlockBufferGetDataLength(block) : 0;
    if (!bytes) return NULL;
    if (!_silence || CMBlockBufferGetDataLength(_silence) != bytes) {
        if (_silence) CFRelease(_silence);
        _silence = NULL;
        if (CMBlockBufferCreateWithMemoryBlock(NULL, NULL, bytes, NULL, NULL, 0, bytes, 0, &_silence) != noErr ||
            CMBlockBufferFillDataBytes(0, _silence, 0, bytes) != noErr) return NULL;
    }
    size_t size = CMSampleBufferGetSampleSize(sample, 0);
    CMSampleBufferCreateReady(NULL, _silence, CMSampleBufferGetFormatDescription(sample),
        CMSampleBufferGetNumSamples(sample), 1, &timing, size ? 1 : 0, size ? &size : NULL, &result);
    return result;
}

/* All samples use the host timebase. Removing the same pause interval from
 * both tracks avoids stretching video or drifting away from the audio. */
- (void)stream:(SCStream *)stream didOutputSampleBuffer:(CMSampleBufferRef)sample ofType:(SCStreamOutputType)type {
    (void)stream;
    if (_closed || _paused || _failed || !CMSampleBufferDataIsReady(sample)) return;
    CMTime pts = CMSampleBufferGetPresentationTimeStamp(sample);
    if (!CMTIME_IS_NUMERIC(pts)) return;
    if (type == SCStreamOutputTypeAudio) {
        if (!_audio || !CMTIME_IS_VALID(_origin) || !_audio.readyForMoreMediaData) return;
        CMSampleTimingInfo timing;
        if (CMSampleBufferGetSampleTimingInfo(sample, 0, &timing) != noErr) return;
        timing.presentationTimeStamp = CMTimeSubtract(CMTimeSubtract(pts, _origin), _cut);
        if (CMTimeCompare(timing.presentationTimeStamp, kCMTimeZero) < 0) return;
        timing.decodeTimeStamp = kCMTimeInvalid;
        CMSampleBufferRef retimed = [self copyAudio:sample timing:timing];
        if (!retimed || ![_audio appendSampleBuffer:retimed]) {
            _failed = YES;
            dispatch_async(dispatch_get_main_queue(), ^{ [self finish:NO]; });
        }
        if (retimed) CFRelease(retimed);
        return;
    }
    CFArrayRef info = CMSampleBufferGetSampleAttachmentsArray(sample, false);
    if (info && CFArrayGetCount(info)) {
        NSDictionary *item = (__bridge NSDictionary *)CFArrayGetValueAtIndex(info, 0);
        NSInteger status = [item[SCStreamFrameInfoStatus] integerValue];
        if (status != SCFrameStatusComplete && status != SCFrameStatusStarted) return;
    }
    CVPixelBufferRef frame = CMSampleBufferGetImageBuffer(sample);
    if (!frame || CVPixelBufferGetWidth(frame) != (size_t)_bar.width ||
        CVPixelBufferGetHeight(frame) != (size_t)_bar.height) return;
    OSType format = CVPixelBufferGetPixelFormatType(frame);
    if (format != kCVPixelFormatType_32BGRA && (_gif || format != kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange)) return;
    if (!CMTIME_IS_VALID(_origin)) {
        _origin = pts;
        _cut = kCMTimeZero;
        if (!_gif) [_writer startSessionAtSourceTime:kCMTimeZero];
    }
    CMTime time = CMTimeSubtract(CMTimeSubtract(pts, _origin), _cut);
    if (CMTIME_IS_VALID(_last) && CMTimeCompare(time, _last) <= 0) return;
    if (_gif) {
        if (CVPixelBufferLockBaseAddress(frame, kCVPixelBufferLock_ReadOnly) != kCVReturnSuccess) return;
        if ((CMTIME_IS_VALID(_last) && ![self flushGIF:time final:NO]) ||
            !snip_core_rec_feed(CVPixelBufferGetBaseAddress(frame), (int32_t)CVPixelBufferGetBytesPerRow(frame) / 4)) _failed = YES;
        CVPixelBufferUnlockBaseAddress(frame, kCVPixelBufferLock_ReadOnly);
    } else {
        if (_audio) {
            if (_tail) CVPixelBufferRelease(_tail);
            _tail = CVPixelBufferRetain(frame);
        }
        if (!_video.readyForMoreMediaData) return;
        if (![_adaptor appendPixelBuffer:frame withPresentationTime:time]) _failed = YES;
    }
    _last = time;
    if (_failed) dispatch_async(dispatch_get_main_queue(), ^{ [self finish:NO]; });
}

- (void)stream:(SCStream *)stream didStopWithError:(NSError *)error {
    (void)stream;
    (void)error;
    dispatch_async(dispatch_get_main_queue(), ^{
        if (!self->_bar.finishing && self == g_recording) [self finish:NO];
    });
}

- (void)startStream:(SCShareableContent *)content {
    if (self != g_recording || _bar.finishing) return;
    NSNumber *screenID = _screen.deviceDescription[@"NSScreenNumber"];
    SCDisplay *target = nil;
    for (SCDisplay *display in content.displays) {
        if (display.displayID == screenID.unsignedIntValue) target = display;
    }
    if (!target) {
        [self saveRecording:NO];
        return;
    }
    NSMutableArray *exclude = [NSMutableArray array];
    for (SCWindow *window in content.windows) {
        BOOL own = window.windowID == _panel.windowNumber || window.windowID == _popup.windowNumber;
        for (int i = 0; !own && i < 4; ++i) own = window.windowID == _guide[i].windowNumber;
        if (own) [exclude addObject:window];
    }
    SCContentFilter *filter = [[SCContentFilter alloc] initWithDisplay:target excludingWindows:exclude];
    _gif = _bar.format == 1;
    if (_gif) _bar.audio = 0;
    double ratio = fmin(1.0, 4096.0 / MAX(_bar.width, _bar.height));
    int mask = _gif ? ~0 : ~1;
    _bar.width = MAX(2, (int)(_bar.width * ratio) & mask);
    _bar.height = MAX(2, (int)(_bar.height * ratio) & mask);
    _config = [[SCStreamConfiguration alloc] init];
    _config.sourceRect = CGRectMake(NSMinX(_region) - NSMinX(_screen.frame), NSMaxY(_screen.frame) - NSMaxY(_region),
                                    _region.size.width, _region.size.height);
    _config.width = _bar.width;
    _config.height = _bar.height;
    _config.minimumFrameInterval = CMTimeMake(1, _bar.fps);
    _config.queueDepth = 4;
    _config.pixelFormat = recording_format(_gif, _bar.clicks);
    if (_config.pixelFormat != kCVPixelFormatType_32BGRA)
        _config.colorMatrix = kCGDisplayStreamYCbCrMatrix_ITU_R_709_2;
    _config.showsCursor = _bar.cursor;
    if (@available(macOS 15.0, *)) _config.showMouseClicks = _bar.clicks && _bar.cursor;
    if (_bar.audio) {
        _config.capturesAudio = YES;
        _config.sampleRate = 48000;
        _config.channelCount = 2;
        _config.excludesCurrentProcessAudio = YES;
    }
    _stream = [[SCStream alloc] initWithFilter:filter configuration:_config delegate:self];
    if (![_stream addStreamOutput:self type:SCStreamOutputTypeScreen sampleHandlerQueue:_queue error:nil] ||
        (_bar.audio && ![_stream addStreamOutput:self type:SCStreamOutputTypeAudio sampleHandlerQueue:_queue error:nil]) ||
        ![self prepareWriter]) {
        [self saveRecording:NO];
        return;
    }
    [_stream startCaptureWithCompletionHandler:^(NSError *error) {
        dispatch_async(dispatch_get_main_queue(), ^{
            self->_starting = NO;
            if (self != g_recording || self->_bar.finishing) return;
            if (error) {
                [self finish:NO];
                return;
            }
            self->_started = CACurrentMediaTime();
            self->_bar.live = true;
            self->_bar.hover = 0;
            [self updateFrame];
            if (self->_panel.keyWindow) [self->_panel orderOut:nil];
            [self positionBar];
            [self->_panel orderFrontRegardless];
            if (self->_quitting) [self finish:NO];
        });
    }];
}

- (void)tick:(NSTimer *)timer {
    (void)timer;
    double now = CACurrentMediaTime();
    if (_deadline) {
        int remaining = MAX(0, (int)ceil(_deadline - now));
        if (!remaining) [self performAction:SNIP_REC_START];
        else if (_remaining != remaining) {
            _remaining = remaining;
            [self updatePopup];
        }
    } else if (_bar.live && !_bar.paused && !_bar.finishing) {
        int seconds = (int)(now - _started);
        BOOL dim = now - _started - seconds >= 0.5;
        if (seconds != _bar.seconds || _bar.dim_dot != dim) {
            if (seconds != _bar.seconds) {
                NSDictionary *attr = [NSFileManager.defaultManager attributesOfItemAtPath:_file.path error:nil];
                _bar.file_bytes = attr.fileSize;
            }
            _bar.dim_dot = dim;
            _bar.seconds = seconds;
            self.needsDisplay = YES;
        }
    }
}

- (void)finish:(BOOL)discard {
    if (_bar.finishing) return;
    _bar.finishing = true;
    [_popup orderOut:nil];
    _discard = discard;
    [_timer invalidate];
    self.needsDisplay = YES;
    if (!_stream) {
        [self cleanup];
        return;
    }
    CMTime end = host_time();
    [_stream stopCaptureWithCompletionHandler:^(NSError *error) {
        (void)error;
        dispatch_async(self->_queue, ^{ [self finalizeFile:end]; });
    }];
}

- (void)finishMovie:(CMTime)stop {
    /* With an empty or muted audio track AVAssetWriter can truncate a
     * stationary desktop at the last changed frame, ignoring the end time. */
    CMTime tailTime = CMTimeSubtract(stop, CMTimeMake(1, _bar.fps));
    if (_tail && _video.readyForMoreMediaData && CMTimeCompare(tailTime, _last) > 0) {
        [_adaptor appendPixelBuffer:_tail withPresentationTime:tailTime];
    }
    if (_tail) CVPixelBufferRelease(_tail);
    _tail = NULL;
    if (_writer.status != AVAssetWriterStatusWriting) {
        dispatch_async(dispatch_get_main_queue(), ^{ [self saveRecording:NO]; });
        return;
    }
    if (CMTimeCompare(stop, _last) > 0) [_writer endSessionAtSourceTime:stop];
    [_video markAsFinished];
    [_writer finishWritingWithCompletionHandler:^{
        dispatch_async(dispatch_get_main_queue(), ^{ [self saveRecording:self->_writer.status == AVAssetWriterStatusCompleted]; });
    }];
}

- (void)finalizeFile:(CMTime)end {
    _closed = YES;
    if (_silence) CFRelease(_silence);
    BOOL valid = !_failed && CMTIME_IS_VALID(_last) && !_discard;
    CMTime stop = CMTimeSubtract(CMTimeSubtract(_paused ? _pauseTime : end, _origin), _cut);
    if (_gif) {
        if (valid) valid = [self flushGIF:stop final:YES];
        else snip_core_rec_cancel();
        if (_gifFile && fclose(_gifFile)) valid = NO;
        _gifFile = NULL;
    } else if (valid && _writer.status == AVAssetWriterStatusWriting) {
        [_audio markAsFinished];
        /* A burst of changes just before stop may still fill the encoder.
         * Wait off the main thread for the final slot instead of dropping it. */
        if (_tail && !_video.readyForMoreMediaData) {
            [_video requestMediaDataWhenReadyOnQueue:_queue usingBlock:^{ [self finishMovie:stop]; }];
        } else [self finishMovie:stop];
        return;
    } else {
        if (_tail) CVPixelBufferRelease(_tail);
        [_writer cancelWriting];
        valid = NO;
    }
    dispatch_async(dispatch_get_main_queue(), ^{ [self saveRecording:valid]; });
}

- (int)recordingState {
    if (!_bar.live || _bar.finishing) return -1;
    return _bar.paused ? 2 : 1;
}

- (void)displayChanged {
    if (macos_media_screen_changed(_screen, _screenFrame, _scale)) [self finish:NO];
}

- (BOOL)requestQuit {
    _quitting = YES;
    if (!_starting) [self finish:NO];
    return YES;
}

- (void)performAction:(int)action {
    if (_bar.finishing || _starting || (_deadline && action != SNIP_REC_CANCEL && action != SNIP_REC_START)) return;
    if (_bar.live && action < SNIP_REC_MUTE && action != SNIP_REC_CURSOR) return;
    if (!_deadline || action != SNIP_REC_START) snip_core_record_event((uint32_t)action);
    switch (action) {
        case SNIP_REC_FORMAT:
            _bar.format ^= 1;
            _formatChanged = YES;
            _bar.hover = 0;
            _bar.fps = _bar.format == 1 ? _gifFPS : _videoFPS;
            [self updateFrame];
            [self positionBar];
            break;
        case SNIP_REC_FPS: {
            int rates[] = {10, 15, 24, 25, 30, 50, 60};
            int i = 0;
            while (i < 7 && rates[i] <= _bar.fps) ++i;
            _bar.fps = rates[i % (_bar.format ? 6 : 7)];
            if (_bar.format == 1) _gifFPS = _bar.fps;
            else _videoFPS = _bar.fps;
            break;
        }
        case SNIP_REC_AUDIO: _bar.audio = _bar.audio ? 0 : 1; break;
        case SNIP_REC_CURSOR:
            _bar.cursor = !_bar.cursor;
            _config.showsCursor = _bar.cursor;
            if (@available(macOS 15.0, *)) _config.showMouseClicks = _bar.clicks && _bar.cursor;
            if (_stream) [_stream updateConfiguration:_config completionHandler:nil];
            break;
        case SNIP_REC_CLICK:
            if (@available(macOS 15.0, *)) {
                if (_bar.cursor) _bar.clicks = !_bar.clicks;
            }
            break;
        case SNIP_REC_TIMER: _bar.countdown = _bar.countdown ? 0 : (_prefs.rec_countdown ?: 3); break;
        case SNIP_REC_START:
            if (!_timer) {
                _timer = [NSTimer scheduledTimerWithTimeInterval:0.1 target:self selector:@selector(tick:) userInfo:nil repeats:YES];
            }
            if (_bar.countdown && !_deadline) {
                _remaining = _bar.countdown;
                _deadline = CACurrentMediaTime() + _remaining;
                _panel.alphaValue = 0;
                _panel.ignoresMouseEvents = YES;
                [self updateFrame];
            } else {
                _deadline = 0;
                _starting = YES;
                _noticesPaused = YES;
                macos_pause_notices(YES);
                _panel.alphaValue = 1;
                _panel.ignoresMouseEvents = NO;
                [self updateFrame];
                snip_core_record_remember(&_bar, _formatChanged);
                [SCShareableContent getShareableContentExcludingDesktopWindows:NO onScreenWindowsOnly:NO
                    completionHandler:^(SCShareableContent *content, NSError *error) {
                        (void)error;
                        dispatch_async(dispatch_get_main_queue(), ^{ [self startStream:content]; });
                    }];
            }
            break;
        case SNIP_REC_CANCEL: [self cleanup]; return;
        case SNIP_REC_MUTE:
            _bar.muted = !_bar.muted;
            {
                BOOL muted = _bar.muted;
                dispatch_async(_queue, ^{ self->_muted = muted; });
            }
            break;
        case SNIP_REC_PAUSE: {
            _bar.paused = !_bar.paused;
            [self updateFrame];
            BOOL pause = _bar.paused;
            CMTime now = host_time();
            if (pause) _pausedAt = CACurrentMediaTime();
            else _started += CACurrentMediaTime() - _pausedAt;
            dispatch_async(_queue, ^{
                if (pause) self->_pauseTime = now;
                else self->_cut = CMTimeAdd(self->_cut, CMTimeSubtract(now, self->_pauseTime));
                self->_paused = pause;
            });
            break;
        }
        case SNIP_REC_DISCARD: [self finish:YES]; return;
        case SNIP_REC_STOP: [self finish:NO]; return;
    }
    [self updatePopup];
    self.needsDisplay = YES;
}

@end

/* Ignore changes on other displays. Screen indices can change independently
 * of the selected display's geometry. */
bool macos_media_screen_changed(NSScreen *source, NSRect frame, CGFloat scale) {
    NSNumber *sid = source.deviceDescription[@"NSScreenNumber"];
    for (NSScreen *screen in NSScreen.screens) {
        if ([screen.deviceDescription[@"NSScreenNumber"] isEqual:sid])
            return !NSEqualRects(frame, screen.frame) || screen.backingScaleFactor != scale;
    }
    return true;
}

void macos_record_display_changed(void) {
    [g_recording displayChanged];
}

/* Prepare the selected region and wait for the user to press Record. */
void macos_record_start(void *ctx, int32_t display_index, snip_rect_t region, bool as_gif) {
    NSScreen *screen = macos_capture_screen(ctx, display_index);
    if (g_recording || !screen) return;
    if (region.right - region.left < 16 || region.bottom - region.top < 16) return;
    g_recording = [[SnipRecordView alloc] initWithFrame:NSMakeRect(0, 0, 1, 1)];
    [g_recording present:screen region:region gif:as_gif];
}

BOOL macos_finish_recording(void) {
    return [g_recording requestQuit];
}


int macos_record_state(void) {
    return [g_recording recordingState];
}

void macos_record_command(BOOL stop) {
    if (macos_record_state() > 0) [g_recording performAction:stop ? SNIP_REC_STOP : SNIP_REC_PAUSE];
}
