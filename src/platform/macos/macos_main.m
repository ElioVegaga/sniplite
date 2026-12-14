/*
 * macos_main.m
 *
 * macOS application entrypoint, status bar menu, hotkeys, and F1-F4 event tap.
 */

#import "macos_platform.h"
#import <Carbon/Carbon.h>
#import <ServiceManagement/ServiceManagement.h>
#include <mach/mach_time.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static macos_context_t g_mac_ctx;
BOOL macos_finish_recording(void);
void macos_record_command(BOOL stop);
bool macos_pin_hotkey(snip_hotkey_t key);

/* Quartz warps in desktop points without posting a mouse-moved event. */
static void macos_nudge_cursor(void *ctx, int32_t display, int32_t dx, int32_t dy) {
    macos_context_t *mac = ctx;
    if (display < 0 || display >= mac->display_count) return;
    macos_display_slot_t *slot = &mac->slots[display];
    NSPoint mouse = NSEvent.mouseLocation;
    NSRect f = slot->screen.frame;
    if (!NSPointInRect(mouse, f)) return;
    CGFloat scale = slot->scale_factor;
    int32_t x = (int32_t)floor((mouse.x - NSMinX(f)) * scale) + dx;
    int32_t y = (int32_t)floor((NSMaxY(f) - mouse.y) * scale) + dy;
    x = MAX(0, MIN(slot->pixel_width - 1, x));
    y = MAX(0, MIN(slot->pixel_height - 1, y));
    CGPoint origin = CGDisplayBounds(slot->cg_display_id).origin;
    if (CGWarpMouseCursorPosition(CGPointMake(origin.x + x / scale, origin.y + y / scale)) == kCGErrorSuccess) {
        snip_pointer_event_t ev = { .display_index = display, .kind = SNIP_POINTER_MOVE, .x = x, .y = y };
        snip_core_on_pointer(&ev);
    }
}

static void macos_tooltip_timer(void *ctx, uint32_t delay_ms) {
    (void)ctx;
    static NSTimer *timer;
    [timer invalidate];
    timer = nil;
    if (!delay_ms) return;
    timer = [NSTimer scheduledTimerWithTimeInterval:delay_ms / 1000.0 repeats:NO block:^(NSTimer *fired) {
        if (timer != fired) return;
        timer = nil;
        snip_core_show_tooltip();
    }];
}

/* Return monotonic time in milliseconds via mach_absolute_time. */
static double macos_now_ms(void *ctx) {
    (void)ctx;
    static mach_timebase_info_data_t tb = { 0, 0 };
    if (tb.denom == 0) {
        mach_timebase_info(&tb);
    }
    uint64_t ticks = mach_absolute_time();
    return ((double)ticks * (double)tb.numer / (double)tb.denom) / 1e6;
}

/* Terminate the Cocoa event loop cleanly. */
static void macos_request_quit(void *ctx) {
    (void)ctx;
    [NSApp terminate:nil];
}

/* Carbon key codes indexed by the same tokens used to record preferences. */
static const uint8_t mac_keys[] = {
    [9] = kVK_Tab,
    [32] = kVK_Space, kVK_PageUp, kVK_PageDown, kVK_End, kVK_Home,
    kVK_LeftArrow, kVK_UpArrow, kVK_RightArrow, kVK_DownArrow,
    [45] = kVK_Help, kVK_ForwardDelete,
    ['0'] = kVK_ANSI_0, kVK_ANSI_1, kVK_ANSI_2, kVK_ANSI_3, kVK_ANSI_4,
    kVK_ANSI_5, kVK_ANSI_6, kVK_ANSI_7, kVK_ANSI_8, kVK_ANSI_9,
    ['A'] = kVK_ANSI_A, kVK_ANSI_B, kVK_ANSI_C, kVK_ANSI_D, kVK_ANSI_E,
    kVK_ANSI_F, kVK_ANSI_G, kVK_ANSI_H, kVK_ANSI_I, kVK_ANSI_J, kVK_ANSI_K,
    kVK_ANSI_L, kVK_ANSI_M, kVK_ANSI_N, kVK_ANSI_O, kVK_ANSI_P, kVK_ANSI_Q,
    kVK_ANSI_R, kVK_ANSI_S, kVK_ANSI_T, kVK_ANSI_U, kVK_ANSI_V, kVK_ANSI_W,
    kVK_ANSI_X, kVK_ANSI_Y, kVK_ANSI_Z,
    [0x60] = kVK_ANSI_Keypad0, kVK_ANSI_Keypad1, kVK_ANSI_Keypad2, kVK_ANSI_Keypad3, kVK_ANSI_Keypad4,
    kVK_ANSI_Keypad5, kVK_ANSI_Keypad6, kVK_ANSI_Keypad7, kVK_ANSI_Keypad8, kVK_ANSI_Keypad9,
    [0x70] = kVK_F1, kVK_F2, kVK_F3, kVK_F4, kVK_F5, kVK_F6, kVK_F7,
    kVK_F8, kVK_F9, kVK_F10, kVK_F11, kVK_F12, kVK_F13, kVK_F14, kVK_F15,
    kVK_F16, kVK_F17, kVK_F18, kVK_F19, kVK_F20,
    [192] = kVK_ANSI_Grave
};

/* Carbon uses zero for A. An unsupported INI key must never grab it. */
int macos_hotkey_code(uint32_t key) {
    if (key >= sizeof(mac_keys) || (!mac_keys[key] && key != 'A')) return -1;
    return mac_keys[key];
}

