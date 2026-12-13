/*
 * win_record_ui.c
 *
 * Native window host for the shared recording toolbar. A dedicated worker owns
 * the capture device and finalizes the file before the save dialog can open.
 */

#include "win_media.h"
#include <commdlg.h>
#include <windowsx.h>

typedef struct {
    HWND guide_hwnd, bar_hwnd;
    HANDLE stop, pause, changed, worker;
    RecParams params;
    snip_record_bar_t bar;
    float scale;
    LONG cursor, mute;
    int pressed;
    ULONGLONG start, paused_at, delay;
    bool discard, started, dialog;
    HRESULT result;
} win_rec_state_t;

static win_rec_state_t g_rec;

static void win_rec_cleanup(void) {
    if (g_rec.worker) CloseHandle(g_rec.worker);
    if (g_rec.stop) CloseHandle(g_rec.stop);
    if (g_rec.pause) CloseHandle(g_rec.pause);
    if (g_rec.changed) CloseHandle(g_rec.changed);
    if (g_rec.guide_hwnd) DestroyWindow(g_rec.guide_hwnd);
    if (g_rec.bar_hwnd) DestroyWindow(g_rec.bar_hwnd);
    g_rec = (win_rec_state_t){0};
}

/* Click-through red border window marking the active recording region. */
static LRESULT CALLBACK rec_guide_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        HBRUSH key = CreateSolidBrush(RGB(255, 0, 255));
        FillRect(dc, &rc, key);
        DeleteObject(key);
        HPEN pen = CreatePen(PS_SOLID, 2, RGB(229, 57, 53));
        HGDIOBJ old_p = SelectObject(dc, pen);
        HGDIOBJ old_b = SelectObject(dc, GetStockObject(NULL_BRUSH));
        Rectangle(dc, 0, 0, rc.right, rc.bottom);
        SelectObject(dc, old_b);
        SelectObject(dc, old_p);
        DeleteObject(pen);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

static const WCHAR *rec_ext(void) {
    return g_rec.bar.format == 1 ? L"gif" : g_rec.bar.format == 2 ? L"wmv" : L"mp4";
}

static void rec_layout(void) {
    snip_record_bar_t *b = &g_rec.bar;
    RECT area = g_rec.params.region;
    MONITORINFO info = { .cbSize = sizeof(info) };
    GetMonitorInfoW(MonitorFromRect(&area, MONITOR_DEFAULTTONEAREST), &info);
    RECT work = info.rcWork;
    float s = g_rec.scale;
    int w = snip_core_record_bar(b, s, -1, -1, NULL);
    int h = lroundf(s * 30) + 2 * lroundf(s * 4);
    int x = area.right - w, y = area.bottom + lroundf(6 * s);
    if (y + h > work.bottom) y = area.top - h - lroundf(6 * s);
    if (y < work.top) {
        x = work.right - w - 14;
        y = work.bottom - h - 14;
    }
    x = CLAMPI(x, work.left, MAXI(work.left, work.right - w));
    y = CLAMPI(y, work.top, MAXI(work.top, work.bottom - h));
    SetWindowPos(g_rec.bar_hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
    InvalidateRect(g_rec.bar_hwnd, NULL, FALSE);
}

static DWORD WINAPI record_worker(void *unused) {
    (void)unused;
    HRESULT close_hr = S_OK;
    HRESULT hr = rec_session_run(&g_rec.params, g_rec.stop, g_rec.pause, g_rec.changed,
                                 0, g_rec.bar_hwnd, NULL, NULL, &close_hr);
    g_rec.result = FAILED(hr) ? hr : close_hr;
    return 0;
}

/* Reserve a private temporary name. Never pass a user's existing file to an
 * encoder that may be interrupted before it writes the container index. */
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
    p->format = b->format == 1 ? REC_FORMAT_GIF : b->format == 2 ? REC_FORMAT_WMV : REC_FORMAT_MP4;
    p->region = rec_format_region(p->region, p->format);
    b->width = p->region.right - p->region.left;
    b->height = p->region.bottom - p->region.top;
    p->options.fps = b->fps;
    p->audio = b->format == 0 ? b->audio : 0;
    b->audio = p->audio;
    p->click_fx = b->clicks;
    p->cursor = &g_rec.cursor;
    p->mute = &g_rec.mute;
    g_rec.cursor = b->cursor;
    g_rec.stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    g_rec.pause = CreateEventW(NULL, TRUE, FALSE, NULL);
    g_rec.changed = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (g_rec.stop && g_rec.pause && g_rec.changed)
        g_rec.worker = CreateThread(NULL, 0, record_worker, NULL, 0, NULL);
    if (!g_rec.worker) {
        DeleteFileW(p->path);
        return false;
    }
    b->live = true;
    b->hover = 0;
    g_rec.delay = 0;
    g_rec.start = GetTickCount64();
    rec_layout();
    return true;
}

