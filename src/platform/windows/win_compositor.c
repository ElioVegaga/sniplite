/*
 * win_compositor.c
 *
 * Per-monitor borderless Win32 overlays and retained-layer backbuffer composition.
 */

#include "win_platform.h"
#include <assert.h>
#include <commdlg.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <windowsx.h>

static const wchar_t *OVERLAY_CLASS = L"sniplite_next.overlay";
static bool dialog_open;

/* Encode (display_index, layer_kind) into an opaque handle. */
static inline snip_layer_handle_t encode_handle(int32_t display_index, snip_layer_kind_t kind) {
    return ((uint64_t)(display_index + 1) << 16) | (uint64_t)kind;
}

/* Read active Windows keyboard modifier bitmask. */
static uint32_t query_win_modifiers(void) {
    uint32_t m = SNIP_MOD_NONE;
    if (GetKeyState(VK_SHIFT) & 0x8000) m |= SNIP_MOD_SHIFT;
    if (GetKeyState(VK_CONTROL) & 0x8000) m |= SNIP_MOD_CTRL;
    if (GetKeyState(VK_MENU) & 0x8000) m |= SNIP_MOD_ALT;
    return m;
}

/* Translate Win32 VK_* code into normalized snip_key_code_t. */
static snip_key_code_t translate_vk(WPARAM vk) {
    switch (vk) {
        case VK_ESCAPE: return SNIP_KEY_ESCAPE;
        case VK_RETURN: return SNIP_KEY_ENTER;
        case VK_BACK: return SNIP_KEY_BACKSPACE;
        case VK_DELETE: return SNIP_KEY_DELETE;
        case VK_TAB: return SNIP_KEY_TAB;
        case VK_LEFT: return SNIP_KEY_LEFT;
        case VK_RIGHT: return SNIP_KEY_RIGHT;
        case VK_UP: return SNIP_KEY_UP;
        case VK_DOWN: return SNIP_KEY_DOWN;
        case 'A': return SNIP_KEY_A;
        case 'C': return SNIP_KEY_C;
        case 'D': return SNIP_KEY_D;
        case 'G': return SNIP_KEY_G;
        case 'L': return SNIP_KEY_L;
        case 'O': return SNIP_KEY_O;
        case 'R': return SNIP_KEY_R;
        case 'S': return SNIP_KEY_S;
        case 'T': return SNIP_KEY_T;
        case 'W': return SNIP_KEY_W;
        case 'Y': return SNIP_KEY_Y;
        case 'Z': return SNIP_KEY_Z;
        case '1': return SNIP_KEY_1;
        case '2': return SNIP_KEY_2;
        case '3': return SNIP_KEY_3;
        case '4': return SNIP_KEY_4;
        case '5': return SNIP_KEY_5;
        case '6': return SNIP_KEY_6;
        case '7': return SNIP_KEY_7;
        case '8': return SNIP_KEY_8;
        case '9': return SNIP_KEY_9;
        default: return SNIP_KEY_UNKNOWN;
    }
}

/* Exact rounded 8-bit product; the shared Zig rasterizer uses the same rule. */
static inline uint32_t scale_byte(uint32_t v, uint32_t alpha) {
    uint32_t t = v * alpha + 128u;
    return (t + (t >> 8)) >> 8;
}

/* Premultiplied Porter-Duff Source-Over on a captured desktop or transparent editor. */
static inline uint32_t blend_pixel(uint32_t dst, uint32_t src, uint32_t opacity) {
    uint32_t a = src >> 24;
    if (!a) return dst;
    if (opacity == 255 && a == 255) return src;

    uint32_t b = src & 255u;
    uint32_t g = (src >> 8) & 255u;
    uint32_t r = (src >> 16) & 255u;
    if (opacity != 255) {
        a = scale_byte(a, opacity);
        b = scale_byte(b, opacity);
        g = scale_byte(g, opacity);
        r = scale_byte(r, opacity);
    }
    uint32_t inv = 255u - a;
    b += scale_byte(dst & 255u, inv);
    g += scale_byte((dst >> 8) & 255u, inv);
    r += scale_byte((dst >> 16) & 255u, inv);
    a += scale_byte(dst >> 24, inv);
    return (a << 24) | (min(r, 255u) << 16) | (min(g, 255u) << 8) | min(b, 255u);
}

static inline snip_rect_t intersect_rect(snip_rect_t a, snip_rect_t b) {
    return (snip_rect_t){ max(a.left, b.left), max(a.top, b.top),
                          min(a.right, b.right), min(a.bottom, b.bottom) };
}

static inline snip_rect_t union_rect(snip_rect_t a, snip_rect_t b) {
    return (snip_rect_t){ min(a.left, b.left), min(a.top, b.top),
                          max(a.right, b.right), max(a.bottom, b.bottom) };
}