uint32_t macos_hotkey_modifiers(uint32_t modifiers) {
    UInt32 mods = 0;
    if (modifiers & SNIP_MOD_CTRL) mods |= controlKey;
    if (modifiers & SNIP_MOD_ALT) mods |= optionKey;
    if (modifiers & SNIP_MOD_SHIFT) mods |= shiftKey;
    if (modifiers & SNIP_MOD_SUPER) mods |= cmdKey;
    return mods;
}

uint32_t macos_pref_key(unsigned short code) {
    if (code == kVK_Escape) return 27;
    if (code == kVK_Delete) return 8;
    if (code == kVK_Return || code == kVK_ANSI_KeypadEnter) return 13;
    if (code == kVK_ANSI_A) return 'A';
    for (unsigned i = 0; i < sizeof(mac_keys); i++) {
        if (mac_keys[i] == code) return i;
    }
    return 0;
}

static EventHotKeyRef g_hotkeys[SNIP_HOTKEY_COUNT];
static snip_hotkey_t g_bindings[SNIP_HOTKEY_COUNT];
static UInt32 g_tokens[SNIP_HOTKEY_COUNT], g_next_token, g_long_token;
static snip_hotkey_t g_overlay_pin, g_long_save;
static bool g_autostart;
static bool g_pin_top;
static bool g_hotkeys_disabled;
static bool g_yielding;

static void sync_hotkeys(bool suspend);
#import "macos_cli.m"

/* Pick the screen under the pointer or the screen containing the largest
 * visible part of the foreground application's first ordinary window. */
static void macos_quick_save(bool window_only) {
    if (!window_only) {
        NSPoint mouse = NSEvent.mouseLocation;
        for (NSScreen *screen in NSScreen.screens) {
            if (!NSMouseInRect(mouse, screen.frame, NO)) continue;
            NSNumber *number = screen.deviceDescription[@"NSScreenNumber"];
            snip_core_quick_save_display(number.intValue, NULL);
            return;
        }
        return;
    }
    pid_t pid = NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier;
    NSArray *windows = CFBridgingRelease(CGWindowListCopyWindowInfo(
        kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID));
    for (NSDictionary *info in windows) {
        if ([info[(__bridge NSString *)kCGWindowOwnerPID] intValue] != pid ||
            [info[(__bridge NSString *)kCGWindowLayer] intValue] != 0) continue;
        CGRect box;
        if (!CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)info[(__bridge NSString *)kCGWindowBounds], &box) ||
            CGRectIsEmpty(box)) continue;
        CGFloat largest = 0;
        CGDirectDisplayID target = 0;
        snip_rect_t region = {0};
        for (NSScreen *screen in NSScreen.screens) {
            NSNumber *number = screen.deviceDescription[@"NSScreenNumber"];
            CGRect display = CGDisplayBounds(number.unsignedIntValue);
            CGRect part = CGRectIntersection(box, display);
            CGFloat area = part.size.width * part.size.height;
            if (CGRectIsEmpty(part) || area <= largest) continue;
            largest = area;
            target = number.unsignedIntValue;
            part = CGRectOffset(part, -display.origin.x, -display.origin.y);
            CGFloat scale = screen.backingScaleFactor;
            region = (snip_rect_t){(int32_t)llround(CGRectGetMinX(part) * scale), (int32_t)llround(CGRectGetMinY(part) * scale),
                                   (int32_t)llround(CGRectGetMaxX(part) * scale), (int32_t)llround(CGRectGetMaxY(part) * scale)};
        }
        if (!target) continue;
        snip_core_quick_save_display((int32_t)target, &region);
        return;
    }
}

static void dispatch_hotkey(uint32_t token) {
    /* A queued press belongs to one registration, even after a rebind. */
    uint32_t slot = 0;
    while (slot < SNIP_HOTKEY_COUNT && g_tokens[slot] != token) ++slot;
    if (slot == SNIP_HOTKEY_COUNT || !g_hotkeys[slot] || g_mac_ctx.capture_pending || snip_core_is_capturing()) return;
    if (macos_dialog_active() || macos_pin_hotkey(g_bindings[slot])) return;
    if (slot != SNIP_HOTKEY_RECORD || !macos_record_state()) snip_core_on_hotkey(slot);
    if (slot == SNIP_HOTKEY_PIN) macos_pin_clipboard(&g_mac_ctx);
    else if (slot == SNIP_HOTKEY_QUICK || slot == SNIP_HOTKEY_WINDOW) macos_quick_save(slot == SNIP_HOTKEY_WINDOW);
}