static void rec_finish(bool discard) {
    if (!g_rec.worker || g_rec.bar.finishing) return;
    g_rec.discard = discard;
    g_rec.bar.finishing = true;
    SetEvent(g_rec.stop);
    SetEvent(g_rec.changed);
    InvalidateRect(g_rec.bar_hwnd, NULL, FALSE);
}

static void record_save(void) {
    g_rec.dialog = true;
    KillTimer(g_rec.bar_hwnd, 2);
    ShowWindow(g_rec.guide_hwnd, SW_HIDE);
    ShowWindow(g_rec.bar_hwnd, SW_HIDE);
    WCHAR path[MAX_PATH], folder[MAX_PATH];
    const WCHAR *temp = g_rec.params.path;
    wsprintfW(path, L"sniplite-rec.%s", rec_ext());
    OPENFILENAMEW ofn = { .lStructSize = sizeof(ofn), .lpstrFile = path, .nMaxFile = MAX_PATH,
        .lpstrDefExt = rec_ext(), .Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR };
    ofn.lpstrFilter = g_rec.bar.format == 1 ? L"GIF\0*.gif\0" : g_rec.bar.format == 2 ?
                      L"WMV\0*.wmv\0" : L"MP4\0*.mp4\0";
    if (MultiByteToWideChar(CP_UTF8, 0, snip_core_output_dir(true), -1, folder, MAX_PATH) > 1)
        ofn.lpstrInitialDir = folder;

    win_label_t text;
    if (g_rec.discard) {
        DeleteFileW(temp);
    } else if (FAILED(g_rec.result)) {
        WIN32_FILE_ATTRIBUTE_DATA attr;
        if (GetFileAttributesExW(temp, GetFileExInfoStandard, &attr) && (attr.nFileSizeHigh || attr.nFileSizeLow)) {
            MessageBoxW(NULL, temp, win_label(text, "Recording failed. Temporary file retained"), MB_ICONWARNING);
        } else {
            DeleteFileW(temp);
            MessageBoxW(NULL, win_label(text, "Recording failed. Check the encoder or choose another format."), L"sniplite", MB_ICONERROR);
        }
    } else if (GetSaveFileNameW(&ofn)) {
        if (!MoveFileExW(temp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH))
            MessageBoxW(NULL, temp, win_label(text, "Save failed. Temporary file retained"), MB_ICONWARNING);
    } else if (CommDlgExtendedError()) {
        MessageBoxW(NULL, temp, win_label(text, "Save dialog unavailable"), MB_ICONWARNING);
    } else {
        DeleteFileW(temp);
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
    InvalidateRect(g_rec.bar_hwnd, NULL, FALSE);
}

void win_record_shutdown(void) {
    if (!g_rec.bar_hwnd) return;
    if (g_rec.worker) {
        rec_finish(false);
        WaitForSingleObject(g_rec.worker, INFINITE);
        record_save();
    } else win_rec_cleanup();
}

static void rec_action(int id) {
    snip_record_bar_t *b = &g_rec.bar;
    if (b->finishing || g_rec.dialog) return;
    if (g_rec.delay && id != SNIP_REC_CANCEL) return;
    snip_core_record_event((uint32_t)id);
    switch (id) {
        case SNIP_REC_FORMAT:
            b->format = b->format == 0 ? 2 : b->format == 2 ? 1 : 0;
            if (b->format == 1 && b->fps > 50) b->fps = 50;
            rec_layout();
            break;
        case SNIP_REC_FPS: {
            const int rates[] = {10, 15, 24, 25, 30, 50, 60};
            int i = 0;
            while (i < 7 && rates[i] <= b->fps) i++;
            b->fps = rates[i % (b->format == 1 ? 6 : 7)];
            break;
        }
        case SNIP_REC_AUDIO: b->audio = (b->audio + 1) % 4; break;
        case SNIP_REC_CLICK: if (b->cursor) b->clicks = !b->clicks; break;
        case SNIP_REC_TIMER: b->countdown = b->countdown ? 0 : 3; break;
        case SNIP_REC_CURSOR:
            b->cursor = !b->cursor;
            InterlockedExchange(&g_rec.cursor, b->cursor);
            break;
        case SNIP_REC_MUTE:
            b->muted = !b->muted;
            InterlockedExchange(&g_rec.mute, b->muted);
            break;
        case SNIP_REC_START:
            if (b->countdown) g_rec.delay = GetTickCount64() + b->countdown * 1000;
            else if (!record_begin()) {
                win_rec_cleanup();
                win_label_t text;
                MessageBoxW(NULL, win_label(text, "Cannot create recording file."), L"sniplite", MB_ICONERROR);
                return;
            }
            break;
        case SNIP_REC_CANCEL: win_rec_cleanup(); return;
        case SNIP_REC_PAUSE: win_record_command(false); break;
        case SNIP_REC_DISCARD: rec_finish(true); break;
        case SNIP_REC_STOP: rec_finish(false); break;
    }
    InvalidateRect(g_rec.bar_hwnd, NULL, FALSE);
}

static LRESULT CALLBACK rec_bar_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    snip_record_bar_t *b = &g_rec.bar;
    switch (msg) {
        case WM_SETCURSOR: {
            POINT pt;
            if (LOWORD(lp) != HTCLIENT || !GetCursorPos(&pt) || !ScreenToClient(hwnd, &pt)) break;
            /* Only the gap and caption start the bar's native move loop.
             * The click-through recording border is not a resize handle. */
            int id = snip_core_record_bar(b, g_rec.scale, pt.x, pt.y, NULL);
            SetCursor(LoadCursorW(NULL, id ? IDC_ARROW : IDC_SIZEALL));
            return TRUE;
        }
        case REC_WM_STARTED:
            g_rec.started = true;
            g_rec.start = GetTickCount64();
            b->audio = (int)wp;
            rec_layout();
            return 0;
        case REC_WM_AUDIO_LOST:
            b->audio = (int)lp;
            rec_layout();
            return 0;
        case WM_TIMER: {
            if (g_rec.dialog) return 0;
            ULONGLONG now = GetTickCount64();
            if (g_rec.delay) {
                b->countdown = now >= g_rec.delay ? 0 : (int)((g_rec.delay - now + 999) / 1000);
                if (!b->countdown) {
                    g_rec.delay = 0;
                    rec_action(SNIP_REC_START);
                } else InvalidateRect(hwnd, NULL, FALSE);
            } else if (g_rec.worker && WaitForSingleObject(g_rec.worker, 0) == WAIT_OBJECT_0) {
                record_save();
            } else if (g_rec.started && !b->paused && !b->finishing) {
                int sec = (int)((now - g_rec.start) / 1000);
                if (b->seconds != sec) {
                    b->seconds = sec;
                    InvalidateRect(hwnd, NULL, FALSE);
                }
            }
            return 0;
        }
        case WM_MOUSEMOVE:
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP: {
            int id = snip_core_record_bar(b, g_rec.scale, GET_X_LPARAM(lp), GET_Y_LPARAM(lp), NULL);
            if (msg == WM_LBUTTONDOWN) {
                if (!id) {
                    ReleaseCapture();
                    SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                } else {
                    g_rec.pressed = id;
                    SetCapture(hwnd);
                }
            } else if (msg == WM_LBUTTONUP) {
                int pressed = g_rec.pressed;
                g_rec.pressed = 0;
                ReleaseCapture();
                if (id && id == pressed) rec_action(id);
            } else if (b->hover != id) {
                b->hover = id;
                TRACKMOUSEEVENT tracking = {sizeof(tracking), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tracking);
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            b->hover = 0;
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        case WM_CLOSE:
            rec_action(b->live ? SNIP_REC_STOP : SNIP_REC_CANCEL);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            int w = snip_core_record_bar(b, g_rec.scale, -1, -1, NULL);
            int h = lroundf(g_rec.scale * 30) + 2 * lroundf(g_rec.scale * 4);
            uint32_t *pixels = malloc((size_t)w * h * 4);
            if (pixels) {
                snip_core_record_bar(b, g_rec.scale, 0, 0, pixels);
                BITMAPINFO bi = {0};
                bi.bmiHeader = (BITMAPINFOHEADER){sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
                SetDIBitsToDevice(dc, 0, 0, w, h, 0, 0, 0, h, pixels, &bi, DIB_RGB_COLORS);
                free(pixels);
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
    int w = area.right - area.left, h = area.bottom - area.top;
    if (w < 16 || h < 16) return;
    snip_settings_t prefs = snip_core_settings();
    g_rec.scale = slot->scale_factor;
    g_rec.params.region = area;
    g_rec.params.options = (RecOptions){prefs.fps, prefs.rec_quality, prefs.rec_kbps};
    g_rec.bar = (snip_record_bar_t){.width=w, .height=h, .format=as_gif ? 1 : prefs.rec_format,
        .fps=as_gif ? MINI(50, prefs.fps) : prefs.fps, .audio=prefs.rec_audio,
        .cursor=prefs.rec_cursor, .clicks=prefs.rec_click_fx, .countdown=prefs.rec_countdown};

    static bool registered;
    if (!registered) {
        WNDCLASSEXW wc = { .cbSize=sizeof(wc), .hInstance=win->instance,
            .hCursor=LoadCursorW(NULL, IDC_ARROW), .lpfnWndProc=rec_guide_proc,
            .lpszClassName=L"sniplite_next.rec_guide" };
        RegisterClassExW(&wc);
        wc.lpfnWndProc = rec_bar_proc;
        wc.lpszClassName = L"sniplite_next.rec_bar";
        RegisterClassExW(&wc);
        registered = true;
    }
    DWORD ex = WS_EX_TOPMOST | WS_EX_TOOLWINDOW;
    g_rec.guide_hwnd = CreateWindowExW(ex | WS_EX_LAYERED | WS_EX_TRANSPARENT,
        L"sniplite_next.rec_guide", L"", WS_POPUP, area.left-2, area.top-2, w+4, h+4,
        NULL, NULL, win->instance, NULL);
    g_rec.bar_hwnd = CreateWindowExW(ex, L"sniplite_next.rec_bar", L"", WS_POPUP,
        0, 0, 1, 1, NULL, NULL, win->instance, NULL);
    if (!g_rec.guide_hwnd || !g_rec.bar_hwnd) {
        win_rec_cleanup();
        return;
    }
    SetLayeredWindowAttributes(g_rec.guide_hwnd, RGB(255, 0, 255), 255, LWA_COLORKEY);
    SetWindowDisplayAffinity(g_rec.bar_hwnd, WDA_EXCLUDEFROMCAPTURE);
    rec_layout();
    if (prefs.rec_border) ShowWindow(g_rec.guide_hwnd, SW_SHOWNA);
    ShowWindow(g_rec.bar_hwnd, SW_SHOWNA);
    SetTimer(g_rec.bar_hwnd, 2, 100, NULL);
}