static inline bool empty_rect(snip_rect_t r) {
    return r.left >= r.right || r.top >= r.bottom;
}

static inline int64_t rect_area(snip_rect_t r) {
    return (int64_t)(r.right - r.left) * (r.bottom - r.top);
}

/* A moving solid rectangle can expose at most four non-overlapping strips. */
typedef struct {
    snip_rect_t bounds;
    snip_rect_t rects[SNIP_LAYER_COUNT * 4 + 2];
    int32_t count;
} damage_t;

/* Merge neighboring strips only when the extra pixels cost less than a tiny blit. */
static void add_damage(damage_t *damage, snip_rect_t rect) {
    rect = intersect_rect(rect, damage->bounds);
    if (empty_rect(rect)) return;
    for (int32_t i = 0; i < damage->count;) {
        snip_rect_t prev = damage->rects[i];
        snip_rect_t merged = union_rect(prev, rect);
        if (rect_area(merged) <= rect_area(prev) + rect_area(rect) + 512) {
            rect = merged;
            damage->rects[i] = damage->rects[--damage->count];
        } else {
            i++;
        }
    }
    assert(damage->count < (int32_t)ARRAYSIZE(damage->rects));
    damage->rects[damage->count++] = rect;
}

/* Exclude the unchanged interior when the dim mask or a frame edge moves. */
static void add_strips(damage_t *damage, snip_rect_t outer, snip_rect_t inner) {
    add_damage(damage, (snip_rect_t){ outer.left, outer.top, outer.right, inner.top });
    add_damage(damage, (snip_rect_t){ outer.left, inner.bottom, outer.right, outer.bottom });
    add_damage(damage, (snip_rect_t){ outer.left, inner.top, inner.left, inner.bottom });
    add_damage(damage, (snip_rect_t){ inner.right, inner.top, outer.right, inner.bottom });
}

/* Collect changed pixels from old and new retained layer bounds. */
static void collect_damage(damage_t *damage, win_layer_t *layer) {
    snip_rect_t old = layer->prev_frame;
    snip_rect_t now = layer->frame;
    if (layer->prev_visible && layer->visible && !layer->dirty) {
        if (memcmp(&old, &now, sizeof(now)) == 0) {
            snip_rect_t r = layer->dirty_rect;
            if (!empty_rect(r)) {
                r.left += now.left;
                r.right += now.left;
                r.top += now.top;
                r.bottom += now.top;
                add_damage(damage, intersect_rect(now, r));
            }
            return;
        }
        snip_rect_t same = intersect_rect(old, now);
        if (layer->is_solid && !empty_rect(same)) {
            add_strips(damage, old, same);
            add_strips(damage, now, same);
            return;
        }
    }
    if (layer->prev_visible) add_damage(damage, old);
    if (layer->visible) add_damage(damage, now);
}

/* Restore captured pixels, then composite visible layers in z-order inside one strip. */
static void composite_rect(win_display_slot_t *slot, snip_rect_t dirty, uint32_t *output, size_t pitch) {
    size_t stride = (size_t)slot->screen_stride;
    size_t width = (size_t)(dirty.right - dirty.left);
    /* The four disjoint dim masks surround the selection. Any one can cover
     * the entire strip, so read and darken it in one pass in that case. */
    int first = SNIP_LAYER_DIM_TOP;
    for (int k = first; !slot->rotated && k <= SNIP_LAYER_DIM_RIGHT; k++) {
        const win_layer_t *mask = &slot->layers[k];
        if (mask->visible && mask->opacity == 255 && mask->is_solid && mask->solid_bgra == 0x70000000u &&
            mask->frame.left <= dirty.left && mask->frame.top <= dirty.top &&
            mask->frame.right >= dirty.right && mask->frame.bottom >= dirty.bottom) {
            first = SNIP_LAYER_CANVAS;
            break;
        }
    }
    size_t rows = (size_t)(dirty.bottom - dirty.top);
    const uint32_t *base = slot->screen_pixels + (size_t)dirty.top * stride + dirty.left;
    size_t span = width == stride ? width * rows : width;
    if (width == stride) rows = 1;
    for (size_t i = 0; i < rows; i++) {
        uint32_t *dst = output + i * pitch;
        if (first == SNIP_LAYER_CANVAS) snip_core_dim_row(dst, base + i * stride, span);
        else memcpy(dst, base + i * stride, span * sizeof(uint32_t));
    }

    for (int32_t k = first; k < SNIP_LAYER_COUNT; k++) {
        if (slot->rotated) {
            if (k < SNIP_LAYER_CANVAS) continue;
            if (k == SNIP_LAYER_FRAME_TOP) {
                snip_core_rotation_band(slot->corners, dirty, slot->back_pixels, slot->screen_pixels,
                                        stride, slot->scale_factor, slot->layers[k].solid_bgra & 0xffffff);
            }
        }
        const win_layer_t *layer = &slot->layers[k];
        if (!layer->visible || layer->opacity == 0) continue;
        snip_rect_t r = intersect_rect(dirty, layer->frame);
        if (!layer->is_solid) {
            if (layer->pixels == NULL) continue;
            r.right = min(r.right, layer->frame.left + layer->width);
            r.bottom = min(r.bottom, layer->frame.top + layer->height);
        }
        if (empty_rect(r)) continue;

        size_t n = (size_t)(r.right - r.left);
        for (int32_t y = r.top; y < r.bottom; y++) {
            uint32_t *dst = output + (size_t)(y - dirty.top) * pitch + (size_t)(r.left - dirty.left);
            if (layer->is_solid) {
                uint32_t color = layer->solid_bgra;
                if (color == 0x70000000u && layer->opacity == 255) {
                    snip_core_dim_row(dst, dst, n);
                } else if ((color >> 24) == 255 && layer->opacity == 255) {
                    for (size_t x = 0; x < n; x++) dst[x] = color;
                } else {
                    for (size_t x = 0; x < n; x++) dst[x] = blend_pixel(dst[x], color, layer->opacity);
                }
            } else {
                const uint32_t *src = layer->pixels + (size_t)(y - layer->frame.top) * (size_t)layer->width +
                                      (size_t)(r.left - layer->frame.left);
                for (size_t x = 0; x < n; x++) dst[x] = blend_pixel(dst[x], src[x], layer->opacity);
            }
        }
    }
}