/* Intercept special top-row events only for configured shortcuts. */
static CGEventRef top_row_event_callback(CGEventTapProxy proxy,
                                         CGEventType type,
                                         CGEventRef event,
                                         void *user_info) {
    (void)proxy;
    (void)user_info;
    if (type == kCGEventTapDisabledByTimeout || type == kCGEventTapDisabledByUserInput) {
        if (g_mac_ctx.event_tap) CGEventTapEnable(g_mac_ctx.event_tap, true);
        return event;
    }

    uint32_t key = 0;
    bool down = type == kCGEventKeyDown;
    bool repeat = false;
    if ((uint32_t)type == 14u) {
        NSEvent *ev = [NSEvent eventWithCGEvent:event];
        if (ev.subtype != 8) return event;
        unsigned special = (ev.data1 >> 16) & 65535;
        if (special == 3) key = 0x70;
        if (special == 2) key = 0x71;
        down = ((ev.data1 >> 8) & 255) == 10;
        repeat = (ev.data1 & 1) != 0;
    } else {
        int64_t code = CGEventGetIntegerValueField(event, kCGKeyboardEventKeycode);
        if (code == 160) key = 0x72;
        if (code == 177 || code == 131) key = 0x73;
        repeat = CGEventGetIntegerValueField(event, kCGKeyboardEventAutorepeat) != 0;
    }
    if (!key) return event;
    /* Pair releases with the press we swallowed, even after opening an overlay. */
    static bool held[4];
    bool *pressed = &held[key - 0x70];
    if (!down || repeat) {
        bool consumed = *pressed;
        if (!down) *pressed = false;
        return consumed ? NULL : event;
    }
    *pressed = false;
    CGEventFlags flags = CGEventGetFlags(event);
    uint32_t modifiers = 0;
    if (flags & kCGEventFlagMaskShift) modifiers |= SNIP_MOD_SHIFT;
    if (flags & kCGEventFlagMaskControl) modifiers |= SNIP_MOD_CTRL;
    if (flags & kCGEventFlagMaskAlternate) modifiers |= SNIP_MOD_ALT;
    if (flags & kCGEventFlagMaskCommand) modifiers |= SNIP_MOD_SUPER;
    if (snip_core_prefs_recording_key()) {
        *pressed = true;
        dispatch_async(dispatch_get_main_queue(), ^{ macos_prefs_function_key(key, modifiers); });
        return NULL;
    }
    /* A special top-row key (e.g. Mission Control) has no ordinary keyDown
     * while global bindings are suspended. Route it only to its own editor. */
    snip_hotkey_t toggle = g_mac_ctx.editor_toggle;
    if ((key == g_overlay_pin.key && modifiers == g_overlay_pin.modifiers) ||
        (key == toggle.key && modifiers == toggle.modifiers)) {
        for (int i = 0; i < g_mac_ctx.display_count; ++i) {
            NSPanel *panel = (__bridge NSPanel *)g_mac_ctx.slots[i].overlay_panel;
            if (!panel.keyWindow) continue;
            *pressed = true;
            dispatch_async(dispatch_get_main_queue(), ^{
                if (panel.keyWindow && panel.visible && !macos_dialog_active())
                    snip_core_on_key(&(snip_key_event_t){i, SNIP_KEY_UNKNOWN, modifiers, true, key});
            });
            return NULL;
        }
    }
    if (key == g_long_save.key && modifiers == g_long_save.modifiers) {
        *pressed = true;
        UInt32 token = g_long_token;
        dispatch_async(dispatch_get_main_queue(), ^{ macos_long_hotkey(token); });
        return NULL;
    }
    for (uint32_t slot = 0; slot < SNIP_HOTKEY_COUNT; slot++) {
        if (!g_hotkeys[slot] || g_bindings[slot].key != key || g_bindings[slot].modifiers != modifiers) continue;
        *pressed = true;
        UInt32 token = g_tokens[slot];
        dispatch_async(dispatch_get_main_queue(), ^{ dispatch_hotkey(token); });
        return NULL;
    }
    return event;
}

/* A disabled or untrusted app must not intercept system keys. */
void macos_sync_event_tap(void) {
    uint32_t toggle = g_mac_ctx.editor_toggle.key;
    bool needed = snip_core_prefs_recording_key() || (g_overlay_pin.key >= 0x70 && g_overlay_pin.key <= 0x73) ||
        (toggle >= 0x70 && toggle <= 0x73) || (g_long_save.key >= 0x70 && g_long_save.key <= 0x73);
    for (int i = 0; i < SNIP_HOTKEY_COUNT; ++i)
        if (g_hotkeys[i] && g_bindings[i].key >= 0x70 && g_bindings[i].key <= 0x73) needed = true;
    bool allowed = needed && macos_has_accessibility_permission();
    if (!allowed || (g_mac_ctx.event_tap && !CFMachPortIsValid(g_mac_ctx.event_tap))) {
        if (g_mac_ctx.event_tap) {
            CFRunLoopRemoveSource(CFRunLoopGetMain(), g_mac_ctx.event_tap_source, kCFRunLoopCommonModes);
            CFMachPortInvalidate(g_mac_ctx.event_tap);
            CFRelease(g_mac_ctx.event_tap_source);
            CFRelease(g_mac_ctx.event_tap);
            g_mac_ctx.event_tap = NULL;
            g_mac_ctx.event_tap_source = NULL;
        }
        if (!allowed) return;
    }
    if (g_mac_ctx.event_tap) {
        if (!CGEventTapIsEnabled(g_mac_ctx.event_tap)) CGEventTapEnable(g_mac_ctx.event_tap, true);
        return;
    }
    CGEventMask mask = CGEventMaskBit(kCGEventKeyDown) | CGEventMaskBit(kCGEventKeyUp) | ((CGEventMask)1 << 14);
    CFMachPortRef tap = CGEventTapCreate(kCGSessionEventTap,
                                         kCGHeadInsertEventTap,
                                         kCGEventTapOptionDefault,
                                         mask,
                                         top_row_event_callback,
                                         NULL);
    if (tap == NULL) {
        return;
    }
    CFRunLoopSourceRef src = CFMachPortCreateRunLoopSource(kCFAllocatorDefault, tap, 0);
    CFRunLoopAddSource(CFRunLoopGetMain(), src, kCFRunLoopCommonModes);
    CGEventTapEnable(tap, true);
    g_mac_ctx.event_tap = tap;
    g_mac_ctx.event_tap_source = src;
}

