/*
 * win_capture.c
 *
 * Multi-monitor DXGI/GDI desktop capture and DWM extended-frame window snapping.
 */

#include "win_media.h"
#include <assert.h>
#include <dwmapi.h>
#include <stdlib.h>
#include <string.h>
#include <uiautomationclient.h>

static void cancel_snap(win_context_t *win);

/* A warmed device holds no desktop frame. Duplication exists only during capture. */
typedef struct {
    HMONITOR monitor;
    IDXGIOutput1 *output;
    ID3D11Device *device;
    bool use_gdi;
} gpu_output_t;

static struct {
    SRWLOCK lock;
    PTP_WORK worker;
    LONG enabled;
    HMODULE dxgi, d3d;
    IDXGIFactory1 *factory;
    gpu_output_t outputs[SNIP_MAX_DISPLAYS];
    int32_t count;
} gpu;

static const GUID kFactory1 = { 0x770aae78, 0xf26f, 0x4dba, { 0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87 } };
static const GUID kOutput1 = { 0x00cddea8, 0x939b, 0x4b83, { 0xa3, 0x40, 0xa6, 0x85, 0x22, 0x66, 0x66, 0xcc } };
static const GUID kTexture2D = { 0x6f15aaf2, 0xd208, 0x4e89, { 0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c } };
static const GUID kDevice3 = { 0x6007896c, 0x3244, 0x4afd, { 0xbf, 0x18, 0xa6, 0xd3, 0xbe, 0xda, 0x50, 0x23 } };

/* Drop device references after a topology change or a switch back to GDI. */
static void release_gpu(void) {
    while (gpu.count > 0) {
        gpu_output_t *item = &gpu.outputs[--gpu.count];
        IDXGIOutput1_Release(item->output);
        ID3D11Device_Release(item->device);
    }
    if (gpu.factory) IDXGIFactory1_Release(gpu.factory);
    if (gpu.d3d) FreeLibrary(gpu.d3d);
    if (gpu.dxgi) FreeLibrary(gpu.dxgi);
    gpu.factory = NULL;
    gpu.d3d = gpu.dxgi = NULL;
}

/* One hardware device per adapter, shared across attached displays. */
static void build_gpu(void) {
    gpu.dxgi = LoadLibraryExW(L"dxgi.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    gpu.d3d = LoadLibraryExW(L"d3d11.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!gpu.dxgi || !gpu.d3d) return;
    HRESULT (WINAPI *create_factory)(REFIID, void **) = (void *)GetProcAddress(gpu.dxgi, "CreateDXGIFactory1");
    PFN_D3D11_CREATE_DEVICE create_device = (void *)GetProcAddress(gpu.d3d, "D3D11CreateDevice");
    if (!create_factory || !create_device || FAILED(create_factory(&kFactory1, (void **)&gpu.factory))) return;

    for (UINT ai = 0; gpu.count < SNIP_MAX_DISPLAYS; ai++) {
        IDXGIAdapter1 *adapter = NULL;
        if (FAILED(IDXGIFactory1_EnumAdapters1(gpu.factory, ai, &adapter))) break;
        ID3D11Device *device = NULL;
        DXGI_ADAPTER_DESC1 info;
        bool hardware = SUCCEEDED(IDXGIAdapter1_GetDesc1(adapter, &info)) && !(info.Flags & DXGI_ADAPTER_FLAG_SOFTWARE);
        for (UINT oi = 0; hardware && gpu.count < SNIP_MAX_DISPLAYS; oi++) {
            IDXGIOutput *output = NULL;
            if (FAILED(IDXGIAdapter1_EnumOutputs(adapter, oi, &output))) break;
            DXGI_OUTPUT_DESC desc;
            if (SUCCEEDED(IDXGIOutput_GetDesc(output, &desc)) && desc.AttachedToDesktop) {
                if (!device) {
                    create_device((IDXGIAdapter *)adapter, D3D_DRIVER_TYPE_UNKNOWN, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                  NULL, 0, D3D11_SDK_VERSION, &device, NULL, NULL);
                }
                gpu_output_t *item = &gpu.outputs[gpu.count];
                if (device && SUCCEEDED(IDXGIOutput_QueryInterface(output, &kOutput1, (void **)&item->output))) {
                    item->monitor = desc.Monitor;
                    item->device = device;
                    item->use_gdi = false;
                    ID3D11Device_AddRef(device);
                    gpu.count++;
                }
            }
            IDXGIOutput_Release(output);
        }
        if (device) ID3D11Device_Release(device);
        IDXGIAdapter1_Release(adapter);
    }
}