/* Pack narrow updates into a single blit; large areas reuse the same 64-row scratch. */
static bool present_rect(win_display_slot_t *slot, HDC dc, snip_rect_t rect) {
    if (empty_rect(rect)) return true;
    int32_t width = rect.right - rect.left;
    int32_t rows = max(slot->pixel_width, slot->pixel_height) * BAND_HEIGHT / width;
    BITMAPINFO bmi = { 0 };
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    while (rect.top < rect.bottom) {
        snip_rect_t band = rect;
        band.bottom = min(rect.top + rows, rect.bottom);
        int32_t height = band.bottom - band.top;
        bmi.bmiHeader.biHeight = -height;
        composite_rect(slot, band, slot->back_pixels, width);
        if (!SetDIBitsToDevice(dc, rect.left, rect.top, width, height, 0, 0, 0, height,
                               slot->back_pixels, &bmi, DIB_RGB_COLORS)) return false;
        rect.top = band.bottom;
    }
    return true;
}

static snip_rect_t corner_bounds(const snip_point_t corners[4], int pad) {
    snip_rect_t box = { corners[0].x, corners[0].y, corners[0].x, corners[0].y };
    for (int i = 1; i < 4; i++) {
        box.left = min(box.left, corners[i].x);
        box.top = min(box.top, corners[i].y);
        box.right = max(box.right, corners[i].x);
        box.bottom = max(box.bottom, corners[i].y);
    }
    return (snip_rect_t){box.left-pad, box.top-pad, box.right+pad, box.bottom+pad};
}

/* Commit only changed strips. A single bounding box covers almost all of a 4K drag. */
static void present_display(win_display_slot_t *slot) {
    if (!slot->overlay_hwnd || !slot->back_pixels) return;
    damage_t damage;
    damage.count = 0;
    damage.bounds = (snip_rect_t){ 0, 0, slot->pixel_width, slot->pixel_height };
    snip_point_t points[4];
    bool rotated = snip_core_rotation(slot->display_index, points);
    if (rotated != slot->rotated || (rotated && memcmp(slot->corners, points, sizeof(points)))) {
        int pad = 2 + (int)(slot->scale_factor * 2);
        if (slot->rotated) add_damage(&damage, corner_bounds(slot->corners, pad));
        if (rotated) {
            memcpy(slot->corners, points, sizeof(points));
            add_damage(&damage, corner_bounds(points, pad));
        }
        slot->rotated = rotated;
    }
    for (int32_t k = SNIP_LAYER_BACKGROUND; k < SNIP_LAYER_COUNT; k++) {
        win_layer_t *layer = &slot->layers[k];
        collect_damage(&damage, layer);
        layer->prev_visible = layer->visible;
        layer->prev_frame = layer->frame;
        layer->dirty = false;
        layer->dirty_rect = (snip_rect_t){ 0 };
    }
    if (!damage.count) return;
    if (slot->editor_dib) {
        /* Keep a premultiplied surface for per-pixel hit testing. A hover
         * only updates the dirty toolbar, even on a 4K display. */
        snip_rect_t box = damage.rects[0];
        for (int i = 0; i < damage.count; ++i) {
            snip_rect_t r = damage.rects[i];
            box = union_rect(box, r);
            composite_rect(slot, r, slot->back_pixels + (size_t)r.top * slot->pixel_width + r.left, slot->pixel_width);
        }
        HDC dc = CreateCompatibleDC(NULL);
        POINT origin = {0};
        SIZE size = {slot->pixel_width, slot->pixel_height};
        RECT dirty = {box.left, box.top, box.right, box.bottom};
        BLENDFUNCTION blend = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        UPDATELAYEREDWINDOWINFO info = {sizeof(info), NULL, NULL, &size, dc, &origin, 0, &blend, ULW_ALPHA, &dirty};
        if (!dc || !SelectObject(dc, slot->editor_dib) || !UpdateLayeredWindowIndirect(slot->overlay_hwnd, &info))
            PostMessageW(slot->overlay_hwnd, WM_CLOSE, 0, 0);
        if (dc) DeleteDC(dc);
        return;
    }
    if (!IsWindowVisible(slot->overlay_hwnd)) return;
    HDC dc = GetDC(slot->overlay_hwnd);
    if (dc != NULL) {
        for (int32_t i = 0; i < damage.count; i++) {
            if (!present_rect(slot, dc, damage.rects[i])) {
                InvalidateRect(slot->overlay_hwnd, NULL, FALSE);
                break;
            }
        }
        ReleaseDC(slot->overlay_hwnd, dc);
    } else {
        InvalidateRect(slot->overlay_hwnd, NULL, FALSE);
    }
}