/* Give a configured shortcut priority over the temporary recording key.
 * A queued press from an earlier take must not pause a new recording. */
static EventHotKeyRef pause_key;
static UInt32 pause_generation;
static bool pause_down;

static bool sync_pause(bool enable) {
    enable = enable && macos_record_state() > 0 && !g_hotkeys_disabled && !g_yielding &&
        !g_mac_ctx.capture_pending && !snip_core_is_capturing() && !macos_long_active() &&
        !snip_core_prefs_recording_key();
    for (int i = 0; enable && i < SNIP_HOTKEY_COUNT; ++i) {
        if (g_bindings[i].key == 'P' && g_bindings[i].modifiers == (SNIP_MOD_CTRL | SNIP_MOD_SHIFT))
            enable = false;
    }
    if (!enable && pause_key) {
        UnregisterEventHotKey(pause_key);
        pause_key = NULL;
        pause_down = false;
    } else if (enable && !pause_key) {
        EventHotKeyID id = { 'SNPR', ++pause_generation };
        if (RegisterEventHotKey(kVK_ANSI_P, controlKey | shiftKey, id, GetApplicationEventTarget(), 0, &pause_key) != noErr)
            pause_key = NULL;
    }
    return pause_key != NULL;
}

/* Dispatch one currently registered Carbon hotkey. */
static OSStatus hotkey_handler(EventHandlerCallRef next, EventRef event, void *user_data) {
    (void)next;
    (void)user_data;
    EventHotKeyID id;
    if (GetEventParameter(event, kEventParamDirectObject, typeEventHotKeyID, NULL, sizeof(id), NULL, &id) == noErr) {
        bool down = GetEventKind(event) == kEventHotKeyPressed;
        if (id.signature == 'SNIP' && down) dispatch_hotkey(id.id);
        if (id.signature == 'SNLN' && down) macos_long_hotkey(id.id);
        if (id.signature == 'SNPR' && pause_key && id.id == pause_generation && pause_down != down) {
            pause_down = down;
            if (down && !macos_dialog_active()) macos_record_command(NO);
        }
    }
    return noErr;
}

static void sync_hotkeys(bool suspend) {
    if (cli_once) {
        if (macos_pause_shortcut) macos_pause_shortcut(!suspend);
        macos_sync_event_tap();
        return;
    }
    suspend = suspend || g_hotkeys_disabled || g_yielding;
    snip_hotkey_t wanted[SNIP_HOTKEY_COUNT] = {0};
    for (int i = 0; i < SNIP_HOTKEY_COUNT; i++) {
        if (!suspend) wanted[i] = snip_core_hotkey(i);
        if (wanted[i].key == g_long_save.key && wanted[i].modifiers == g_long_save.modifiers) wanted[i].key = 0;
        if (wanted[i].key == g_bindings[i].key && wanted[i].modifiers == g_bindings[i].modifiers) continue;
        if (g_hotkeys[i]) UnregisterEventHotKey(g_hotkeys[i]);
        g_hotkeys[i] = NULL;
        g_bindings[i] = wanted[i];
    }
    if (macos_pause_shortcut) macos_pause_shortcut(!suspend);
    if (suspend) {
        if (g_hotkeys_disabled || g_yielding) macos_sync_event_tap();
        return;
    }
    uint32_t failures = 0;
    for (uint32_t i = 0; i < SNIP_HOTKEY_COUNT; i++) {
        if (!wanted[i].key || g_hotkeys[i]) continue;
        UInt32 mods = macos_hotkey_modifiers(wanted[i].modifiers);
        EventHotKeyID id = { 'SNIP', ++g_next_token };
        g_tokens[i] = id.id;
        int code = macos_hotkey_code(wanted[i].key);
        if (code < 0 || RegisterEventHotKey((UInt32)code, mods, id, GetApplicationEventTarget(), 0, &g_hotkeys[i]) != noErr) {
            g_hotkeys[i] = NULL;
            failures |= 1u << i;
        }
    }
    snip_core_hotkey_errors(failures);
    macos_sync_event_tap();
}

/* Only the matching global binding yields to a scrolling capture. */
void macos_reserve_long_save(snip_hotkey_t key, uint32_t token) {
    g_long_token = token;
    if (key.key == g_long_save.key && key.modifiers == g_long_save.modifiers) return;
    g_long_save = key;
    sync_hotkeys(snip_core_is_capturing() || g_mac_ctx.capture_pending);
}

void macos_refresh_appearance(void) {
    /* Match language and region the same way as AppKit, including zh-HK
     * and the user's ordered fallback languages. Keep this off the F1 path. */
    static uint32_t language;
    if (!language) {
        NSArray *codes = @[@"en", @"zh-Hans", @"zh-Hant", @"ja", @"ko", @"fr", @"de", @"es"];
        NSString *preferred = [NSBundle preferredLocalizationsFromArray:codes].firstObject;
        NSUInteger index = [codes indexOfObject:preferred];
        language = index < codes.count ? (uint32_t)index + 1 : 1;
    }
    NSAppearanceName name = [NSApp.effectiveAppearance bestMatchFromAppearancesWithNames:
                             @[NSAppearanceNameAqua, NSAppearanceNameDarkAqua]];
    snip_core_set_system(language, [name isEqualToString:NSAppearanceNameDarkAqua]);
}

/* Match the foreground application only on activation or a settings change.
 * Avoid work on the capture path and unsubscribe for an empty list. */