/* Never make a hotkey wait for the graphics driver to initialize. */
static void CALLBACK prepare_gpu(PTP_CALLBACK_INSTANCE instance, void *context, PTP_WORK work) {
    (void)instance;
    (void)context;
    (void)work;
    AcquireSRWLockExclusive(&gpu.lock);
    release_gpu();
    if (InterlockedCompareExchange(&gpu.enabled, 0, 0)) {
        build_gpu();
        if (!gpu.count) release_gpu();
    }
    ReleaseSRWLockExclusive(&gpu.lock);
}

void win_capture_set_fast(bool fast) {
    if (InterlockedExchange(&gpu.enabled, fast) == (LONG)fast) return;
    if (!gpu.worker) gpu.worker = CreateThreadpoolWork(prepare_gpu, NULL, NULL);
    if (gpu.worker) SubmitThreadpoolWork(gpu.worker);
}

void win_capture_shutdown(void) {
    if (gpu.worker) {
        WaitForThreadpoolWorkCallbacks(gpu.worker, TRUE);
        CloseThreadpoolWork(gpu.worker);
        gpu.worker = NULL;
    }
    release_gpu();
}

static HBITMAP create_topdown_dib(int32_t width, int32_t height, uint32_t **out_pixels);

/* Only GDI and the tone-mapped HDR preview need a separate bitmap. */
static bool ensure_bitmap(win_display_slot_t *slot) {
    if (!slot->screen_dib) {
        slot->screen_stride = slot->pixel_width;
        slot->screen_dib = create_topdown_dib(slot->pixel_width, slot->pixel_height, &slot->screen_pixels);
    }
    return slot->screen_dib != NULL;
}

static void release_staging(win_display_slot_t *slot) {
    if (!slot->staging) return;
    ID3D11DeviceContext_Unmap(slot->reader, (ID3D11Resource *)slot->staging, 0);
    ID3D11Texture2D_Release(slot->staging);
    ID3D11DeviceContext_Release(slot->reader);
    FreeLibrary(slot->d3d);
    slot->staging = NULL;
    slot->reader = NULL;
    slot->d3d = NULL;
    slot->screen_pixels = NULL;
}

/* For SDR, the mapped staging texture is the frozen screenshot. The duplication
 * and its desktop frame can be released immediately, even while editing. */
static bool read_texture(ID3D11Device *device, ID3D11Texture2D *texture, win_display_slot_t *slot,
                         UINT white, bool preserve) {
    int w = slot->pixel_width, h = slot->pixel_height;
    D3D11_TEXTURE2D_DESC desc;
    ID3D11Texture2D_GetDesc(texture, &desc);
    DXGI_FORMAT format = white ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_B8G8R8A8_UNORM;
    if (desc.Format != format || desc.Width != (UINT)w || desc.Height != (UINT)h) return false;
    desc.BindFlags = desc.MiscFlags = 0;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ | (white ? 0 : D3D11_CPU_ACCESS_WRITE);
    ID3D11Texture2D *stage = NULL;
    if (FAILED(ID3D11Device_CreateTexture2D(device, &desc, NULL, &stage))) return false;

    ID3D11DeviceContext *ctx = NULL;
    ID3D11Device_GetImmediateContext(device, &ctx);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)stage, (ID3D11Resource *)texture);
    D3D11_MAPPED_SUBRESOURCE map;
    bool ok = false;
    D3D11_MAP access = white ? D3D11_MAP_READ : D3D11_MAP_READ_WRITE;
    if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)stage, 0, access, 0, &map))) {
        if (white && map.RowPitch / 8 >= (UINT)w && !shot_hdr_blank(map.pData, map.RowPitch, w, h) &&
            ensure_bitmap(slot)) {
            HdrTransfer *table = NULL;
            ok = shot_scrgb_to_bgra(&table, slot->screen_pixels, w, map.pData, map.RowPitch, w, h, white);
            if (ok && preserve) slot->hdr_pixels = shot_copy_hdr(map.pData, map.RowPitch, w, h);
            free(table);
        } else if (!white && map.RowPitch % 4 == 0 && map.RowPitch / 4 >= (UINT)w &&
                   GetModuleHandleExW(0, L"d3d11.dll", &slot->d3d)) {
            /* A display change can rebuild the device list before we close. */
            slot->reader = ctx;
            slot->staging = stage;
            slot->screen_pixels = map.pData;
            slot->screen_stride = (int32_t)(map.RowPitch / 4);
            return true;
        }
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)stage, 0);
    }
    ID3D11Texture2D_Release(stage);
    ID3D11DeviceContext_Release(ctx);
    return ok;
}