/* Parent native dialogs to the current overlay, including on secondary displays. */
static HWND dialog_owner(win_context_t *win) {
    HWND active = GetActiveWindow();
    for (int32_t i = 0; i < win->display_count; i++) {
        if (win->slots[i].overlay_hwnd == active) return active;
    }
    return win->display_count > 0 ? win->slots[0].overlay_hwnd : win->prefs_hwnd;
}

/* Keep the capture alive until the user explicitly confirms leaving it. */
bool win_confirm_exit(void *ctx) {
    if (dialog_open) return false;
    win_label_t text;
    const wchar_t *msg = win_label(text, "Leave this capture?");
    dialog_open = true;
    int result = MessageBoxW(dialog_owner(ctx), msg, L"sniplite",
                             MB_OKCANCEL | MB_ICONQUESTION | MB_TOPMOST | MB_SETFOREGROUND);
    dialog_open = false;
    return result == IDOK;
}

/* The core stores 0xRRGGBB; CHOOSECOLOR uses a Windows COLORREF (0xBBGGRR). */
bool win_choose_color(void *ctx, uint32_t *rgb) {
    static COLORREF custom[16];
    if (!rgb || dialog_open) return false;
    CHOOSECOLORW cc = { 0 };
    cc.lStructSize = sizeof(cc);
    cc.hwndOwner = dialog_owner(ctx);
    cc.rgbResult = RGB(*rgb >> 16, *rgb >> 8, *rgb);
    cc.lpCustColors = custom;
    cc.Flags = CC_RGBINIT | CC_FULLOPEN;
    dialog_open = true;
    BOOL chosen = ChooseColorW(&cc);
    dialog_open = false;
    if (chosen) *rgb = RGB(GetBValue(cc.rgbResult), GetGValue(cc.rgbResult), GetRValue(cc.rgbResult));
    return chosen != FALSE;
}

/* Cache one native image per tool. Only a DPI or stroke change rebuilds it. */
static HCURSOR tool_cursor(HWND hwnd, snip_cursor_t kind, int width) {
    static struct { HCURSOR handle; int side; } cache[3];
    int i = kind == SNIP_CURSOR_ROTATE ? 0 : kind == SNIP_CURSOR_MARKER ? 1 : 2;
    int side;
    if (kind == SNIP_CURSOR_MARKER) {
        side = max(1, min(width, 508)) + 4;
    } else {
        UINT dpi = GetDpiForWindow(hwnd);
        side = kind == SNIP_CURSOR_ROTATE ? MulDiv(24, dpi, 96) : GetSystemMetricsForDpi(SM_CXCURSOR, dpi);
        side = max(16, min(side, 128));
    }
    if (cache[i].side == side) return cache[i].handle;
    HCURSOR next = NULL;
    if (kind == SNIP_CURSOR_PICKER) {
        next = LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(301), IMAGE_CURSOR, side, side, 0);
    } else {
        BITMAPINFO bmi = {0};
        bmi.bmiHeader = (BITMAPINFOHEADER){sizeof(BITMAPINFOHEADER), side, -side, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
        uint32_t *pixels = NULL;
        ICONINFO info = {0};
        info.xHotspot = info.yHotspot = (DWORD)(side / 2);
        info.hbmColor = CreateDIBSection(NULL, &bmi, DIB_RGB_COLORS, (void **)&pixels, NULL, 0);
        info.hbmMask = CreateBitmap(side, side, 1, 1, NULL);
        if (info.hbmColor && info.hbmMask) {
            snip_core_draw_cursor(kind, pixels, side);
            next = CreateIconIndirect(&info);
        }
        if (info.hbmMask) DeleteObject(info.hbmMask);
        if (info.hbmColor) DeleteObject(info.hbmColor);
    }
    if (next) {
        HCURSOR old = cache[i].handle;
        if (old) {
            if (GetCursor() == old) SetCursor(next);
            DestroyCursor(old);
        }
        cache[i].handle = next;
        cache[i].side = side;
    }
    return cache[i].side == side ? cache[i].handle : LoadCursorW(NULL, IDC_CROSS);
}

