/*
 * snip_types.h
 *
 * Shared plain-old-data types used across the Zig core and platform backends.
 */

#ifndef SNIP_TYPES_H
#define SNIP_TYPES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SNIP_MAX_DISPLAYS 16
#define SNIP_MAX_SNAP_RECTS 64
#define SNIP_PALETTE_SIZE 8

/* Integer 2D point in physical display pixels. */
typedef struct {
    int32_t x;
    int32_t y;
} snip_point_t;

/* Integer 2D extent in physical display pixels. */
typedef struct {
    int32_t width;
    int32_t height;
} snip_size_t;

/* Half-open integer rectangle [left, right) x [top, bottom) in physical pixels. */
typedef struct {
    int32_t left;
    int32_t top;
    int32_t right;
    int32_t bottom;
} snip_rect_t;

/* One captured display tile with physical bounds, DPI scale, and optional pixels. */
typedef struct {
    int32_t display_id;
    snip_rect_t bounds;
    float scale_factor;
    int32_t pixel_width;
    int32_t pixel_height;
    int32_t stride_pixels;
    const uint32_t *pixels_bgra;
    void *native_texture;
    bool is_hdr;
    /* Optional top-down linear scRGB, RGBA binary16, 1.0 = 80 nits. */
    const uint16_t *hdr_rgba16f;
    int32_t hdr_stride_pixels;
} snip_display_t;

/* Snapshot of all active displays for a capture session. */
typedef struct {
    int32_t count;
    snip_display_t displays[SNIP_MAX_DISPLAYS];
    /* Optional desktop coordinates for the first selection, before activation. */
    snip_point_t cursor;
    bool has_cursor;
    /* Original pixels when the pin preview is scaled, valid until capture_end. */
    const uint32_t *pin_pixels;
    snip_size_t pin_size;
} snip_display_list_t;

/* Global hotkey actions dispatched from platform to core. */
typedef enum {
    SNIP_ACTION_CAPTURE = 0,
    SNIP_ACTION_QUICK_CAPTURE = 1,
    SNIP_ACTION_PIN_CLIPBOARD = 2,
    SNIP_ACTION_TOGGLE_PINS = 3,
    SNIP_ACTION_COLOR_PICK = 4,
    SNIP_ACTION_LONG_CAPTURE = 5,
    SNIP_ACTION_OCR_SHOW = 6,
    SNIP_ACTION_OCR_COPY = 7,
    SNIP_ACTION_OPEN_SETTINGS = 8,
    SNIP_ACTION_QUIT = 9
} snip_action_t;

/* Semantic roles of retained compositor layers for zero-upload movement. */
typedef enum {
    SNIP_LAYER_BACKGROUND = 0,
    SNIP_LAYER_DIM_TOP = 1,
    SNIP_LAYER_DIM_BOTTOM = 2,
    SNIP_LAYER_DIM_LEFT = 3,
    SNIP_LAYER_DIM_RIGHT = 4,
    SNIP_LAYER_CANVAS = 5,
    SNIP_LAYER_FRAME_TOP = 6,
    SNIP_LAYER_FRAME_BOTTOM = 7,
    SNIP_LAYER_FRAME_LEFT = 8,
    SNIP_LAYER_FRAME_RIGHT = 9,
    SNIP_LAYER_HANDLES = 10,
    SNIP_LAYER_HANDLE_TOP = 11,
    SNIP_LAYER_HANDLE_TR = 12,
    SNIP_LAYER_HANDLE_LEFT = 13,
    SNIP_LAYER_HANDLE_RIGHT = 14,
    SNIP_LAYER_HANDLE_BL = 15,
    SNIP_LAYER_HANDLE_BOTTOM = 16,
    SNIP_LAYER_HANDLE_BR = 17,
    SNIP_LAYER_TOOLBAR = 18,
    SNIP_LAYER_PROPBAR = 19,
    SNIP_LAYER_MAGNIFIER = 20,
    SNIP_LAYER_SIZE_BADGE = 21,
    SNIP_LAYER_TOOLTIP = 22,
    SNIP_LAYER_DIRECTION = 23,
    SNIP_LAYER_POPUP = 24,
    SNIP_LAYER_COUNT = 25
} snip_layer_kind_t;

/* Opaque handle representing a platform compositor visual layer. */
typedef uint64_t snip_layer_handle_t;

/* Pointer event types sent from platform overlay windows to core. */
typedef enum {
    SNIP_POINTER_MOVE = 0,
    SNIP_POINTER_DOWN = 1,
    SNIP_POINTER_UP = 2,
    SNIP_POINTER_DOUBLE_CLICK = 3,
    SNIP_POINTER_WHEEL = 4
} snip_pointer_kind_t;