/* Some virtual adapters report a successful readback but return opaque black.
 * Normal desktops leave this loop at the first colored pixel. */
static bool has_color(const win_display_slot_t *slot) {
    for (int y = 0; y < slot->pixel_height; y++) {
        const uint32_t *p = slot->screen_pixels + (size_t)y * slot->screen_stride;
        for (int x = 0; x < slot->pixel_width; x++)
            if (p[x] & 0xffffff) return true;
    }
    return false;
}

#define BLANK_DESKTOP MAKE_HRESULT(SEVERITY_SUCCESS, FACILITY_ITF, 0x201)

/* Reuse the recorder's HDR transfer and honor the driver's protected-content mask. */
static HRESULT capture_output(gpu_output_t *item, win_display_slot_t *slot, bool preserve, bool *hdr) {
    DXGI_OUTPUT_DESC desc;
    if (FAILED(IDXGIOutput1_GetDesc(item->output, &desc)) ||
        desc.Monitor != item->monitor || !EqualRect(&slot->monitor_rect, &desc.DesktopCoordinates)) return DXGI_ERROR_ACCESS_LOST;
    int mode = shot_output_mode((IDXGIOutput *)item->output, desc.DeviceName);
    *hdr = mode == SHOT_COLOR_HDR;
    if (desc.Rotation != DXGI_MODE_ROTATION_IDENTITY || mode == SHOT_COLOR_GDI ||
        (!*hdr && item->use_gdi)) return S_FALSE;

    IDXGIOutputDuplication *dup = NULL;
    UINT white = 0;
    if (*hdr) {
        white = shot_hdr_duplicate(item->output, item->device, desc.DeviceName, &dup);
        if (!white) return S_FALSE;
    } else {
        HRESULT hr = IDXGIOutput1_DuplicateOutput(item->output, (IUnknown *)item->device, &dup);
        if (FAILED(hr)) return hr;
    }

    DXGI_OUTDUPL_FRAME_INFO frame;
    IDXGIResource *resource;
    /* Allow one refresh on 30 Hz displays, with no delay when a frame is ready. */
    HRESULT hr = win_first_frame(dup, 36, &frame, &resource);
    if (SUCCEEDED(hr)) {
        ID3D11Texture2D *texture = NULL;
        bool ok = resource && SUCCEEDED(IDXGIResource_QueryInterface(resource, &kTexture2D, (void **)&texture)) &&
                  read_texture(item->device, texture, slot, white, preserve);
        if (texture) ID3D11Texture2D_Release(texture);
        if (resource) IDXGIResource_Release(resource);
        IDXGIOutputDuplication_ReleaseFrame(dup);
        hr = ok ? S_OK : frame.ProtectedContentMaskedOut ? E_ABORT : S_FALSE;
        if (ok && !white && !frame.ProtectedContentMaskedOut && !has_color(slot)) {
            release_staging(slot);
            hr = BLANK_DESKTOP;
        }
    }
    IDXGIOutputDuplication_Release(dup);
    return hr;
}

/* GDI remains available if the device is cold, rotated, or temporarily unavailable. */
static HRESULT capture_fast(win_display_slot_t *slot, bool *hdr) {
    bool preserve = snip_core_settings().hdr_output && !snip_core_picker_mode();
    HRESULT hr = S_FALSE;
    bool known = false;
    if (gpu.enabled && TryAcquireSRWLockExclusive(&gpu.lock)) {
        if (gpu.factory && !IDXGIFactory1_IsCurrent(gpu.factory)) {
            hr = DXGI_ERROR_ACCESS_LOST;
        } else {
            for (int32_t i = 0; i < gpu.count; i++) {
                if (gpu.outputs[i].monitor == slot->monitor) {
                    hr = capture_output(&gpu.outputs[i], slot, preserve, hdr);
                    known = hr != DXGI_ERROR_ACCESS_LOST;
                    break;
                }
            }
        }
        ReleaseSRWLockExclusive(&gpu.lock);
    }
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET || hr == DXGI_ERROR_ACCESS_LOST) {
        SubmitThreadpoolWork(gpu.worker);
    }
    /* A cold device or explicit GDI mode must never be labeled as an FP16 source.
     * WGC verifies that this monitor is HDR before opening a capture session. */
    if (hr != S_OK && hr != E_ABORT && (*hdr || (preserve && !known))) {
        HdrWgc *wgc = shot_wgc_open(slot->monitor, *hdr);
        if (wgc) {
            Img img = { .w = slot->pixel_width, .h = slot->pixel_height,
                        .hdr_out = preserve ? &slot->hdr_pixels : NULL };
            if (ensure_bitmap(slot)) img.px = slot->screen_pixels;
            if (img.px && shot_wgc_read(wgc, &img, &slot->monitor_rect, 100, false)) {
                *hdr = true;
                hr = S_OK;
            }
            shot_wgc_close(wgc);
        }
    }
    return hr;
}