static void overlay_cursor(HWND hwnd, int32_t display, POINT pt) {
    int32_t width = 0;
    snip_cursor_t kind = snip_core_overlay_cursor(display, pt.x, pt.y, &width);
    LPCWSTR id;
    switch (kind) {
        case SNIP_CURSOR_CROSS: id = IDC_CROSS; break;
        case SNIP_CURSOR_MOVE: id = IDC_SIZEALL; break;
        case SNIP_CURSOR_TEXT: id = IDC_IBEAM; break;
        case SNIP_CURSOR_RESIZE_WE: id = IDC_SIZEWE; break;
        case SNIP_CURSOR_RESIZE_NS: id = IDC_SIZENS; break;
        case SNIP_CURSOR_RESIZE_NWSE: id = IDC_SIZENWSE; break;
        case SNIP_CURSOR_RESIZE_NESW: id = IDC_SIZENESW; break;
        case SNIP_CURSOR_ROTATE:
        case SNIP_CURSOR_MARKER:
        case SNIP_CURSOR_PICKER:
            SetCursor(tool_cursor(hwnd, kind, width));
            return;
        default: id = IDC_ARROW; break;
    }
    SetCursor(LoadCursorW(NULL, id));
}

/* Capture suppresses WM_SETCURSOR. A key or wheel can also change the tool
 * while the mouse is still. Leave dialogs and dismissed overlays alone. */
static void refresh_cursor(HWND hwnd, int32_t display) {
    POINT pt;
    if (dialog_open || !IsWindowVisible(hwnd) || !GetCursorPos(&pt)) return;
    if (GetCapture() != hwnd && WindowFromPoint(pt) != hwnd) return;
    if (ScreenToClient(hwnd, &pt)) overlay_cursor(hwnd, display, pt);
}

/* A single readout follows the pointer across displays. The nearly transparent
 * input surface and the readout itself must both be absent from the next tile. */
static bool exclude_picker(HWND hwnd, BYTE opacity) {
    DWORD affinity = 0;
    return SetLayeredWindowAttributes(hwnd, 0, opacity, LWA_ALPHA) &&
           SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE) &&
           GetWindowDisplayAffinity(hwnd, &affinity) && affinity == WDA_EXCLUDEFROMCAPTURE;
}

