/*
 * win_record_ui.c
 *
 * The UI thread owns the editable frame, countdown and toolbar. The worker
 * gets an immutable region and private output path until the encoder drains.
 */

#include "win_media.h"
#include <windowsx.h>

enum { EDGE_L = 1, EDGE_T = 2, EDGE_R = 4, EDGE_B = 8, MOVE_FRAME = 15 };
enum { TIMER_RECORD = 2 };

typedef struct {
    HWND guide_hwnd, bar_hwnd, popup;
    HANDLE stop, pause, changed, worker;
    RecParams params;
    snip_record_bar_t bar;
    RECT monitor, work, selection, drag_rect;
    POINT drag_point;
    float scale;
    LONG cursor, mute;
    int edges, frame_t, fps_video, fps_gif, saved_cd, remaining;
    ULONGLONG start, paused_at, delay;
    bool discard, started, dialog, border, format_changed;
    HRESULT result;
    HFONT font;
    win_label_t text;
    HBRUSH stripe;
    uint32_t *pixels;
    size_t capacity;
} win_rec_state_t;

static win_rec_state_t g_rec;

static int px(int n) { return lroundf(n * g_rec.scale); }
static int bar_height(void) { return px(30) + 2 * px(4) + (g_rec.bar.missing_audio ? px(22) : 0); }
static bool ready(void) { return !g_rec.bar.live && !g_rec.delay; }
static void rec_action(int id);

static void win_rec_cleanup(void) {
    if (g_rec.worker) CloseHandle(g_rec.worker);
    if (g_rec.stop) CloseHandle(g_rec.stop);
    if (g_rec.pause) CloseHandle(g_rec.pause);
    if (g_rec.changed) CloseHandle(g_rec.changed);
    if (g_rec.popup) DestroyWindow(g_rec.popup);
    if (g_rec.guide_hwnd) DestroyWindow(g_rec.guide_hwnd);
    if (g_rec.bar_hwnd) {
        UnregisterHotKey(g_rec.bar_hwnd, SNIP_REC_START);
        UnregisterHotKey(g_rec.bar_hwnd, SNIP_REC_CANCEL);
        UnregisterHotKey(g_rec.bar_hwnd, SNIP_REC_PAUSE);
        DestroyWindow(g_rec.bar_hwnd);
    }
    if (g_rec.font) DeleteObject(g_rec.font);
    if (g_rec.stripe) DeleteObject(g_rec.stripe);
    free(g_rec.pixels);
    g_rec = (win_rec_state_t){0};
}

static int fit(int pos, int low, int high, int size) {
    int margin = px(4);
    return CLAMPI(pos, low + margin, MAXI(low + margin, high - size - margin));
}

static void rec_layout(void) {
    RECT area = g_rec.params.region, work = g_rec.work;
    int w = snip_core_record_bar(&g_rec.bar, g_rec.scale, -1, -1, NULL);
    int h = bar_height(), gap = g_rec.frame_t + px(6);
    int x = area.right - w, y = area.bottom + gap;
    if (y + h > work.bottom) y = area.top - h - gap;
    if (y < work.top) {
        x = work.right - w - px(14);
        y = work.bottom - h - px(14);
    }
    SetWindowPos(g_rec.bar_hwnd, HWND_TOPMOST, fit(x, work.left, work.right, w),
        fit(y, work.top, work.bottom, h), w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(g_rec.bar_hwnd, NULL, FALSE);
}

/* The ring is a window region. Tile a small diagonal stripe instead of
 * allocating and clearing a desktop-sized BGRA buffer for each drag. */
static HBRUSH stripe_brush(bool paused) {
    int period = 2 * MAXI(6, px(8));
    BITMAPINFO bi = {0};
    bi.bmiHeader = (BITMAPINFOHEADER){sizeof(BITMAPINFOHEADER), period, -period, 1, 32, BI_RGB};
    uint32_t *pixels;
    HBITMAP tile = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, (void **)&pixels, NULL, 0);
    if (!tile) return NULL;
    for (int y = 0; y < period; ++y) {
        for (int x = 0; x < period; ++x) {
            bool on = (x + y) % period < period / 2;
            *pixels++ = paused ? (on ? 0xF5A623 : 0x3A3A40) : (on ? 0x1A8CFF : 0xFFFFFF);
        }
    }
    HBRUSH brush = CreatePatternBrush(tile);
    DeleteObject(tile);
    return brush;
}