/* Flush the driver's deferred staging allocations after a capture, off the drag path. */
static void trim_gpu(void) {
    if (!TryAcquireSRWLockExclusive(&gpu.lock)) return;
    for (int32_t i = 0; i < gpu.count; i++) {
        ID3D11Device *device = gpu.outputs[i].device;
        if (i && device == gpu.outputs[i - 1].device) continue;
        ID3D11DeviceContext *ctx = NULL;
        ID3D11Device_GetImmediateContext(device, &ctx);
        ID3D11DeviceContext_Flush(ctx);
        ID3D11DeviceContext_Release(ctx);
        IDXGIDevice3 *dx = NULL;
        if (SUCCEEDED(ID3D11Device_QueryInterface(device, &kDevice3, (void **)&dx))) {
            IDXGIDevice3_Trim(dx);
            IDXGIDevice3_Release(dx);
        }
    }
    ReleaseSRWLockExclusive(&gpu.lock);
}

typedef HRESULT(WINAPI *pfn_get_dpi_for_monitor_t)(HMONITOR, int, UINT *, UINT *);

/* Query per-monitor DPI scale factor via dynamically loaded shcore.dll. */
static float query_monitor_scale(HMONITOR monitor) {
    static pfn_get_dpi_for_monitor_t get_dpi = NULL;
    static bool probed = false;
    if (!probed) {
        probed = true;
        HMODULE shcore = LoadLibraryExW(L"shcore.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (shcore != NULL) {
            get_dpi = (pfn_get_dpi_for_monitor_t)(void *)GetProcAddress(shcore, "GetDpiForMonitor");
        }
    }
    if (get_dpi != NULL) {
        UINT dpi_x = 96;
        UINT dpi_y = 96;
        if (SUCCEEDED(get_dpi(monitor, 0, &dpi_x, &dpi_y)) && dpi_x >= 96) {
            return (float)dpi_x / 96.0f;
        }
    }
    return 1.0f;
}