static LRESULT CALLBACK picker_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        win_layer_t *layer = (win_layer_t *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
        if (layer && layer->pixels) {
            int w = layer->width, h = layer->height;
            BITMAPINFO bmi = {0};
            bmi.bmiHeader = (BITMAPINFOHEADER){sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
            SetDIBitsToDevice(dc, 0, 0, w, h, 0, 0, 0, h, layer->pixels, &bmi, DIB_RGB_COLORS);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void show_picker(win_context_t *win) {
    HWND popup = win->picker_popup;
    for (int i = 0; i < win->display_count; ++i) {
        win_display_slot_t *slot = &win->slots[i];
        win_layer_t *layer = &slot->layers[SNIP_LAYER_MAGNIFIER];
        if (!layer->visible || !layer->pixels) continue;
        SetWindowLongPtrW(popup, GWLP_USERDATA, (LONG_PTR)layer);
        SetWindowPos(popup, HWND_TOPMOST, slot->monitor_rect.left + layer->frame.left,
                     slot->monitor_rect.top + layer->frame.top, layer->width, layer->height,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
        RedrawWindow(popup, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW);
        return;
    }
}

/* Release clipboard ownership before an IME commit can repaint the overlay. */
static void paste_annotation_text(HWND hwnd) {
    if (!OpenClipboard(hwnd)) return;
    HANDLE data = GetClipboardData(CF_UNICODETEXT);
    const WCHAR *text = data ? GlobalLock(data) : NULL;
    char *utf8 = NULL;
    int len = 0;
    if (text) {
        size_t cap = GlobalSize(data) / sizeof(WCHAR), n = 0;
        while (n < cap && n < INT_MAX && text[n]) ++n;
        if (n && n < cap && n < INT_MAX) {
            int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, (int)n, NULL, 0, NULL, NULL);
            if (bytes && (utf8 = malloc((size_t)bytes)))
                len = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, (int)n, utf8, bytes, NULL, NULL);
        }
        GlobalUnlock(data);
    }
    CloseClipboard();
    if (len) snip_core_on_text_input(utf8, (size_t)len);
    free(utf8);
}

/* Dispatch overlay window input messages directly into the shared Zig core. */
static LRESULT CALLBACK overlay_wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    win_display_slot_t *slot = (win_display_slot_t *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (slot == NULL) return DefWindowProcW(hwnd, msg, wparam, lparam);
    int32_t disp_idx = slot->display_index;
    if (dialog_open && ((msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) ||
                        (msg >= WM_KEYFIRST && msg <= WM_KEYLAST) || msg == WM_CLOSE)) return 0;

    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            if (slot->editor_dib) return DefWindowProcW(hwnd, msg, wparam, lparam);
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            RECT r = ps.rcPaint;
            snip_rect_t full = { 0, 0, slot->pixel_width, slot->pixel_height };
            snip_rect_t update = { r.left, r.top, r.right, r.bottom };
            if (!slot->screen_pixels) FillRect(dc, &r, GetStockObject(BLACK_BRUSH));
            else present_rect(slot, dc, intersect_rect(full, update));
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_SETCURSOR: {
            if (dialog_open || (HWND)wparam != hwnd || LOWORD(lparam) != HTCLIENT) break;
            POINT pt;
            if (!GetCursorPos(&pt) || !ScreenToClient(hwnd, &pt)) break;
            overlay_cursor(hwnd, disp_idx, pt);
            return TRUE;
        }
        case WM_TIMER:
            if (wparam == 95) snip_core_tick((double)GetTickCount64());
            return 0;
        case WM_MOUSEMOVE: {
            snip_pointer_event_t ev = {
                disp_idx, SNIP_POINTER_MOVE, SNIP_BUTTON_NONE,
                GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam), 0.0f, query_win_modifiers()
            };
            snip_core_on_pointer(&ev);
            return 0;
        }
        case WM_LBUTTONDOWN: {
            SetCapture(hwnd);
            slot->dragging = true;
            snip_pointer_event_t ev = {
                disp_idx, SNIP_POINTER_DOWN, SNIP_BUTTON_LEFT,
                GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam), 0.0f, query_win_modifiers()
            };
            snip_core_on_pointer(&ev);
            refresh_cursor(hwnd, disp_idx);
            return 0;
        }
        case WM_CAPTURECHANGED:
        case WM_LBUTTONUP: {
            if (msg == WM_CAPTURECHANGED && !slot->dragging) return 0;
            slot->dragging = false;
            POINT pt = { GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
            if (msg == WM_CAPTURECHANGED) {
                if (dialog_open) return 0;
                GetCursorPos(&pt);
                ScreenToClient(hwnd, &pt);
            } else if (GetCapture() == hwnd) {
                ReleaseCapture();
            }
            snip_pointer_event_t ev = {
                disp_idx, SNIP_POINTER_UP, SNIP_BUTTON_LEFT,
                pt.x, pt.y, 0.0f, query_win_modifiers()
            };
            snip_core_on_pointer(&ev);
            refresh_cursor(hwnd, disp_idx);
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            snip_pointer_event_t ev = {
                disp_idx, SNIP_POINTER_DOUBLE_CLICK, SNIP_BUTTON_LEFT,
                GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam), 0.0f, query_win_modifiers()
            };
            snip_core_on_pointer(&ev);
            refresh_cursor(hwnd, disp_idx);
            return 0;
        }
        case WM_RBUTTONUP: {
            snip_pointer_event_t ev = {
                disp_idx, SNIP_POINTER_DOWN, SNIP_BUTTON_RIGHT,
                GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam), 0.0f, query_win_modifiers()
            };
            snip_core_on_pointer(&ev);
            refresh_cursor(hwnd, disp_idx);
            return 0;
        }
        case WM_MBUTTONUP: {
            snip_pointer_event_t ev = {
                disp_idx, SNIP_POINTER_DOWN, SNIP_BUTTON_MIDDLE,
                GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam), 0.0f, query_win_modifiers()
            };
            snip_core_on_pointer(&ev);
            refresh_cursor(hwnd, disp_idx);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            POINT pt = { GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
            ScreenToClient(hwnd, &pt);
            snip_pointer_event_t ev = {
                disp_idx, SNIP_POINTER_WHEEL, SNIP_BUTTON_NONE,
                pt.x, pt.y, (float)GET_WHEEL_DELTA_WPARAM(wparam) / 120.0f, query_win_modifiers()
            };
            snip_core_on_pointer(&ev);
            refresh_cursor(hwnd, disp_idx);
            return 0;
        }
        case WM_CLOSE:
            wparam = VK_ESCAPE;
            /* fall through */
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            if ((wparam == VK_SHIFT || wparam == VK_TAB) && (lparam & (1u << 30))) return 0;
            if (msg == WM_SYSKEYDOWN && wparam == VK_F4) wparam = VK_ESCAPE;
            snip_key_event_t ev = { disp_idx, translate_vk(wparam), query_win_modifiers(), true, (uint32_t)wparam };
            snip_rect_t caret;
            if (wparam == 'V' && (ev.modifiers & (SNIP_MOD_CTRL | SNIP_MOD_ALT)) == SNIP_MOD_CTRL &&
                snip_core_text_caret(disp_idx, &caret)) {
                paste_annotation_text(hwnd);
                return 0;
            }
            snip_core_on_key(&ev);
            refresh_cursor(hwnd, disp_idx);
            return 0;
        }
        case WM_CHAR: {
            wchar_t wc = (wchar_t)wparam;
            if (IS_HIGH_SURROGATE(wc)) {
                slot->high_surrogate = wc;
                return 0;
            }
            wchar_t pair[2] = { slot->high_surrogate, wc };
            slot->high_surrogate = 0;
            if (wc >= 32 && wc != 127) {
                char utf8[8];
                int units = pair[0] && IS_LOW_SURROGATE(wc) ? 2 : 1;
                int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, pair + 2 - units, units, utf8, sizeof(utf8), NULL, NULL);
                if (n > 0) {
                    snip_core_on_text_input(utf8, (size_t)n);
                }
            }
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