static void rec_frame(void) {
    HWND hwnd = g_rec.guide_hwnd;
    bool edit = ready();
    int t = g_rec.frame_t = edit ? MAXI(5, px(6)) : MAXI(2, px(3));
    if (!edit && !g_rec.border) {
        ShowWindow(hwnd, SW_HIDE);
        return;
    }
    if (!edit) {
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, GetWindowLongPtrW(hwnd, GWL_EXSTYLE) | WS_EX_TRANSPARENT);
        if (g_rec.stripe) DeleteObject(g_rec.stripe);
        g_rec.stripe = NULL;
    }
    RECT r = g_rec.params.region, last;
    int w = r.right - r.left + 2 * t, h = r.bottom - r.top + 2 * t;
    GetClientRect(hwnd, &last);
    if (w != last.right || h != last.bottom || !edit) {
        HRGN ring = CreateRectRgn(0, 0, w, h);
        HRGN hole = CreateRectRgn(t, t, w - t, h - t);
        bool ok = ring && hole && CombineRgn(ring, ring, hole, RGN_DIFF) != ERROR && SetWindowRgn(hwnd, ring, FALSE);
        if (hole) DeleteObject(hole);
        if (!ok) {
            if (ring) DeleteObject(ring);
            ShowWindow(hwnd, SW_HIDE);
            return;
        }
    }
    SetWindowPos(hwnd, HWND_TOPMOST, r.left - t, r.top - t, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(hwnd, NULL, FALSE);
}

static void rec_select(RECT rect) {
    g_rec.selection = rect;
    snip_record_bar_t *b = &g_rec.bar;
    RecParams *p = &g_rec.params;
    p->format = b->format == 1 ? REC_FORMAT_GIF : b->format == 2 ? REC_FORMAT_WMV : REC_FORMAT_MP4;
    p->region = rec_format_region(rect, p->format);
    b->width = p->region.right - p->region.left;
    b->height = p->region.bottom - p->region.top;
    rec_frame();
    rec_layout();
}

static int frame_edges(HWND hwnd, POINT p) {
    RECT r;
    GetWindowRect(hwnd, &r);
    int corner = g_rec.frame_t + px(18);
    int edges = p.x < r.left + corner ? EDGE_L : p.x >= r.right - corner ? EDGE_R : 0;
    edges |= p.y < r.top + corner ? EDGE_T : p.y >= r.bottom - corner ? EDGE_B : 0;
    int third = (r.right - r.left) / 3;
    return edges == EDGE_T && p.x >= r.left + third && p.x <= r.right - third ? MOVE_FRAME : edges;
}

static void rec_drag(POINT p) {
    RECT r = g_rec.drag_rect, m = g_rec.monitor;
    int dx = p.x - g_rec.drag_point.x, dy = p.y - g_rec.drag_point.y, e = g_rec.edges;
    if (e == MOVE_FRAME) {
        OffsetRect(&r, CLAMPI(dx, m.left - r.left, m.right - r.right), CLAMPI(dy, m.top - r.top, m.bottom - r.bottom));
    } else {
        if (e & EDGE_L) r.left = CLAMPI(r.left + dx, m.left, r.right - 32);
        if (e & EDGE_R) r.right = CLAMPI(r.right + dx, r.left + 32, m.right);
        if (e & EDGE_T) r.top = CLAMPI(r.top + dy, m.top, r.bottom - 32);
        if (e & EDGE_B) r.bottom = CLAMPI(r.bottom + dy, r.top + 32, m.bottom);
    }
    if (!EqualRect(&r, &g_rec.selection)) rec_select(r);
}