/* Create a top-down 32bpp BGRA DIB section and return its bitmap and pixels. */
static HBITMAP create_topdown_dib(int32_t width, int32_t height, uint32_t **out_pixels) {
    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void *bits = NULL;
    HBITMAP bmp = CreateDIBSection(NULL, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (bmp != NULL && out_pixels != NULL) {
        *out_pixels = (uint32_t *)bits;
    }
    return bmp;
}

typedef struct {
    win_context_t *win;
    snip_display_list_t *out_list;
    HDC screen_dc;
} enum_monitor_ctx_t;

/* The live picker has a single small surface, shared across monitors. Keep a
 * separate HDR session only for the monitor currently under the pointer. */
static struct {
    HDC dc;
    HBITMAP dib;
    uint32_t *pixels;
    HMONITOR monitor;
    HdrWgc *hdr;
} picker;

static void close_picker(void) {
    shot_wgc_close(picker.hdr);
    if (picker.dc) DeleteDC(picker.dc);
    if (picker.dib) DeleteObject(picker.dib);
    memset(&picker, 0, sizeof(picker));
}

static bool open_picker(void) {
    picker.dc = CreateCompatibleDC(NULL);
    picker.dib = create_topdown_dib(25, 19, &picker.pixels);
    if (picker.dc && picker.dib && SelectObject(picker.dc, picker.dib)) return true;
    close_picker();
    return false;
}

bool win_picker_sample(void *ctx, int32_t display, snip_rect_t rect, uint32_t *pixels) {
    win_context_t *win = ctx;
    if (!pixels || display < 0 || display >= win->display_count) return false;
    win_display_slot_t *slot = &win->slots[display];
    int w = rect.right - rect.left, h = rect.bottom - rect.top;
    if (w < 1 || h < 1 || w > 25 || h > 19 || rect.left < 0 || rect.top < 0 ||
        rect.right > slot->pixel_width || rect.bottom > slot->pixel_height) return false;
    if (!picker.dc) {
        if (!slot->screen_pixels) return false;
        for (int i = 0; i < h; i++) {
            const uint32_t *row = slot->screen_pixels + (size_t)(rect.top + i) * slot->screen_stride + rect.left;
            for (int j = 0; j < w; j++) *pixels++ = row[j] | 0xff000000u;
        }
        return true;
    }
    int x = slot->monitor_rect.left + rect.left, y = slot->monitor_rect.top + rect.top;
    if (picker.monitor != slot->monitor) {
        shot_wgc_close(picker.hdr);
        picker.monitor = slot->monitor;
        picker.hdr = shot_wgc_open(slot->monitor, false);
    }
    if (picker.hdr) {
        RECT area = { x, y, x + w, y + h };
        Img img = {.px = pixels, .w = w, .h = h};
        if (shot_wgc_read(picker.hdr, &img, &area, 16, false)) return true;
    }
    HDC screen = GetDC(NULL);
    if (!screen) return false;
    bool ok = BitBlt(picker.dc, 0, 0, w, h, screen, x, y, SRCCOPY | CAPTUREBLT) != FALSE;
    ReleaseDC(NULL, screen);
    if (!ok || !GdiFlush()) return false;
    for (int row = 0; row < h; row++) {
        memcpy(pixels + row * w, picker.pixels + row * 25, (size_t)w * 4);
    }
    return true;
}

/* Release the captured image and compositor scratch without losing the monitor origin. */
static void release_bitmaps(win_display_slot_t *slot) {
    release_staging(slot);
    if (slot->screen_dib != NULL) DeleteObject(slot->screen_dib);
    free(slot->back_pixels);
    free(slot->hdr_pixels);
    slot->hdr_pixels = NULL;
    slot->screen_dib = NULL;
    slot->screen_pixels = slot->back_pixels = NULL;
}

/* Capture each active monitor into one top-down BGRA surface. */
static BOOL CALLBACK enum_monitor_proc(HMONITOR monitor, HDC hdc, LPRECT rect, LPARAM lparam) {
    (void)hdc;
    enum_monitor_ctx_t *ectx = (enum_monitor_ctx_t *)lparam;
    win_context_t *win = ectx->win;
    if (win->display_count >= SNIP_MAX_DISPLAYS) {
        return FALSE;
    }

    int32_t width = rect->right - rect->left;
    int32_t height = rect->bottom - rect->top;
    if (width <= 0 || height <= 0) {
        return TRUE;
    }

    win_display_slot_t *slot = &win->slots[win->display_count];
    memset(slot, 0, sizeof(*slot));
    slot->monitor = monitor;
    slot->display_index = win->display_count;
    slot->monitor_rect = *rect;
    slot->scale_factor = query_monitor_scale(monitor);
    slot->pixel_width = width;
    slot->pixel_height = height;

    snip_display_t *out = &ectx->out_list->displays[win->display_count];
    bool hdr = false;
    HRESULT hr = S_FALSE;
    if (picker.dc) goto describe;
    slot->back_pixels = (uint32_t *)malloc((size_t)max(width, height) * BAND_HEIGHT * sizeof(uint32_t));
    if (!slot->back_pixels) return TRUE;
    hr = capture_fast(slot, &hdr);
    if (hr != S_OK) {
        HDC dc = CreateCompatibleDC(ectx->screen_dc);
        bool captured = hr != E_ABORT && dc && ensure_bitmap(slot) && SelectObject(dc, slot->screen_dib) &&
                        BitBlt(dc, 0, 0, width, height, ectx->screen_dc, rect->left, rect->top, SRCCOPY | CAPTUREBLT);
        if (captured) GdiFlush();
        if (dc) DeleteDC(dc);
        if (!captured) {
            release_bitmaps(slot);
            return TRUE;
        }
        /* Only bypass this output if GDI disproves the black DXGI frame.
         * Switching engines or reconnecting the display resets this decision. */
        if (hr == BLANK_DESKTOP && has_color(slot) &&
            TryAcquireSRWLockExclusive(&gpu.lock)) {
            for (int32_t i = 0; i < gpu.count; i++) {
                if (gpu.outputs[i].monitor == monitor) gpu.outputs[i].use_gdi = true;
            }
            ReleaseSRWLockExclusive(&gpu.lock);
        }
    }

describe:
    memset(out, 0, sizeof(*out));
    out->display_id = win->display_count;
    out->bounds.left = rect->left;
    out->bounds.top = rect->top;
    out->bounds.right = rect->right;
    out->bounds.bottom = rect->bottom;
    out->scale_factor = slot->scale_factor;
    out->pixel_width = width;
    out->pixel_height = height;
    out->stride_pixels = slot->screen_stride;
    out->pixels_bgra = hdr && hr == S_OK ? slot->screen_pixels : NULL;
    out->native_texture = (void *)slot->screen_pixels;
    out->is_hdr = hdr && hr == S_OK;
    out->hdr_rgba16f = slot->hdr_pixels;
    out->hdr_stride_pixels = slot->hdr_pixels ? width : 0;

    win->display_count++;
    return TRUE;
}

/* Capture all monitors and open borderless overlay windows. */
bool win_capture_begin(void *ctx, snip_display_list_t *out_displays) {
    assert(ctx != NULL);
    assert(out_displays != NULL);
    win_context_t *win = (win_context_t *)ctx;
    if (win->display_count != 0) return false;
    win_notice_clear();
    win->snap_count = -1;
    win->snap_mode = snip_core_settings().detect_mode;
    if (snip_core_picker_mode() == 2 && open_picker()) {
        enum_monitor_ctx_t live = {win, out_displays, NULL};
        EnumDisplayMonitors(NULL, NULL, enum_monitor_proc, (LPARAM)&live);
        uint32_t probe;
        if (win->display_count && win_overlay_open(win) &&
            win_picker_sample(win, 0, (snip_rect_t){0, 0, 1, 1}, &probe)) {
            out_displays->count = win->display_count;
            return true;
        }
        /* Unsupported display affinity, an unavailable tile, or a remote
         * desktop without composition falls back to the normal frozen image. */
        win_capture_end(win);
    }
    enum_monitor_ctx_t ectx = { win, out_displays, GetDC(NULL) };
    if (ectx.screen_dc == NULL) return false;
    EnumDisplayMonitors(NULL, NULL, enum_monitor_proc, (LPARAM)&ectx);
    ReleaseDC(NULL, ectx.screen_dc);
    if (win->display_count == 0) {
        return false;
    }

    if (!win_overlay_open(win)) {
        win_capture_end(win);
        return false;
    }
    POINT cursor;
    if (!snip_core_picker_mode() && GetCursorPos(&cursor)) {
        out_displays->cursor = (snip_point_t){cursor.x, cursor.y};
        out_displays->has_cursor = true;
    }
    win->captured_count = win->display_count;
    out_displays->count = win->display_count;
    return true;
}

/* The compositor uses RGB only. Normalize desktop alpha once, when the core
 * actually needs opaque pixels for annotation or output, never on F1. */
bool win_capture_map_cpu(void *ctx, int32_t display_index, snip_display_t *display) {
    assert(ctx != NULL);
    assert(display != NULL);
    win_context_t *win = (win_context_t *)ctx;
    if (display_index < 0 || display_index >= win->display_count) {
        return false;
    }
    win_display_slot_t *slot = &win->slots[display_index];
    if (!slot->screen_pixels) return false;
    for (int y = 0; y < slot->pixel_height; ++y) {
        uint32_t *row = slot->screen_pixels + (size_t)y * slot->screen_stride;
        for (int x = 0; x < slot->pixel_width; ++x) row[x] |= 0xff000000u;
    }
    display->pixels_bgra = slot->screen_pixels;
    display->stride_pixels = slot->screen_stride;
    return true;
}

/* Destroy overlay windows and free captured monitor bitmaps. */
void win_capture_end(void *ctx) {
    assert(ctx != NULL);
    win_context_t *win = (win_context_t *)ctx;
    cancel_snap(win);
    win_overlay_close(win);
    if (picker.dc) close_picker();
    win_text_reset();

    for (int32_t i = 0; i < win->display_count; i++) {
        win_display_slot_t *slot = &win->slots[i];
        release_bitmaps(slot);
        for (int32_t k = 0; k < SNIP_LAYER_COUNT; k++) {
            if (slot->layers[k].pixels != NULL) {
                free(slot->layers[k].pixels);
                slot->layers[k].pixels = NULL;
            }
        }
    }
    win->display_count = 0;
    GdiFlush();
    trim_gpu();
}

/* Take one front-to-back DWM snapshot for the lifetime of the frozen screenshot. */
static BOOL CALLBACK snap_enum_proc(HWND hwnd, LPARAM lparam) {
    win_context_t *win = (win_context_t *)lparam;
    if (win->snap_count >= (int32_t)ARRAYSIZE(win->snap_windows)) {
        return FALSE;
    }
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) {
        return TRUE;
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == GetCurrentProcessId()) {
        return TRUE;
    }

    /* A transparent desktop mask may be first in z-order even though the
     * pointer belongs to the window underneath. Keep translucent windows. */
    LONG ex = GetWindowLongW(hwnd, GWL_EXSTYLE);
    if (ex & WS_EX_TRANSPARENT) return TRUE;
    if (ex & WS_EX_LAYERED) {
        BYTE alpha;
        DWORD flags;
        if (GetLayeredWindowAttributes(hwnd, NULL, &alpha, &flags) &&
            (flags & LWA_ALPHA) && !alpha) return TRUE;
    }

    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return TRUE;
    }

    RECT r;
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) {
        if (!GetWindowRect(hwnd, &r)) {
            return TRUE;
        }
    }

    if (!IsRectEmpty(&r)) {
        win->snap_handles[win->snap_count] = hwnd;
        win->snap_windows[win->snap_count++] = r;
    }
    return TRUE;
}