/* Register the borderless overlay window class once at startup. */
bool win_overlay_register_class(HINSTANCE instance) {
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = overlay_wnd_proc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(NULL, IDC_CROSS);
    wc.lpszClassName = OVERLAY_CLASS;
    return RegisterClassExW(&wc) != 0;
}

/* Keep overlays hidden until all layers have been configured. */
bool win_overlay_open(win_context_t *win) {
    assert(win != NULL);
    bool live = win->display_count > 0 && !win->slots[0].screen_pixels;
    if (live) {
        WNDCLASSW wc = {0};
        wc.hInstance = win->instance;
        wc.lpszClassName = L"sniplite_next.picker";
        wc.lpfnWndProc = picker_proc;
        if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
        win->picker_popup = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE |
                                            WS_EX_LAYERED | WS_EX_TRANSPARENT, wc.lpszClassName, L"",
                                            WS_POPUP, 0, 0, 1, 1, NULL, NULL, win->instance, NULL);
        if (!win->picker_popup || !exclude_picker(win->picker_popup, 255)) return false;
    }
    for (int32_t i = 0; i < win->display_count; i++) {
        win_display_slot_t *slot = &win->slots[i];
        HWND hwnd = CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_TOOLWINDOW | (live || slot->editor_dib ? WS_EX_LAYERED : 0),
            OVERLAY_CLASS,
            L"sniplite",
            WS_POPUP,
            slot->monitor_rect.left,
            slot->monitor_rect.top,
            slot->pixel_width,
            slot->pixel_height,
            NULL,
            NULL,
            win->instance,
            NULL);
        if (hwnd == NULL) {
            return false;
        }
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)slot);
        slot->overlay_hwnd = hwnd;
        if (live && !exclude_picker(hwnd, 1)) return false;
    }
    if (snip_core_picker_mode() && win->display_count > 0) {
        SetTimer(win->slots[0].overlay_hwnd, 95, live ? 50 : 200, NULL);
    }
    win->first_frame = true;
    return true;
}

/* Close and destroy all active overlay windows. */
void win_overlay_close(win_context_t *win) {
    assert(win != NULL);
    if (win->picker_popup) DestroyWindow(win->picker_popup);
    win->picker_popup = NULL;
    for (int32_t i = 0; i < win->display_count; i++) {
        if (win->slots[i].overlay_hwnd != NULL) {
            win->slots[i].dragging = false;
            DestroyWindow(win->slots[i].overlay_hwnd);
            win->slots[i].overlay_hwnd = NULL;
        }
    }
}

/* Return opaque handle identifying a retained layer. */
snip_layer_handle_t win_layer_get(void *ctx, int32_t display_index, snip_layer_kind_t kind) {
    (void)ctx;
    return encode_handle(display_index, kind);
}

/* Bind background screen buffer handle (already referenced in display slot). */
void win_layer_bind_texture(void *ctx, snip_layer_handle_t layer, void *tex, int32_t w, int32_t h) {
    (void)ctx;
    (void)layer;
    (void)tex;
    (void)w;
    (void)h;
}