static LRESULT CALLBACK rec_guide_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    POINT p;
    switch (msg) {
        case WM_SETCURSOR: {
            if (!ready() || !GetCursorPos(&p)) break;
            int e = g_rec.edges ? g_rec.edges : frame_edges(hwnd, p);
            LPCWSTR cursor = e == MOVE_FRAME ? IDC_SIZEALL :
                e == (EDGE_L | EDGE_T) || e == (EDGE_R | EDGE_B) ? IDC_SIZENWSE :
                e == (EDGE_R | EDGE_T) || e == (EDGE_L | EDGE_B) ? IDC_SIZENESW :
                e & (EDGE_L | EDGE_R) ? IDC_SIZEWE : IDC_SIZENS;
            SetCursor(LoadCursorW(NULL, cursor));
            return TRUE;
        }
        case WM_LBUTTONDOWN:
            if (ready() && GetCursorPos(&g_rec.drag_point)) {
                g_rec.drag_rect = g_rec.selection;
                g_rec.edges = frame_edges(hwnd, g_rec.drag_point);
                SetCapture(hwnd);
            }
            return 0;
        case WM_MOUSEMOVE:
            if (g_rec.edges && ready() && GetCursorPos(&p)) rec_drag(p);
            return 0;
        case WM_LBUTTONUP:
            if (GetCapture() == hwnd) ReleaseCapture();
            return 0;
        case WM_CAPTURECHANGED:
            g_rec.edges = 0;
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            RECT r;
            GetClientRect(hwnd, &r);
            if ((ready() || g_rec.bar.paused) && !g_rec.stripe)
                g_rec.stripe = stripe_brush(g_rec.bar.paused);
            bool striped = ready() || g_rec.bar.paused;
            SetDCBrushColor(dc, g_rec.bar.live ? RGB(229,72,77) : RGB(26,140,255));
            FillRect(dc, &r, striped && g_rec.stripe ? g_rec.stripe : GetStockObject(DC_BRUSH));
            if (ready()) {
                int len = MINI(px(16), MINI(r.right, r.bottom) / 4);
                for (int i = 0; i < 4; ++i) {
                    int x = i & 1 ? r.right - len : 0, y = i & 2 ? r.bottom - len : 0;
                    RECT corner = {x, y, x + len, y + len};
                    FillRect(dc, &corner, GetStockObject(WHITE_BRUSH));
                }
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void popup_font(bool countdown) {
    if (g_rec.font) DeleteObject(g_rec.font);
    g_rec.font = CreateFontW(-px(countdown ? 46 : 12), 0, 0, 0, countdown ? FW_BOLD : FW_NORMAL,
        FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, win_ui_face());
}

static LRESULT CALLBACK rec_popup_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_LBUTTONUP && g_rec.delay) {
        rec_action(SNIP_REC_START);
        return 0;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT r;
        GetClientRect(hwnd, &r);
        bool dark = snip_core_is_dark_theme();
        bool cd = g_rec.delay != 0;
        SetDCBrushColor(dc, cd ? RGB(26,140,255) : dark ? 0x5A5A5A : 0x8C8C8C);
        FillRect(dc, &r, GetStockObject(DC_BRUSH));
        int t = cd ? MAXI(1, px(2)) : 1;
        InflateRect(&r, -t, -t);
        SetDCBrushColor(dc, dark ? 0x2B2B2B : cd ? 0xF7F7F7 : 0xFFFFFF);
        FillRect(dc, &r, GetStockObject(DC_BRUSH));
        HGDIOBJ old = SelectObject(dc, g_rec.font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, dark ? 0xF0F0F0 : 0x1F1F1F);
        WCHAR digit[] = {(WCHAR)(L'0' + CLAMPI(g_rec.remaining, 1, 9)), 0};
        DrawTextW(dc, cd ? digit : g_rec.text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, old);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void rec_tip(void) {
    if (!g_rec.popup || g_rec.delay) return;
    int center;
    const char *text = snip_core_record_hint(&g_rec.bar, g_rec.scale, &center);
    if (!text || !MultiByteToWideChar(CP_UTF8, 0, text, -1, g_rec.text, 160)) {
        ShowWindow(g_rec.popup, SW_HIDE);
        return;
    }
    RECT r, work = g_rec.work;
    GetWindowRect(g_rec.bar_hwnd, &r);
    HDC dc = GetDC(g_rec.popup);
    HGDIOBJ old = SelectObject(dc, g_rec.font);
    SIZE size = {0};
    GetTextExtentPoint32W(dc, g_rec.text, lstrlenW(g_rec.text), &size);
    SelectObject(dc, old);
    ReleaseDC(g_rec.popup, dc);
    int w = size.cx + px(14), h = px(24);
    int x = fit(r.left + center - w / 2, work.left, work.right, w);
    int y = r.bottom + px(4);
    if (y + h > work.bottom - px(4)) y = r.top - h - px(4);
    SetWindowPos(g_rec.popup, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(g_rec.popup, NULL, FALSE);
}

static const WCHAR *rec_ext(void) {
    return g_rec.bar.format == 1 ? L"gif" : g_rec.bar.format == 2 ? L"wmv" : L"mp4";
}

static DWORD WINAPI record_worker(void *unused) {
    (void)unused;
    HRESULT close_hr = S_OK;
    HRESULT hr = rec_session_run(&g_rec.params, g_rec.stop, g_rec.pause, g_rec.changed,
                                 0, g_rec.bar_hwnd, NULL, NULL, &close_hr);
    g_rec.result = FAILED(hr) ? hr : close_hr;
    return 0;
}

static bool record_begin(void) {
    WCHAR folder[MAX_PATH];
    DWORD len = GetTempPathW(MAX_PATH, folder);
    if (!len || len >= MAX_PATH - 56) return false;
    RecParams *p = &g_rec.params;
    snip_record_bar_t *b = &g_rec.bar;
    wsprintfW(p->path, L"%ssniplite-%08x-%08x.%s", folder, GetCurrentProcessId(), GetTickCount(), rec_ext());
    HANDLE file = CreateFileW(p->path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return false;
    CloseHandle(file);

    UnregisterHotKey(g_rec.bar_hwnd, SNIP_REC_START);
    UnregisterHotKey(g_rec.bar_hwnd, SNIP_REC_CANCEL);
    RegisterHotKey(g_rec.bar_hwnd, SNIP_REC_PAUSE, MOD_CONTROL | MOD_SHIFT | MOD_NOREPEAT, 'P');
    ShowWindow(g_rec.popup, SW_HIDE);
    if (g_rec.delay) {
        popup_font(false);
        SetLayeredWindowAttributes(g_rec.popup, 0, 255, LWA_ALPHA);
    }
    snip_core_record_remember(b, g_rec.format_changed);
    p->options.fps = b->fps;
    p->audio = b->format == 0 ? b->audio : 0;
    b->audio = p->audio;
    p->click_fx = b->clicks;
    p->cursor = &g_rec.cursor;
    p->mute = &g_rec.mute;
    g_rec.cursor = b->cursor;
    b->live = true;
    b->hover = 0;
    g_rec.delay = 0;
    rec_frame();
    rec_layout();

    g_rec.stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    g_rec.pause = CreateEventW(NULL, TRUE, FALSE, NULL);
    g_rec.changed = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (g_rec.stop && g_rec.pause && g_rec.changed)
        g_rec.worker = CreateThread(NULL, 0, record_worker, NULL, 0, NULL);
    if (g_rec.worker) return true;
    DeleteFileW(p->path);
    return false;
}

static void rec_finish(bool discard) {
    if (!g_rec.worker || g_rec.bar.finishing) return;
    g_rec.discard = discard;
    g_rec.bar.finishing = true;
    ShowWindow(g_rec.popup, SW_HIDE);
    SetEvent(g_rec.stop);
    SetEvent(g_rec.changed);
    InvalidateRect(g_rec.bar_hwnd, NULL, FALSE);
}

static bool record_size(uint64_t *bytes) {
    WIN32_FILE_ATTRIBUTE_DATA attr;
    if (!GetFileAttributesExW(g_rec.params.path, GetFileExInfoStandard, &attr)) return false;
    *bytes = ((uint64_t)attr.nFileSizeHigh << 32) | attr.nFileSizeLow;
    return true;
}

/* Move only after the encoder closes. Never overwrite a file created while
 * recording or fall back to deleting a recording on a failed save. */
static bool record_publish(WCHAR *path) {
    WCHAR stem[MAX_PATH];
    int n = win_capture_folder(path, snip_core_output_dir(true));
    if (!n || !win_capture_stem(stem) || n + lstrlenW(stem) + 12 >= MAX_PATH) return false;
    lstrcpyW(path + n, stem);
    n = lstrlenW(path);
    for (int i = 0; i < 1000; ++i) {
        if (i) wsprintfW(path + n, L"_%d.%s", i, rec_ext());
        else wsprintfW(path + n, L".%s", rec_ext());
        if (MoveFileExW(g_rec.params.path, path, MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH)) return true;
        DWORD error = GetLastError();
        if (error != ERROR_ALREADY_EXISTS && error != ERROR_FILE_EXISTS) break;
    }
    return false;
}

static void record_save(void) {
    g_rec.dialog = true;
    KillTimer(g_rec.bar_hwnd, TIMER_RECORD);
    ShowWindow(g_rec.popup, SW_HIDE);
    ShowWindow(g_rec.guide_hwnd, SW_HIDE);
    ShowWindow(g_rec.bar_hwnd, SW_HIDE);
    win_label_t text;
    WCHAR path[MAX_PATH];
    const WCHAR *temp = g_rec.params.path;
    if (g_rec.discard) {
        DeleteFileW(temp);
    } else if (record_size(&g_rec.bar.file_bytes) && !g_rec.bar.file_bytes) {
        DeleteFileW(temp);
        MessageBoxW(NULL, win_label(text, "Recording failed. Check the encoder or choose another format."), L"sniplite", MB_ICONERROR);
    } else if (FAILED(g_rec.result) || !record_publish(path)) {
        const char *msg = FAILED(g_rec.result) ? "Recording failed. Temporary file retained" : "Save failed. Temporary file retained";
        MessageBoxW(NULL, temp, win_label(text, msg), MB_ICONWARNING);
    } else {
        win_notice_saved("Recording saved", path, &g_rec.work);
    }
    win_rec_cleanup();
}

int win_record_state(void) {
    if (!g_rec.bar_hwnd) return 0;
    if (!g_rec.started || g_rec.bar.finishing || g_rec.dialog) return -1;
    return g_rec.bar.paused ? 2 : 1;
}

void win_record_command(bool stop) {
    if (win_record_state() <= 0) return;
    if (stop) {
        rec_finish(false);
        return;
    }
    g_rec.bar.paused = !g_rec.bar.paused;
    if (g_rec.bar.paused) {
        g_rec.paused_at = GetTickCount64();
        SetEvent(g_rec.pause);
    } else {
        g_rec.start += GetTickCount64() - g_rec.paused_at;
        ResetEvent(g_rec.pause);
    }
    SetEvent(g_rec.changed);
    InvalidateRect(g_rec.guide_hwnd, NULL, FALSE);
    InvalidateRect(g_rec.bar_hwnd, NULL, FALSE);
    rec_tip();
}

void win_record_shutdown(void) {
    if (!g_rec.bar_hwnd || g_rec.dialog) return;
    if (g_rec.worker) {
        rec_finish(false);
        WaitForSingleObject(g_rec.worker, INFINITE);
        record_save();
    } else win_rec_cleanup();
}

static void rec_action(int id) {
    snip_record_bar_t *b = &g_rec.bar;
    if (b->finishing || g_rec.dialog) return;
    if (g_rec.delay && id != SNIP_REC_CANCEL && id != SNIP_REC_START) return;
    if (b->live && id < SNIP_REC_MUTE && id != SNIP_REC_CURSOR) return;
    if (!g_rec.delay || id != SNIP_REC_START) snip_core_record_event((uint32_t)id);
    switch (id) {
        case SNIP_REC_FORMAT:
            b->format = b->format == 0 ? 2 : b->format == 2 ? 1 : 0;
            b->fps = b->format == 1 ? g_rec.fps_gif : g_rec.fps_video;
            g_rec.format_changed = true;
            b->hover = 0;
            rec_select(g_rec.selection);
            break;
        case SNIP_REC_FPS: {
            const int rates[] = {10, 15, 24, 25, 30, 50, 60};
            int i = 0;
            while (i < 7 && rates[i] <= b->fps) i++;
            b->fps = rates[i % (b->format == 1 ? 6 : 7)];
            if (b->format == 1) g_rec.fps_gif = b->fps;
            else g_rec.fps_video = b->fps;
            break;
        }
        case SNIP_REC_AUDIO: b->audio = (b->audio + 1) % 4; break;
        case SNIP_REC_CLICK: if (b->cursor) b->clicks = !b->clicks; break;
        case SNIP_REC_TIMER: b->countdown = b->countdown ? 0 : g_rec.saved_cd; break;
        case SNIP_REC_CURSOR:
            b->cursor = !b->cursor;
            InterlockedExchange(&g_rec.cursor, b->cursor);
            break;
        case SNIP_REC_MUTE:
            b->muted = !b->muted;
            InterlockedExchange(&g_rec.mute, b->muted);
            break;
        case SNIP_REC_START:
            if (g_rec.edges) ReleaseCapture();
            if (!g_rec.delay && !SetTimer(g_rec.bar_hwnd, TIMER_RECORD, 100, NULL)) {
                win_rec_cleanup();
                win_label_t text;
                MessageBoxW(NULL, win_label(text, "Recording failed. Check the encoder or choose another format."), L"sniplite", MB_ICONERROR);
                return;
            }
            if (b->countdown && !g_rec.delay) {
                g_rec.remaining = b->countdown;
                g_rec.delay = GetTickCount64() + b->countdown * 1000;
                ShowWindow(g_rec.bar_hwnd, SW_HIDE);
                rec_frame();
                RECT r = g_rec.params.region;
                int side = px(92);
                popup_font(true);
                SetLayeredWindowAttributes(g_rec.popup, 0, 232, LWA_ALPHA);
                SetWindowPos(g_rec.popup, HWND_TOPMOST, (r.left + r.right - side) / 2,
                    (r.top + r.bottom - side) / 2, side, side, SWP_NOACTIVATE | SWP_SHOWWINDOW);
                InvalidateRect(g_rec.popup, NULL, FALSE);
            } else if (!record_begin()) {
                win_rec_cleanup();
                win_label_t text;
                MessageBoxW(NULL, win_label(text, "Cannot create recording file."), L"sniplite", MB_ICONERROR);
            }
            return;
        case SNIP_REC_CANCEL: win_rec_cleanup(); return;
        case SNIP_REC_PAUSE: win_record_command(false); return;
        case SNIP_REC_DISCARD: rec_finish(true); return;
        case SNIP_REC_STOP: rec_finish(false); return;
    }
    InvalidateRect(g_rec.bar_hwnd, NULL, FALSE);
    rec_tip();
}

static void rec_tick(void) {
    snip_record_bar_t *b = &g_rec.bar;
    ULONGLONG now = GetTickCount64();
    if (g_rec.delay) {
        int count = now >= g_rec.delay ? 0 : (int)((g_rec.delay - now + 999) / 1000);
        if (!count) rec_action(SNIP_REC_START);
        else if (count != g_rec.remaining) {
            g_rec.remaining = count;
            InvalidateRect(g_rec.popup, NULL, FALSE);
        }
    } else if (g_rec.worker && WaitForSingleObject(g_rec.worker, 0) == WAIT_OBJECT_0) {
        record_save();
    } else if (g_rec.started && !b->paused && !b->finishing) {
        ULONGLONG elapsed = now - g_rec.start;
        bool dim = elapsed % 1000 >= 500;
        int sec = (int)(elapsed / 1000);
        if (b->seconds != sec || b->dim_dot != dim) {
            if (b->seconds != sec) record_size(&b->file_bytes);
            b->seconds = sec;
            b->dim_dot = dim;
            InvalidateRect(g_rec.bar_hwnd, NULL, FALSE);
        }
    }
}

static void rec_hover(HWND hwnd, int id) {
    if (g_rec.bar.hover == id) return;
    g_rec.bar.hover = id;
    if (id) {
        TRACKMOUSEEVENT tracking = {sizeof(tracking), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&tracking);
    }
    rec_tip();
    InvalidateRect(hwnd, NULL, FALSE);
}

static LRESULT CALLBACK rec_bar_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    snip_record_bar_t *b = &g_rec.bar;
    switch (msg) {
        case WM_SETCURSOR: {
            POINT pt;
            if (LOWORD(lp) != HTCLIENT || !GetCursorPos(&pt) || !ScreenToClient(hwnd, &pt)) break;
            int id = snip_core_record_bar(b, g_rec.scale, pt.x, pt.y, NULL);
            SetCursor(LoadCursorW(NULL, id ? IDC_ARROW : IDC_SIZEALL));
            return TRUE;
        }
        case REC_WM_STARTED:
        case REC_WM_AUDIO_LOST:
            if (msg == REC_WM_STARTED) {
                g_rec.started = true;
                g_rec.start = GetTickCount64();
                b->audio = (int)wp;
                b->missing_audio = g_rec.params.audio & ~b->audio;
            } else {
                b->audio = (int)lp;
                b->missing_audio = (int)wp;
                b->audio_lost = true;
            }
            rec_hover(hwnd, 0);
            rec_layout();
            return 0;
        case WM_TIMER:
            if (!g_rec.dialog && wp == TIMER_RECORD) rec_tick();
            return 0;
        case WM_HOTKEY:
            if ((wp == SNIP_REC_PAUSE) == b->live) rec_action((int)wp);
            return 0;
        case WM_MOUSEMOVE:
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP: {
            int id = snip_core_record_bar(b, g_rec.scale, GET_X_LPARAM(lp), GET_Y_LPARAM(lp), NULL);
            rec_hover(hwnd, id);
            if (msg == WM_LBUTTONDOWN) {
                if (!id) SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, GetMessagePos());
                else {
                    b->pressed = id;
                    SetCapture(hwnd);
                    InvalidateRect(hwnd, NULL, FALSE);
                }
            } else if (msg == WM_LBUTTONUP) {
                int pressed = b->pressed;
                if (GetCapture() == hwnd) ReleaseCapture();
                if (id && id == pressed) rec_action(id);
            }
            return 0;
        }
        case WM_EXITSIZEMOVE: {
            RECT r, work = g_rec.work;
            GetWindowRect(hwnd, &r);
            SetWindowPos(hwnd, NULL, fit(r.left, work.left, work.right, r.right - r.left),
                fit(r.top, work.top, work.bottom, r.bottom - r.top), 0, 0, SWP_NOZORDER | SWP_NOSIZE | SWP_NOACTIVATE);
            return 0;
        }
        case WM_CAPTURECHANGED:
            b->pressed = 0;
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        case WM_MOUSELEAVE: rec_hover(hwnd, 0); return 0;
        case WM_CLOSE: rec_action(b->live ? SNIP_REC_STOP : SNIP_REC_CANCEL); return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            int w = snip_core_record_bar(b, g_rec.scale, -1, -1, NULL);
            int h = bar_height();
            size_t size = (size_t)w * h * 4;
            if (size > g_rec.capacity) {
                uint32_t *pixels = realloc(g_rec.pixels, size);
                if (pixels) {
                    g_rec.pixels = pixels;
                    g_rec.capacity = size;
                }
            }
            if (size && size <= g_rec.capacity) {
                snip_core_record_bar(b, g_rec.scale, 0, 0, g_rec.pixels);
                BITMAPINFO bi = {0};
                bi.bmiHeader = (BITMAPINFOHEADER){sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
                SetDIBitsToDevice(dc, 0, 0, w, h, 0, 0, 0, h, g_rec.pixels, &bi, DIB_RGB_COLORS);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void win_record_start(void *ctx, int32_t display_index, snip_rect_t region, bool as_gif) {
    win_context_t *win = ctx;
    if (!win || g_rec.bar_hwnd || display_index < 0 || display_index >= win->captured_count) return;
    win_display_slot_t *slot = &win->slots[display_index];
    RECT area = {region.left, region.top, region.right, region.bottom};
    OffsetRect(&area, slot->monitor_rect.left, slot->monitor_rect.top);
    if (area.right - area.left < 16 || area.bottom - area.top < 16) return;
    snip_settings_t prefs = snip_core_settings();
    MONITORINFO info = { .cbSize = sizeof(info) };
    if (!GetMonitorInfoW(MonitorFromRect(&area, MONITOR_DEFAULTTONEAREST), &info)) return;
    g_rec.monitor = info.rcMonitor;
    g_rec.work = info.rcWork;
    g_rec.scale = slot->scale_factor;
    g_rec.border = prefs.rec_border;
    g_rec.saved_cd = prefs.rec_countdown ? prefs.rec_countdown : 3;
    g_rec.fps_video = prefs.fps;
    g_rec.fps_gif = MINI(50, prefs.fps);
    g_rec.params.options = (RecOptions){prefs.fps, prefs.rec_quality, prefs.rec_kbps};
    int format = as_gif ? 1 : prefs.rec_format;
    g_rec.bar = (snip_record_bar_t){.format=format, .fps=format == 1 ? g_rec.fps_gif : prefs.fps,
        .audio=prefs.rec_audio, .cursor=prefs.rec_cursor, .clicks=prefs.rec_click_fx, .countdown=prefs.rec_countdown};

    static bool registered;
    if (!registered) {
        WNDCLASSEXW wc = { .cbSize=sizeof(wc), .hInstance=win->instance,
            .hCursor=LoadCursorW(NULL, IDC_ARROW), .lpfnWndProc=rec_guide_proc,
            .lpszClassName=L"sniplite_next.rec_guide" };
        RegisterClassExW(&wc);
        wc.lpfnWndProc = rec_bar_proc;
        wc.lpszClassName = L"sniplite_next.rec_bar";
        RegisterClassExW(&wc);
        wc.lpfnWndProc = rec_popup_proc;
        wc.lpszClassName = L"sniplite_next.rec_popup";
        RegisterClassExW(&wc);
        registered = true;
    }
    DWORD ex = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    g_rec.guide_hwnd = CreateWindowExW(ex | WS_EX_LAYERED, L"sniplite_next.rec_guide", L"", WS_POPUP,
        0, 0, 1, 1, NULL, NULL, win->instance, NULL);
    g_rec.bar_hwnd = CreateWindowExW(ex, L"sniplite_next.rec_bar", L"", WS_POPUP,
        0, 0, 1, 1, NULL, NULL, win->instance, NULL);
    g_rec.popup = CreateWindowExW(ex | WS_EX_LAYERED, L"sniplite_next.rec_popup", L"", WS_POPUP,
        0, 0, 1, 1, NULL, NULL, win->instance, NULL);
    if (!g_rec.guide_hwnd || !g_rec.bar_hwnd || !g_rec.popup) {
        win_rec_cleanup();
        return;
    }
    popup_font(false);
    SetLayeredWindowAttributes(g_rec.guide_hwnd, 0, 255, LWA_ALPHA);
    SetLayeredWindowAttributes(g_rec.popup, 0, 255, LWA_ALPHA);
    SetWindowDisplayAffinity(g_rec.bar_hwnd, WDA_EXCLUDEFROMCAPTURE);
    SetWindowDisplayAffinity(g_rec.popup, WDA_EXCLUDEFROMCAPTURE);
    RegisterHotKey(g_rec.bar_hwnd, SNIP_REC_START, MOD_NOREPEAT, VK_RETURN);
    RegisterHotKey(g_rec.bar_hwnd, SNIP_REC_CANCEL, MOD_NOREPEAT, VK_ESCAPE);
    rec_select(area);
}