/* Mouse motion uses only cached windows and native child bounds. UI Automation
 * runs after motion settles, with one worker and only the latest point pending. */
#define SNAP_TIMER 0x534e
typedef struct {
    HWND target;
    DWORD pid;
    RECT monitor, bounds;
    POINT point;
    snip_rect_t rects[SNIP_MAX_SNAP_RECTS];
    int32_t count, display;
    snip_snap_callback_t callback;
    void *user;
    LONG generation;
} snap_query_t;

static snap_query_t pending, running;
static volatile LONG snap_generation, snap_phase;

static void cancel_snap(win_context_t *win) {
    InterlockedIncrement(&snap_generation);
    if (win->daemon_hwnd) KillTimer(win->daemon_hwnd, SNAP_TIMER);
    pending.callback = NULL;
}

/* Keep the wheel chain ordered from the smallest visible child to the screen. */
static void add_snap(snap_query_t *q, RECT r) {
    if (q->count == SNIP_MAX_SNAP_RECTS || !PtInRect(&r, q->point)) return;
    int x = q->monitor.left, y = q->monitor.top;
    snip_rect_t local = {r.left - x, r.top - y, r.right - x, r.bottom - y};
    int64_t area = (int64_t)(r.right - r.left) * (r.bottom - r.top);
    int i = 0;
    while (i < q->count) {
        snip_rect_t *p = &q->rects[i];
        if (!memcmp(p, &local, sizeof(local))) return;
        if ((int64_t)(p->right - p->left) * (p->bottom - p->top) > area) break;
        i++;
    }
    memmove(q->rects + i + 1, q->rects + i, (size_t)(q->count - i) * sizeof(local));
    q->rects[i] = local;
    q->count++;
}