static bool yield_to_frontmost(void) {
    const char *list = snip_core_block_apps();
    if (!*list) return false;
    NSRunningApplication *app = NSWorkspace.sharedWorkspace.frontmostApplication;
    if (!app || app.processIdentifier == NSRunningApplication.currentApplication.processIdentifier) return false;
    for (NSString *part in [[NSString stringWithUTF8String:list] componentsSeparatedByString:@"|"]) {
        NSString *name = [part stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
        if (name.length && ([name caseInsensitiveCompare:app.executableURL.lastPathComponent ?: @""] == NSOrderedSame ||
                            [name caseInsensitiveCompare:app.bundleURL.lastPathComponent ?: @""] == NSOrderedSame ||
                            [name caseInsensitiveCompare:app.localizedName ?: @""] == NSOrderedSame ||
                            [name caseInsensitiveCompare:app.bundleIdentifier ?: @""] == NSOrderedSame)) return true;
    }
    return false;
}

static void watch_foreground(void) {
    static id observer;
    NSNotificationCenter *center = NSWorkspace.sharedWorkspace.notificationCenter;
    if (*snip_core_block_apps() && !observer) {
        observer = [center addObserverForName:NSWorkspaceDidActivateApplicationNotification object:nil
                                        queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note) {
            (void)note;
            bool blocked = yield_to_frontmost();
            if (blocked == g_yielding) return;
            g_yielding = blocked;
            sync_hotkeys(snip_core_is_capturing() || g_mac_ctx.capture_pending);
        }];
    } else if (!*snip_core_block_apps() && observer) {
        [center removeObserver:observer];
        observer = nil;
    }
    g_yielding = yield_to_frontmost();
}

void macos_apply_preferences(void) {
    if (cli_once) return;
    macos_update_schedule(&g_mac_ctx);
    snip_settings_t prefs = snip_core_settings();
    NSStatusItem *item = (__bridge NSStatusItem *)g_mac_ctx.status_item;
    if (item.visible != prefs.show_tray) item.visible = prefs.show_tray;
    if (prefs.autostart != g_autostart) {
        SMAppService *service = SMAppService.mainAppService;
        NSError *error = nil;
        BOOL changed = prefs.autostart ? [service registerAndReturnError:&error] : [service unregisterAndReturnError:&error];
        if (changed) g_autostart = prefs.autostart;
        else snip_core_set_autostart(g_autostart);
        NSWindow *window = (__bridge NSWindow *)g_mac_ctx.prefs_window;
        if (window.visible && (!changed || (prefs.autostart && service.status == SMAppServiceStatusRequiresApproval))) {
            NSAlert *alert = [NSAlert new];
            alert.messageText = macos_label("Login Items");
            alert.informativeText = error.localizedDescription ?: macos_label("Enable sniplite in System Settings to finish setup.");
            [alert addButtonWithTitle:macos_label("Open Settings")];
            [alert addButtonWithTitle:macos_label("Cancel")];
            [alert beginSheetModalForWindow:window completionHandler:^(NSModalResponse response) {
                if (response == NSAlertFirstButtonReturn) [SMAppService openSystemSettingsLoginItems];
            }];
        }
    }
    if (prefs.pin_top != g_pin_top) {
        g_pin_top = prefs.pin_top;
        NSArray<NSPanel *> *pins = (__bridge NSArray<NSPanel *> *)g_mac_ctx.pin_windows;
        for (NSPanel *pin in pins) pin.level = g_pin_top ? NSFloatingWindowLevel : NSNormalWindowLevel;
    }
    watch_foreground();
    if (macos_long_active()) macos_refresh_long_keys();
    sync_hotkeys(snip_core_is_capturing() || g_mac_ctx.capture_pending);
}

void macos_remember_app(void);
bool macos_pin_capture_begin(void *ctx, snip_display_list_t *list);
void macos_pin_edit_end(void);
static bool capture_begin(void *ctx, snip_display_list_t *displays) {
    if (macos_dialog_active() || [(__bridge NSWindow *)g_mac_ctx.prefs_window attachedSheet]) return false;
    macos_refresh_appearance();
    if (!macos_long_active()) macos_remember_app();
    if (!macos_pin_capture_begin(ctx, displays)) return false;
    g_overlay_pin = snip_core_pin_shortcut();
    sync_hotkeys(true);
    return true;
}

static void capture_end(void *ctx) {
    g_overlay_pin = (snip_hotkey_t){0};
    macos_capture_end(ctx);
    macos_pin_edit_end();
    sync_hotkeys(false);
    if (cli_once && !cli_pending.verb) cli_idle();
}

