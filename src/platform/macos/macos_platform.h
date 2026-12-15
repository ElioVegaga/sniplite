/*
 * macos_platform.h
 *
 * Internal declarations shared across the Objective-C macOS platform backend.
 */

#ifndef SNIP_MACOS_PLATFORM_H
#define SNIP_MACOS_PLATFORM_H

#import <Cocoa/Cocoa.h>
#import <CoreGraphics/CoreGraphics.h>
#import <QuartzCore/QuartzCore.h>
#include <math.h>
#include "snip_core.h"

/* Copy the shared translation before the next lookup reuses its buffer. */
static inline NSString *macos_label(const char *english) {
    return [NSString stringWithUTF8String:snip_core_translate(english)];
}

/* Retained per-display capture and compositor layer state on macOS. */
typedef struct {
    __strong NSScreen *screen;
    CGDirectDisplayID cg_display_id;
    snip_point_t origin;
    CGImageRef captured_image;
    uint32_t *cpu_pixels;
    uint16_t *hdr_pixels;
    int32_t pixel_width;
    int32_t pixel_height;
    float scale_factor;
    void *overlay_panel;
    void *root_layer;
    void *layers[SNIP_LAYER_COUNT];
    uint64_t uploaded_tiles[8];
} macos_display_slot_t;

typedef struct {
    double start, grab, ready, focused, painted;
} macos_timing_t;

/* Global state for the macOS platform implementation. */
typedef struct {
    int32_t display_count;
    bool capture_pending;
    macos_display_slot_t slots[SNIP_MAX_DISPLAYS];
    struct {
        CGContextRef bitmap;
        int32_t display;
        snip_rect_t rect;
    } frozen;
    void *pin_windows;
    BOOL pins_hidden;
    snip_hotkey_t editor_toggle;
    void *prefs_window;
    void *status_item;
    CFMachPortRef event_tap;
    CFRunLoopSourceRef event_tap_source;
    dispatch_queue_t snap_queue, snap_ax_queue;
    CFArrayRef snap_windows;
    volatile int32_t snap_generation;
    CGWindowID snap_window;
    int32_t snap_display;
    macos_timing_t first, last;
} macos_context_t;

/* Permission checks and embedded permissions helpers (macos_permissions.m). */
void macos_permissions_init(void);
bool macos_app_replaced(void);
bool macos_has_screen_permission(macos_context_t *mac);
bool macos_has_accessibility_permission(void);
NSView *macos_permission_view(NSRect frame);
void macos_preferences_refresh(void);
void macos_update_start(macos_context_t *mac, bool install_now);
bool macos_update_command(macos_context_t *mac, bool install_now,
                          void (^complete)(uint32_t, NSString *, BOOL));
void macos_update_schedule(macos_context_t *mac);
bool macos_update_active(void);
BOOL macos_relaunch(NSString *argument, NSError **error);
void macos_sync_event_tap(void);
int macos_hotkey_code(uint32_t key);
uint32_t macos_hotkey_modifiers(uint32_t modifiers);
uint32_t macos_pref_key(unsigned short code);
int macos_record_state(void);
void macos_record_set_border(bool visible);
void macos_record_command(BOOL stop);
BOOL macos_finish_recording(void);
extern bool (*macos_pause_shortcut)(bool enable);
void macos_prefs_function_key(uint32_t key, uint32_t modifiers);
NSCursor *macos_cursor(snip_cursor_t kind, float scale, int32_t width);
NSScreen *macos_capture_screen(void *ctx, int32_t display);
NSString *macos_capture_stem(void);

/* Open the single unified Preferences window focused on a specific page. */
void macos_settings_show_page(macos_context_t *mac, uint32_t page_index);
void macos_pin_clipboard(macos_context_t *mac);
bool macos_pin_move_editor(void *ctx, int32_t dx, int32_t dy);
NSSize macos_pin_source(macos_context_t *mac, NSPasteboard *pb, NSURL *file);
NSURL *macos_auto_image(NSString *dir, NSString *ext, const char *staged);
bool macos_copy_hdr(const uint8_t *png, size_t length, const uint32_t *bgra, int32_t w, int32_t h);
void macos_cli_saved(NSString *file);

/* Capture & accessibility element snap functions (macos_capture.m). */
int macos_desktop_layout(NSArray<NSScreen *> *screens, snip_rect_t *pixels);
bool macos_capture_begin(void *ctx, snip_display_list_t *out_displays);
void macos_picker_copied(void);
bool macos_picker_sample(void *ctx, int32_t display, snip_rect_t rect, uint32_t *pixels);
bool macos_capture_map_cpu(void *ctx, int32_t display_index, snip_display_t *display);
void macos_capture_end(void *ctx);
void macos_snap_query_async(void *ctx,
                            int32_t display_index,
                            snip_point_t point,
                            snip_snap_callback_t callback,
                            void *user_data);

/* Retained CALayer compositor & overlay windows (macos_compositor.m). */
bool macos_overlay_open(macos_context_t *mac);
void macos_overlay_close(macos_context_t *mac);
bool macos_dialog_active(void);
NSModalResponse macos_run_dialog(id dialog);
void macos_ocr_set_dialog(BOOL presenting);
bool macos_confirm_exit(void *ctx, snip_exit_source_t source, bool editing);
bool macos_hdr_output(void *ctx, const uint8_t *png, size_t length, int32_t mode,
                      const uint32_t *bgra, int32_t width, int32_t height);