/* Walk the captured window, not the full-screen overlay under the pointer. */
static void snap_elements(snap_query_t *q) {
    static const GUID cls = {0xe22ad333, 0xb25f, 0x460c, {0x83,0xd0,0x05,0x81,0x10,0x73,0x95,0xc9}};
    static const GUID iid = {0x34723aff, 0x0c9d, 0x49d0, {0x98,0x96,0x7a,0xb5,0x2d,0xf8,0xcd,0x8a}};
    IUIAutomation2 *uia = NULL;
    IUIAutomationCondition *all = NULL;
    IUIAutomationCacheRequest *cache = NULL;
    IUIAutomationElement *parent = NULL;
    DWORD pid = 0;
    if (!GetWindowThreadProcessId(q->target, &pid) || pid != q->pid) return;
    if (FAILED(CoCreateInstance(&cls, NULL, CLSCTX_INPROC_SERVER, &iid, (void **)&uia))) return;
    if (FAILED(IUIAutomation2_put_ConnectionTimeout(uia, 200)) ||
        FAILED(IUIAutomation2_put_TransactionTimeout(uia, 200)) ||
        FAILED(IUIAutomation2_CreateTrueCondition(uia, &all)) ||
        FAILED(IUIAutomation2_CreateCacheRequest(uia, &cache)) ||
        FAILED(IUIAutomationCacheRequest_AddProperty(cache, UIA_BoundingRectanglePropertyId)) ||
        FAILED(IUIAutomationCacheRequest_AddProperty(cache, UIA_IsOffscreenPropertyId)) ||
        FAILED(IUIAutomation2_ElementFromHandle(uia, q->target, &parent))) goto done;

    ULONGLONG end = GetTickCount64() + 150;
    int budget = 512;
    for (int depth = 0; parent && depth < 16 && budget > 0 && GetTickCount64() < end; depth++) {
        if (InterlockedCompareExchange(&snap_generation, 0, 0) != q->generation) break;
        IUIAutomationElementArray *list = NULL;
        if (FAILED(IUIAutomationElement_FindAllBuildCache(parent, TreeScope_Children, all, cache, &list)) || !list) break;
        IUIAutomationElement_Release(parent);
        parent = NULL;
        int n = 0;
        IUIAutomationElementArray_get_Length(list, &n);
        int64_t best = INT64_MAX;
        for (int i = 0; i < n && budget > 0; i++, budget--) {
            IUIAutomationElement *el = NULL;
            if (FAILED(IUIAutomationElementArray_GetElement(list, i, &el)) || !el) continue;
            RECT bounds, r;
            BOOL off = FALSE;
            IUIAutomationElement_get_CachedIsOffscreen(el, &off);
            if (!off && SUCCEEDED(IUIAutomationElement_get_CachedBoundingRectangle(el, &bounds)) &&
                IntersectRect(&r, &q->bounds, &bounds) && PtInRect(&r, q->point) &&
                r.right - r.left >= 8 && r.bottom - r.top >= 8) {
                add_snap(q, r);
                int64_t area = (int64_t)(r.right - r.left) * (r.bottom - r.top);
                if (area < best) {
                    best = area;
                    if (parent) IUIAutomationElement_Release(parent);
                    parent = el;
                    continue;
                }
            }
            IUIAutomationElement_Release(el);
        }
        IUIAutomationElementArray_Release(list);
    }
done:
    if (parent) IUIAutomationElement_Release(parent);
    if (cache) IUIAutomationCacheRequest_Release(cache);
    if (all) IUIAutomationCondition_Release(all);
    IUIAutomation2_Release(uia);
}