/* Draw a crisp 18x18 template menu bar icon (four corner viewfinder marks). */
static NSImage *create_menubar_icon(void) {
    NSImage *img = [NSImage imageWithSize:NSMakeSize(18, 18) flipped:NO drawingHandler:^BOOL(NSRect dst) {
        (void)dst;
        [[NSColor blackColor] setStroke];
        NSBezierPath *path = [NSBezierPath bezierPath];
        path.lineWidth = 1.6;
        path.lineCapStyle = NSLineCapStyleRound;
        path.lineJoinStyle = NSLineJoinStyleRound;

        [path moveToPoint:NSMakePoint(2.5, 11.5)];
        [path lineToPoint:NSMakePoint(2.5, 15.5)];
        [path lineToPoint:NSMakePoint(6.5, 15.5)];

        [path moveToPoint:NSMakePoint(11.5, 15.5)];
        [path lineToPoint:NSMakePoint(15.5, 15.5)];
        [path lineToPoint:NSMakePoint(15.5, 11.5)];

        [path moveToPoint:NSMakePoint(15.5, 6.5)];
        [path lineToPoint:NSMakePoint(15.5, 2.5)];
        [path lineToPoint:NSMakePoint(11.5, 2.5)];

        [path moveToPoint:NSMakePoint(6.5, 2.5)];
        [path lineToPoint:NSMakePoint(2.5, 2.5)];
        [path lineToPoint:NSMakePoint(2.5, 6.5)];

        [path moveToPoint:NSMakePoint(9.0, 6.5)];
        [path lineToPoint:NSMakePoint(9.0, 11.5)];
        [path moveToPoint:NSMakePoint(6.5, 9.0)];
        [path lineToPoint:NSMakePoint(11.5, 9.0)];
        [path stroke];
        return YES;
    }];
    img.template = YES;
    return img;
}

/* Display the current global binding without registering a second menu shortcut. */
static NSString *menu_label(NSString *title, uint32_t slot) {
    char binding[32];
    if (g_hotkeys_disabled) return title;
    snip_core_hotkey_label(slot, binding);
    return *binding ? [title stringByAppendingFormat:@"   %s", binding] : title;
}

/* Menu bar delegate routing status item clicks into Zig core actions. */
@interface SnipAppDelegate : NSObject <NSApplicationDelegate, NSMenuDelegate>
@end

@implementation SnipAppDelegate

- (void)onCapture:(id)sender {
    (void)sender;
    snip_core_on_action(SNIP_ACTION_CAPTURE);
}

- (void)onTogglePins:(id)sender {
    (void)sender;
    snip_core_on_action(SNIP_ACTION_TOGGLE_PINS);
}

- (void)onPinClipboard:(id)sender {
    (void)sender;
    macos_pin_clipboard(&g_mac_ctx);
}

- (void)onColorPick:(id)sender {
    (void)sender;
    snip_core_on_action(SNIP_ACTION_COLOR_PICK);
}

- (void)onPauseRecording:(id)sender {
    (void)sender;
    macos_record_command(NO);
}

- (void)onStopRecording:(id)sender {
    (void)sender;
    macos_record_command(YES);
}

- (void)onRecord:(id)sender {
    (void)sender;
    if (!macos_record_state()) snip_core_on_hotkey(SNIP_HOTKEY_RECORD);
}

- (void)onGif:(id)sender {
    (void)sender;
    if (!macos_record_state()) snip_core_capture_gif();
}

- (void)onClosePins:(id)sender {
    (void)sender;
    macos_pin_close_all(&g_mac_ctx);
}

- (void)onShortcuts:(id)sender {
    (void)sender;
    macos_settings_show_page(&g_mac_ctx, 6);
}

- (void)onDisableHotkeys:(id)sender {
    (void)sender;
    g_hotkeys_disabled = !g_hotkeys_disabled;
    sync_hotkeys(snip_core_is_capturing());
}

- (BOOL)applicationShouldHandleReopen:(NSApplication *)sender hasVisibleWindows:(BOOL)visible {
    (void)visible;
    if (macos_dialog_active()) {
        [sender.modalWindow makeKeyAndOrderFront:nil];
        return NO;
    }
    if (g_mac_ctx.display_count) {
        NSWindow *panel = (__bridge NSWindow *)g_mac_ctx.slots[0].overlay_panel;
        if (panel && !sender.keyWindow) [panel makeKeyAndOrderFront:nil];
        return NO;
    }
    if (macos_app_replaced() || !macos_has_screen_permission(&g_mac_ctx))
        macos_settings_show_page(&g_mac_ctx, 7);
    else if (snip_core_settings().open_capture && !(NSEvent.modifierFlags & NSEventModifierFlagShift) &&
             !macos_record_state() && !macos_long_active() && !g_mac_ctx.capture_pending)
        snip_core_on_action(SNIP_ACTION_CAPTURE);
    else snip_core_on_action(SNIP_ACTION_OPEN_SETTINGS);
    return YES;
}

- (void)onPermissions:(id)sender {
    (void)sender;
    macos_settings_show_page(&g_mac_ctx, 7);
}

- (void)onSettings:(id)sender {
    (void)sender;
    snip_core_on_action(SNIP_ACTION_OPEN_SETTINGS);
}

- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)sender {
    (void)sender;
    return macos_finish_recording() ? NSTerminateLater : NSTerminateNow;
}

- (void)onQuit:(id)sender {
    (void)sender;
    snip_core_on_action(SNIP_ACTION_QUIT);
}

- (void)applicationDidChangeScreenParameters:(NSNotification *)note {
    (void)note;
    snip_core_display_changed();
    macos_media_display_changed();
}

- (void)applicationDidBecomeActive:(NSNotification *)note {
    (void)note;
    macos_refresh_appearance();
    macos_sync_event_tap();
    macos_preferences_refresh();
}

- (void)onLong:(id)sender {
    (void)sender;
    snip_core_on_action(SNIP_ACTION_LONG_CAPTURE);
}

- (void)onOCR:(id)sender {
    (void)sender;
    snip_core_on_action(SNIP_ACTION_OCR_SHOW);
}