/* Mouse button identifiers. */
typedef enum {
    SNIP_BUTTON_NONE = 0,
    SNIP_BUTTON_LEFT = 1,
    SNIP_BUTTON_RIGHT = 2,
    SNIP_BUTTON_MIDDLE = 3
} snip_button_t;

/* Keyboard modifier bitmask. */
typedef enum {
    SNIP_MOD_NONE = 0,
    SNIP_MOD_SHIFT = 1 << 0,
    SNIP_MOD_CTRL = 1 << 1,
    SNIP_MOD_ALT = 1 << 2,
    SNIP_MOD_SUPER = 1 << 3
} snip_modifier_t;

/* Normalized pointer event in display-local physical pixel coordinates. */
typedef struct {
    int32_t display_index;
    snip_pointer_kind_t kind;
    snip_button_t button;
    int32_t x;
    int32_t y;
    float wheel_delta_y;
    uint32_t modifiers;
} snip_pointer_event_t;

/* Normalized key codes independent of OS virtual key tables. */
typedef enum {
    SNIP_KEY_UNKNOWN = 0,
    SNIP_KEY_ESCAPE = 1,
    SNIP_KEY_ENTER = 2,
    SNIP_KEY_BACKSPACE = 3,
    SNIP_KEY_DELETE = 4,
    SNIP_KEY_TAB = 5,
    SNIP_KEY_LEFT = 6,
    SNIP_KEY_RIGHT = 7,
    SNIP_KEY_UP = 8,
    SNIP_KEY_DOWN = 9,
    SNIP_KEY_A = 10,
    SNIP_KEY_C = 11,
    SNIP_KEY_L = 12,
    SNIP_KEY_O = 13,
    SNIP_KEY_S = 14,
    SNIP_KEY_T = 15,
    SNIP_KEY_W = 16,
    SNIP_KEY_Y = 17,
    SNIP_KEY_Z = 18,
    SNIP_KEY_D = 19,
    SNIP_KEY_1 = 20,
    SNIP_KEY_2 = 21,
    SNIP_KEY_3 = 22,
    SNIP_KEY_4 = 23,
    SNIP_KEY_5 = 24,
    SNIP_KEY_6 = 25,
    SNIP_KEY_7 = 26,
    SNIP_KEY_8 = 27,
    SNIP_KEY_9 = 28,
    SNIP_KEY_R = 29,
    SNIP_KEY_G = 30
} snip_key_code_t;

/* Normalized keyboard event sent to core. */
typedef struct {
    int32_t display_index;
    snip_key_code_t key;
    uint32_t modifiers;
    bool is_down;
    uint32_t virtual_key;
} snip_key_event_t;

/* Supported image file encoding formats. */
typedef enum {
    SNIP_FORMAT_PNG = 0,
    SNIP_FORMAT_JPEG = 1,
    SNIP_FORMAT_BMP = 2
} snip_image_format_t;

/* Font descriptor for OS-native text measurement and rasterization. */
typedef struct {
    float pixel_size;
    bool bold;
    bool monospace;
    bool italic;
    const char *family; /* Optional UTF-8 family for annotations. */
} snip_font_t;

/* Platform visibility bitmask for declarative preference items. */
typedef enum {
    SNIP_PLAT_WINDOWS = 1 << 0,
    SNIP_PLAT_MACOS = 1 << 1,
    SNIP_PLAT_LINUX = 1 << 2,
    SNIP_PLAT_ALL = (1 << 0) | (1 << 1) | (1 << 2)
} snip_platform_mask_t;

/* Control types supported by the declarative preferences schema. */
typedef enum {
    SNIP_PREF_SECTION = 0,
    SNIP_PREF_TOGGLE = 1,
    SNIP_PREF_CHOICE = 2,
    SNIP_PREF_HOTKEY = 3,
    SNIP_PREF_ACTION = 4,
    SNIP_PREF_PATH = 5
} snip_pref_kind_t;

/* One declarative row inside a preferences page. */
typedef struct {
    uint32_t item_id;
    uint32_t page_index;
    snip_pref_kind_t kind;
    uint32_t platform_mask;
    const char *label_utf8;
    const char *hint_utf8;
    int32_t int_value;
    bool bool_value;
    const char *text_value;
} snip_pref_item_t;

/* Declarative preferences schema shared across all OS settings windows. */
typedef struct {
    uint32_t page_count;
    const char *const *page_titles_utf8;
    uint32_t item_count;
    const snip_pref_item_t *items;
} snip_pref_schema_t;

#ifdef __cplusplus
}
#endif

#endif /* SNIP_TYPES_H */