static void CALLBACK query_elements(PTP_CALLBACK_INSTANCE instance, void *ctx) {
    (void)instance;
    (void)ctx;
    if (SUCCEEDED(CoInitializeEx(NULL, COINIT_MULTITHREADED))) {
        snap_elements(&running);
        CoUninitialize();
    }
    InterlockedExchange(&snap_phase, 2);
}

static void CALLBACK snap_timer(HWND hwnd, UINT msg, UINT_PTR id, DWORD time) {
    (void)msg;
    (void)time;
    if (!pending.callback) return;
    LONG phase = InterlockedCompareExchange(&snap_phase, 0, 2);
    if (phase == 1) return;
    if (phase == 2 && pending.generation == running.generation) {
        KillTimer(hwnd, id);
        pending.callback = NULL;
        if (running.count > pending.count) {
            running.callback(running.display, running.rects, running.count, running.user);
        }
        return;
    }
    running = pending;
    InterlockedExchange(&snap_phase, 1);
    if (!TrySubmitThreadpoolCallback(query_elements, NULL, NULL)) {
        InterlockedExchange(&snap_phase, 0);
        KillTimer(hwnd, id);
        pending.callback = NULL;
    }
}

void win_snap_query_async(void *ctx,
                          int32_t display_index,
                          snip_point_t point,
                          snip_snap_callback_t callback,
                          void *user_data) {
    win_context_t *win = ctx;
    if (!win || !callback || display_index < 0 || display_index >= win->display_count) return;
    if (win->snap_count < 0) {
        win->snap_count = 0;
        EnumWindows(snap_enum_proc, (LPARAM)win);
    }
    RECT m = win->slots[display_index].monitor_rect;
    POINT pt = {m.left + point.x, m.top + point.y};
    snap_query_t *q = &pending;
    q->generation = InterlockedIncrement(&snap_generation);
    q->monitor = m;
    q->point = pt;
    q->count = 0;
    q->callback = NULL;
    add_snap(q, m);
    for (int i = 0; i < win->snap_count; i++) {
        RECT r;
        if (!PtInRect(&win->snap_windows[i], pt) || !IntersectRect(&r, &m, &win->snap_windows[i])) continue;
        add_snap(q, r);
        if (win->snap_mode == 1) break;
        HWND parent = win->snap_handles[i];
        for (int depth = 0; depth < 16; depth++) {
            POINT local = pt;
            if (!ScreenToClient(parent, &local)) break;
            HWND child = ChildWindowFromPointEx(parent, local, CWP_SKIPINVISIBLE | CWP_SKIPTRANSPARENT);
            RECT bounds, clipped;
            if (!child || child == parent || !GetWindowRect(child, &bounds) ||
                !IntersectRect(&clipped, &r, &bounds) || !PtInRect(&clipped, pt)) break;
            add_snap(q, clipped);
            parent = child;
            r = clipped;
        }
        if (win->snap_mode == 2 && win->daemon_hwnd && GetWindowThreadProcessId(parent, &q->pid)) {
            q->bounds = r;
            q->target = parent;
            q->display = display_index;
            q->callback = callback;
            q->user = user_data;
            SetTimer(win->daemon_hwnd, SNAP_TIMER, 45, snap_timer);
        }
        break;
    }
    if (!q->callback && win->daemon_hwnd) KillTimer(win->daemon_hwnd, SNAP_TIMER);
    callback(display_index, q->rects, q->count, user_data);
}