bool macos_choose_color(void *ctx, uint32_t *rgb);
void macos_list_fonts(void (*add)(void *, const char *), void *user);
snip_layer_handle_t macos_layer_get(void *ctx, int32_t display_index, snip_layer_kind_t kind);
void macos_layer_bind_texture(void *ctx, snip_layer_handle_t layer, void *tex, int32_t w, int32_t h);
void macos_layer_set_solid(void *ctx, snip_layer_handle_t layer, uint32_t premul_bgra);
void macos_layer_upload_dirty(void *ctx,
                              snip_layer_handle_t layer,
                              snip_rect_t dirty_rect,
                              const uint32_t *pixels_bgra,
                              int32_t full_width,
                              int32_t full_height,
                              int32_t stride_pixels);
void macos_layer_set_box(void *ctx,
                         snip_layer_handle_t layer,
                         snip_rect_t frame,
                         uint8_t opacity,
                         bool visible);
void macos_layer_commit(void *ctx);

/* Native CoreText measurement and rasterization (macos_text.m). */
snip_size_t macos_text_measure(void *ctx, const snip_font_t *font, const char *text_utf8, size_t len);
void macos_text_rasterize(void *ctx,
                          const snip_font_t *font,
                          const char *text_utf8,
                          size_t len,
                          uint8_t *alpha_buf,
                          int32_t width,
                          int32_t height,
                          int32_t stride_bytes);

/* Optional OCR-2 module and local worker (macos_ocr.m). */
int macos_ocr_refresh(void);
bool macos_ocr_active(void);
void macos_ocr_change(BOOL install);
bool macos_ocr_request(const uint32_t *px, int w, int h, int stride, void (^complete)(NSData *));

/* Clipboard, ImageIO codec, Pin panels, OCR results, and AppKit prefs (macos_io.m). */
bool macos_clipboard_write_image(void *ctx, const uint32_t *px, int32_t w, int32_t h, int32_t stride);
bool macos_clipboard_write_text(void *ctx, const char *text_utf8, size_t len);
bool macos_image_save_file(void *ctx,
                           const char *path_utf8,
                           snip_image_format_t format,
                           const uint32_t *px,
                           int32_t w,
                           int32_t h,
                           int32_t stride);
bool macos_image_save_dialog(void *ctx,
                             const char *default_name_utf8,
                             const uint32_t *px,
                             int32_t w,
                             int32_t h,
                             int32_t stride);
bool macos_pin_create(void *ctx,
                      int32_t display_index,
                      snip_rect_t frame,
                      const uint32_t *px,
                      int32_t w,
                      int32_t h,
                      int32_t stride);
bool macos_pin_image(macos_context_t *mac, int display, snip_rect_t frame, const uint32_t *px,
                     int w, int h, int stride, bool fit);
void macos_pin_toggle_all(void *ctx);
void macos_pin_close_all(macos_context_t *mac);
void macos_notice(NSString *message);
static inline void macos_saved(const char *title, NSString *path) {
    macos_notice([NSString stringWithFormat:@"%@   %@", macos_label(title), path]);
}
void macos_pause_notices(BOOL pause);
bool macos_ocr_recognize_async(void *ctx,
                               const uint32_t *px,
                               int32_t w,
                               int32_t h,
                               int32_t stride,
                               snip_ocr_callback_t callback,
                               void *user_data);
void macos_settings_show(void *ctx);
size_t macos_config_path(void *ctx, char *out_path, size_t out_cap);
BOOL macos_use_config_directory(NSString *dir);
void macos_ocr_panel(void *ctx, int32_t display, snip_rect_t region, const char *text, size_t len);
void macos_ocr_show_result(void *ctx, const char *text_utf8, size_t text_len);
bool macos_long_capture_start(void *ctx, int32_t display_index, snip_rect_t region);
bool macos_long_active(void);
void macos_reserve_long_save(snip_hotkey_t key, uint32_t token);
void macos_refresh_long_keys(void);
void macos_long_hotkey(uint32_t token);
void macos_long_cancel(void);
void macos_media_display_changed(void);
bool macos_media_screen_changed(NSScreen *source, NSRect frame, CGFloat scale);
void macos_record_display_changed(void);
void macos_record_start(void *ctx, int32_t display_index, snip_rect_t region, bool as_gif);

/* The floating controls can move independently of their capture region. */
@interface SnipFloatingBar : NSView
@property (nonatomic, readonly) BOOL placed;
- (NSCursor *)barCursorAt:(NSPoint)point;
- (BOOL)beginBarDrag:(NSEvent *)event background:(BOOL)background;
- (BOOL)endBarDrag:(NSEvent *)event;
@end

/* Retained images copy or take ownership. Synchronous encoders borrow pixels. */
CGImageRef macos_create_cgimage_from_bgra(const uint32_t *px, int32_t w, int32_t h, int32_t stride);
CGImageRef macos_take_bgra(uint32_t *pixels, int32_t w, int32_t h);
CGImageRef macos_borrow_bgra(const uint32_t *pixels, int32_t w, int32_t h);
bool macos_copy_cgimage(CGImageRef img, NSPasteboard *pb);
bool macos_save_cgimage(CGImageRef img, NSURL *url, snip_image_format_t format);
bool macos_save_bgra(const uint32_t *px, int32_t w, int32_t h, int32_t stride, NSURL *url, snip_image_format_t format);
bool macos_encode_fd(int fd, const uint32_t *px, int w, int h, snip_image_format_t format,
                     const uint8_t *png, size_t length);

#endif /* SNIP_MACOS_PLATFORM_H */