- (void)menuNeedsUpdate:(NSMenu *)menu {
    [menu removeAllItems];
    menu.autoenablesItems = NO;
    BOOL idle = !macos_long_active();
    [menu addItemWithTitle:menu_label(macos_label("Capture"), SNIP_HOTKEY_CAPTURE) action:@selector(onCapture:) keyEquivalent:@""].enabled = idle;
    [menu addItemWithTitle:menu_label(macos_label("Pin Clipboard"), SNIP_HOTKEY_PIN) action:@selector(onPinClipboard:) keyEquivalent:@""];
    [menu addItemWithTitle:menu_label(macos_label("Color Picker"), SNIP_HOTKEY_PICKER) action:@selector(onColorPick:) keyEquivalent:@""].enabled = idle;
    [menu addItemWithTitle:menu_label(macos_label("Scrolling Capture"), SNIP_HOTKEY_LONG) action:@selector(onLong:) keyEquivalent:@""].enabled = idle;
    if (snip_core_settings().ocr_enabled)
        [menu addItemWithTitle:menu_label(macos_label("Recognize Text"), SNIP_HOTKEY_OCR) action:@selector(onOCR:) keyEquivalent:@""].enabled = idle;
    int state = macos_record_state();
    [menu addItemWithTitle:macos_label("Record GIF") action:@selector(onGif:) keyEquivalent:@""].enabled = idle && !state;
    [menu addItemWithTitle:menu_label(macos_label("Record Screen"), SNIP_HOTKEY_RECORD) action:@selector(onRecord:) keyEquivalent:@""].enabled = idle && !state;
    if (state > 0) {
        NSString *action = state == 2 ? macos_label("Resume Recording") :
                                        macos_label("Pause Recording");
        [menu addItemWithTitle:action action:@selector(onPauseRecording:) keyEquivalent:@""];
        [menu addItemWithTitle:macos_label("Stop Recording") action:@selector(onStopRecording:) keyEquivalent:@""];
    }
    if ([(__bridge NSArray *)g_mac_ctx.pin_windows count]) {
        NSString *title = macos_label("Pins");
        NSMenu *pins = [[NSMenu alloc] initWithTitle:title];
        NSString *toggle = g_mac_ctx.pins_hidden ? macos_label("Show All Pins")
                                                  : macos_label("Hide All Pins");
        [pins addItemWithTitle:menu_label(toggle, SNIP_HOTKEY_TOGGLE) action:@selector(onTogglePins:) keyEquivalent:@""].target = self;
        [pins addItemWithTitle:macos_label("Close All Pins")
                        action:@selector(onClosePins:) keyEquivalent:@""].target = self;
        [menu addItemWithTitle:title action:NULL keyEquivalent:@""].submenu = pins;
    }
    [menu addItem:[NSMenuItem separatorItem]];
    [menu addItemWithTitle:macos_label("Preferences…") action:@selector(onSettings:) keyEquivalent:@","];
    [menu addItemWithTitle:macos_label("Keyboard Shortcuts") action:@selector(onShortcuts:) keyEquivalent:@""];
    [menu addItemWithTitle:macos_label("Permissions…") action:@selector(onPermissions:) keyEquivalent:@""];
    [menu addItemWithTitle:macos_label("Disable Hotkeys") action:@selector(onDisableHotkeys:) keyEquivalent:@""].state =
        g_hotkeys_disabled ? NSControlStateValueOn : NSControlStateValueOff;
    [menu addItem:[NSMenuItem separatorItem]];
    [menu addItemWithTitle:macos_label("Quit sniplite") action:@selector(onQuit:) keyEquivalent:@"q"];
    for (NSMenuItem *mi in menu.itemArray) {
        mi.target = self;
    }
}

- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    (void)notification;
    macos_refresh_appearance();
    macos_ocr_refresh();
    if (@available(macOS 15.0, *)) snip_core_prefs_set_click_support(true);
    else snip_core_prefs_set_click_support(false);
    NSString *pictures = [NSSearchPathForDirectoriesInDomains(NSPicturesDirectory, NSUserDomainMask, YES) firstObject];
    if (pictures) snip_core_set_pictures(pictures.UTF8String);
    /* The long-capture bar owns Return, Esc and Save even in a one-off session. */
    EventTypeSpec spec[] = { {kEventClassKeyboard, kEventHotKeyPressed}, {kEventClassKeyboard, kEventHotKeyReleased} };
    if (InstallApplicationEventHandler(&hotkey_handler, 2, spec, NULL, NULL) == noErr)
        macos_pause_shortcut = sync_pause;
    cli_listen();

    /* Login, updates and permission checks must not accidentally take a shot. */
    NSArray *args = NSProcessInfo.processInfo.arguments;
    BOOL permissions = !cli_daemon && ([args containsObject:@"--recheck-permissions"] ||
                                       !macos_has_screen_permission(&g_mac_ctx));
    BOOL manual = !cli_daemon && !permissions && ![args containsObject:@"--updated"] &&
        [NSAppleEventManager.sharedAppleEventManager.currentAppleEvent paramDescriptorForKeyword:keyAEPropData].enumCodeValue != keyAELaunchedAsLogInItem;
    BOOL open = manual && snip_core_settings().open_capture;
    if (open && !(NSEvent.modifierFlags & NSEventModifierFlagShift)) {
        cli_once = true;
        snip_core_on_action(SNIP_ACTION_CAPTURE);
        if (!snip_core_is_capturing()) cli_once = false;
    }
    if (cli_once) {
        [NSNotificationCenter.defaultCenter addObserverForName:NSWindowWillCloseNotification
            object:nil queue:nil usingBlock:^(NSNotification *note) {
                (void)note;
                cli_idle();
            }];
        return;
    }

    NSStatusItem *item = [[NSStatusBar systemStatusBar] statusItemWithLength:NSVariableStatusItemLength];
    item.button.image = create_menubar_icon();
    item.button.toolTip = @"sniplite";
    NSMenu *menu = [[NSMenu alloc] init];
    menu.delegate = self;
    [self menuNeedsUpdate:menu];
    item.menu = menu;
    g_mac_ctx.status_item = (__bridge_retained void *)item;

    if (@available(macOS 13.0, *)) {
        SMAppServiceStatus status = SMAppService.mainAppService.status;
        g_autostart = status == SMAppServiceStatusEnabled || status == SMAppServiceStatusRequiresApproval;
        snip_core_sync_autostart(g_autostart);
    }
    macos_apply_preferences();
    if (permissions) macos_settings_show_page(&g_mac_ctx, 7);
    else if (open) snip_core_on_action(SNIP_ACTION_OPEN_SETTINGS);
}