/* Configure a layer as a stretched solid premultiplied BGRA color. */
void win_layer_set_solid(void *ctx, snip_layer_handle_t handle, uint32_t premul_bgra) {
    win_context_t *win = (win_context_t *)ctx;
    int32_t d = (int32_t)(handle >> 16) - 1;
    int32_t k = (int32_t)(handle & 0xFFFF);
    if (d < 0 || d >= win->display_count || k < 0 || k >= SNIP_LAYER_COUNT) return;
    win_layer_t *layer = &win->slots[d].layers[k];
    if (layer->is_solid && layer->solid_bgra == premul_bgra) return;
    layer->is_solid = true;
    layer->solid_bgra = premul_bgra;
    layer->dirty = true;
}

/* Copy dirty BGRA surface pixels into the retained layer buffer. */
void win_layer_upload_dirty(void *ctx,
                            snip_layer_handle_t handle,
                            snip_rect_t dirty_rect,
                            const uint32_t *pixels_bgra,
                            int32_t full_width,
                            int32_t full_height,
                            int32_t stride_pixels) {
    win_context_t *win = (win_context_t *)ctx;
    int32_t d = (int32_t)(handle >> 16) - 1;
    int32_t k = (int32_t)(handle & 0xFFFF);
    if (d < 0 || d >= win->display_count || k < 0 || k >= SNIP_LAYER_COUNT) return;
    if (!pixels_bgra || full_width <= 0 || full_height <= 0 || stride_pixels < full_width) return;

    win_layer_t *layer = &win->slots[d].layers[k];
    snip_rect_t full = { 0, 0, full_width, full_height };
    if (layer->is_solid) layer->dirty = true;
    if (layer->width != full_width || layer->height != full_height || layer->pixels == NULL) {
        if ((size_t)full_height > SIZE_MAX / sizeof(uint32_t) / (size_t)full_width) return;
        size_t needed = (size_t)full_width * (size_t)full_height;
        uint32_t *pixels = (uint32_t *)realloc(layer->pixels, needed * sizeof(uint32_t));
        if (!pixels) return;
        layer->pixels = pixels;
        layer->width = full_width;
        layer->height = full_height;
        layer->dirty = true;
    }
    layer->is_solid = false;
    snip_rect_t r = layer->dirty ? full : intersect_rect(dirty_rect, full);
    if (empty_rect(r)) return;
    size_t bytes = (size_t)(r.right - r.left) * sizeof(uint32_t);
    for (int32_t y = r.top; y < r.bottom; y++) {
        uint32_t *dst = layer->pixels + (size_t)y * (size_t)full_width + (size_t)r.left;
        const uint32_t *src = pixels_bgra + (size_t)y * (size_t)stride_pixels + (size_t)r.left;
        memcpy(dst, src, bytes);
    }
    layer->dirty_rect = empty_rect(layer->dirty_rect) ? r : union_rect(layer->dirty_rect, r);
}

/* Update a retained layer's screen box, opacity, and visibility. */
void win_layer_set_box(void *ctx,
                       snip_layer_handle_t handle,
                       snip_rect_t frame,
                       uint8_t opacity,
                       bool visible) {
    win_context_t *win = (win_context_t *)ctx;
    int32_t d = (int32_t)(handle >> 16) - 1;
    int32_t k = (int32_t)(handle & 0xFFFF);
    if (d < 0 || d >= win->display_count || k < 0 || k >= SNIP_LAYER_COUNT) return;

    win_layer_t *layer = &win->slots[d].layers[k];
    if (layer->opacity != opacity) layer->dirty = true;
    layer->frame = frame;
    layer->opacity = opacity;
    layer->visible = visible;
}

/* Present all updated retained layers across monitors. */
void win_layer_commit(void *ctx) {
    win_context_t *win = (win_context_t *)ctx;
    for (int32_t i = 0; i < win->display_count; i++) {
        present_display(&win->slots[i]);
    }
    if (!win->first_frame || win->display_count == 0) {
        if (win->picker_popup) show_picker(win);
        return;
    }
    win->first_frame = false;
    POINT pt = { 0 };
    GetCursorPos(&pt);
    HWND focus = win->slots[0].overlay_hwnd;
    for (int32_t i = 0; i < win->display_count; i++) {
        win_display_slot_t *slot = &win->slots[i];
        if (PtInRect(&slot->monitor_rect, pt)) focus = slot->overlay_hwnd;
        ShowWindow(slot->overlay_hwnd, SW_SHOWNOACTIVATE);
        UpdateWindow(slot->overlay_hwnd);
    }
    SetForegroundWindow(focus);
    SetFocus(focus);
    ScreenToClient(focus, &pt);
    SendMessageW(focus, WM_SETCURSOR, (WPARAM)focus, MAKELPARAM(HTCLIENT, WM_MOUSEMOVE));
    PostMessageW(focus, WM_MOUSEMOVE, 0, MAKELPARAM(pt.x, pt.y));
}