@end

/* Strong global retaining the app delegate (NSApplication.delegate is weak under ARC). */
static SnipAppDelegate *g_app_delegate = nil;

/* Wait for the old process to release global shortcuts before reopening the
 * original path. Pass the bundle path and action as separate arguments. */
BOOL macos_relaunch(NSString *argument, NSError **error) {
    if (g_mac_ctx.capture_pending || [(__bridge NSArray *)g_mac_ctx.pin_windows count] ||
        ![NSFileManager.defaultManager isExecutableFileAtPath:NSBundle.mainBundle.executablePath]) {
        if (error) {
            NSString *msg = g_mac_ctx.capture_pending ? macos_label("Finish the current capture before restarting.") :
                [(__bridge NSArray *)g_mac_ctx.pin_windows count] ? macos_label("Save and close your pins before restarting.") :
                macos_label("Move sniplite to Applications and open it there before granting access.");
            *error = [NSError errorWithDomain:NSCocoaErrorDomain code:NSUserCancelledError
                                     userInfo:@{NSLocalizedDescriptionKey: msg}];
        }
        return NO;
    }
    NSTask *task = [NSTask new];
    task.executableURL = [NSURL fileURLWithPath:@"/bin/sh"];
    task.arguments = @[@"-c", (@"while kill -0 \"$1\" 2>/dev/null; do /bin/sleep 0.1; done\n"
                                "exec /usr/bin/open \"$2\" --args \"$3\""),
                       @"sniplite", @(getpid()).stringValue, NSBundle.mainBundle.bundlePath, argument];
    return [task launchAndReturnError:error];
}

/* Populate the platform vtable and launch the macOS accessory application. */
int main(int argc, const char **argv) {
    @autoreleasepool {
        int status = cli_main(argc, argv);
        if (status >= 0) return status;

        macos_permissions_init();
        g_mac_ctx.snap_queue = dispatch_queue_create("sniplite.snap", DISPATCH_QUEUE_SERIAL);

        snip_platform_t plat;
        memset(&plat, 0, sizeof(plat));
        plat.context = &g_mac_ctx;
        plat.now_ms = macos_now_ms;
        plat.capture_begin = capture_begin;
        plat.capture_map_cpu = macos_capture_map_cpu;
        plat.capture_end = capture_end;
        plat.snap_query_async = macos_snap_query_async;
        plat.layer_get = macos_layer_get;
        plat.layer_bind_texture = macos_layer_bind_texture;
        plat.layer_set_solid = macos_layer_set_solid;
        plat.layer_upload_dirty = macos_layer_upload_dirty;
        plat.layer_set_box = macos_layer_set_box;
        plat.layer_commit = macos_layer_commit;
        plat.text_measure = macos_text_measure;
        plat.text_rasterize = macos_text_rasterize;
        plat.clipboard_write_image = macos_clipboard_write_image;
        plat.clipboard_write_text = macos_clipboard_write_text;
        plat.image_save_file = macos_image_save_file;
        plat.image_save_dialog = macos_image_save_dialog;
        plat.pin_create = macos_pin_create;
        plat.pin_toggle_all = macos_pin_toggle_all;
        plat.pin_move_editor = macos_pin_move_editor;
        plat.ocr_recognize_async = macos_ocr_recognize_async;
        plat.settings_show = macos_settings_show;
        plat.config_path = macos_config_path;
        plat.config_read = snip_config_read;
        plat.config_replace = snip_config_replace;
        plat.request_quit = macos_request_quit;
        plat.ocr_show_result = macos_ocr_show_result;
        plat.ocr_panel = macos_ocr_panel;
        plat.long_capture_start = macos_long_capture_start;
        plat.record_start = macos_record_start;
        plat.record_state = macos_record_state;
        plat.choose_color = macos_choose_color;
        plat.list_fonts = macos_list_fonts;
        plat.confirm_exit = macos_confirm_exit;
        plat.hdr_output = macos_hdr_output;
        plat.picker_sample = macos_picker_sample;
        plat.tooltip_timer = macos_tooltip_timer;
        plat.nudge_cursor = macos_nudge_cursor;

        if (!snip_core_init(&plat)) {
            return 1;
        }

        NSApplication *app = [NSApplication sharedApplication];
        [app setActivationPolicy:NSApplicationActivationPolicyAccessory];
        g_app_delegate = [[SnipAppDelegate alloc] init];
        app.delegate = g_app_delegate;
        [app run];

        macos_long_cancel();
        snip_core_shutdown();
        return 0;
    }
}
