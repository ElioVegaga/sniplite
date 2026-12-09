/* Pin windows: drag to move, drag a corner or turn the wheel to zoom, Ctrl+wheel for opacity,
 * double-click or Esc to close, right-click for a menu. */
#include "pin.h"
#include "ov_layout.inc"
#include "image.h"
#include "image_edit.h"
#include "lang.h"
#include "ocr.h"
#include "overlay.h"
#include "config.h"
#include "settings.h"
#include <dwmapi.h>
#include <math.h>
#include <windowsx.h>

#define TIMER_LABEL 1
#define TIMER_REST 2 /* refine a shrink and release large staging surfaces when idle */
#define WM_APP_OUTLINE (WM_APP + 7)
enum { CM_COPY = 1, CM_SAVE, CM_EDIT, CM_OCR, CM_RESET, CM_TOP_ALL, CM_TOP, CM_CLOSE, CM_CLOSE_ALL, CM_SETTINGS };

typedef struct Pin {
    HWND hwnd; /* NULL: the window is gone, a save still holds the picture */
    Img img;
    float zoom;
    int alpha; /* percent, 10..100 */
    bool top;  /* initialized from the global setting, then adjustable per pin */
    bool drag;
    int corner; /* EDGE_* pair while resizing, zero while moving */
    float drag_zoom;
    POINT drag_pt, win_pt; /* original window position or fixed opposite corner */
    bool rough;    /* shrunk while the wheel turns: stretched the fast way until it rests */
    bool saving;   /* the save dialog is using this pin's image */
    int wheel[2];  /* unused high-resolution zoom and opacity deltas */
    RECT bounds, view; /* full picture and its last submitted desktop viewport */
    bool presenting;
    WCHAR label[32];
    struct Pin *next;
} Pin;

static struct {
    HINSTANCE inst;
    HWND daemon;
    Pin *list;
    Img frame; /* shared on the UI thread; Windows retains each submitted layer */
    HWND frame_owner; /* idle timer for a large staging surface */
    int count;
    bool top_all; /* the setting: every pin above other windows */
} P;

static void pin_layer(Pin *p)
{
    SetWindowPos(p->hwnd, p->top ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void pin_top_all(bool on)
{
    if (P.top_all == on)
        return;
    P.top_all = on;
    for (Pin *p = P.list; p; p = p->next) {
        p->top = on;
        pin_layer(p);
    }
    image_edit_set_topmost(on);
}

static Pin *pin_of(HWND h) { return (Pin *)GetWindowLongPtrW(h, GWLP_USERDATA); }

static float pin_scale(Pin *p) { return (float)GetDpiForWindow(p->hwnd) / 96.f; }

static int pin_corner(Pin *p, POINT at, RECT r)
{
    int grip = (int)lroundf(8.f * pin_scale(p));
    int gx = MINI(grip, (r.right - r.left) / 3), gy = MINI(grip, (r.bottom - r.top) / 3);
    int x = at.x < r.left + gx ? EDGE_L : at.x >= r.right - gx ? EDGE_R : 0;
    int y = at.y < r.top + gy ? EDGE_T : at.y >= r.bottom - gy ? EDGE_B : 0;
    return x && y ? x | y : 0;
}

static HFONT label_font(float s)
{
    return CreateFontW(-(int)lroundf(12.f * s), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, T(FONT));
}

/* Keep up to 4 MiB for small pins so normal dragging is just a window move.
 * Large pins stage only their visible intersection, even at 16000px zoom. */
static bool large_frame(int w, int h)
{
    return (int64_t)w * h >= 1024 * 1024;
}

static RECT pin_view(RECT bounds)
{
    int w = bounds.right - bounds.left, h = bounds.bottom - bounds.top;
    int sw = GetSystemMetrics(SM_CXVIRTUALSCREEN), sh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (w <= sw && h <= sh && !large_frame(w, h))
        return bounds;
    int x = GetSystemMetrics(SM_XVIRTUALSCREEN), y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    RECT desktop = {x, y, x + sw, y + sh}, view;
    if (IntersectRect(&view, &desktop, &bounds))
        return view;
    return (RECT){bounds.left, bounds.top, bounds.left + 1, bounds.top + 1};
}

static void drop_frame(void)
{
    img_destroy(&P.frame);
    P.frame_owner = NULL;
}

static bool draw_frame(Pin *p, HDC dc, RECT r, bool rough, const WCHAR *label)
{
    int w = r.right - r.left, h = r.bottom - r.top;
    BOOL ok;
    if (w == p->img.w && h == p->img.h) {
        ok = BitBlt(dc, r.left, r.top, w, h, p->img.dc, 0, 0, SRCCOPY);
    } else {
        SetStretchBltMode(dc, w >= p->img.w || rough ? COLORONCOLOR : HALFTONE);
        SetBrushOrgEx(dc, r.left, r.top, NULL);
        ok = StretchBlt(dc, r.left, r.top, w, h, p->img.dc, 0, 0, p->img.w, p->img.h, SRCCOPY);
    }
    if (!ok)
        return false;
    HBRUSH brush = GetStockObject(DC_BRUSH);
    SetDCBrushColor(dc, GetForegroundWindow() == p->hwnd ? RGB(26, 140, 255) : RGB(128, 128, 128));
    FrameRect(dc, &r, brush);
    if (*label) {
        float scale = pin_scale(p);
        int pad = (int)lroundf(6.f * scale);
        HFONT font = label_font(scale);
        HGDIOBJ old = font ? SelectObject(dc, font) : NULL;
        SIZE sz = {0};
        GetTextExtentPoint32W(dc, label, lstrlenW(label), &sz);
        RECT badge = {r.left, r.top, MINI(r.right, r.left + sz.cx + 2 * pad), MINI(r.bottom, r.top + sz.cy + pad)};
        SetDCBrushColor(dc, RGB(32, 32, 32));
        FillRect(dc, &badge, brush);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        DrawTextW(dc, label, -1, &badge, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        if (old)
            SelectObject(dc, old);
        if (font)
            DeleteObject(font);
    }
    return true;
}

static bool present(Pin *p, RECT bounds, bool rough, int alpha, const WCHAR *label)
{
    RECT view = pin_view(bounds);
    SIZE size = {view.right - view.left, view.bottom - view.top};
    if (P.frame.w < size.cx || P.frame.h < size.cy) {
        drop_frame();
        if (!img_create(&P.frame, (size.cx + 63) & ~63, (size.cy + 63) & ~63))
            return false;
    }
    bool large = large_frame(P.frame.w, P.frame.h);
    bool idle = (rough || large) && SetTimer(p->hwnd, TIMER_REST, 120, NULL);
    if (!idle)
        rough = false;
    if (large)
        P.frame_owner = p->hwnd;
    RECT image = bounds;
    OffsetRect(&image, -view.left, -view.top);
    IntersectClipRect(P.frame.dc, 0, 0, size.cx, size.cy);
    bool drawn = draw_frame(p, P.frame.dc, image, rough, label);
    SelectClipRgn(P.frame.dc, NULL);
    if (!drawn) {
        if (large && !idle)
            drop_frame();
        return false;
    }
    POINT at = {view.left, view.top}, src = {0, 0};
    BLENDFUNCTION blend = {AC_SRC_OVER, 0, (BYTE)(alpha * 255 / 100), 0};
    p->presenting = true;
    BOOL ok = UpdateLayeredWindow(p->hwnd, NULL, &at, &size, P.frame.dc, &src, 0, &blend, ULW_ALPHA);
    p->presenting = false;
    if (large && !idle)
        drop_frame();
    if (ok) {
        p->bounds = bounds;
        p->view = view;
        p->rough = rough;
        p->alpha = alpha;
        if (label != p->label)
            lstrcpynW(p->label, label, COUNTOF(p->label));
    }
    return ok != FALSE;
}

static void flash_label(Pin *p, const WCHAR *text)
{
    if (present(p, p->bounds, p->rough, p->alpha, text))
        SetTimer(p->hwnd, TIMER_LABEL, 900, NULL);
}

static void pin_move(Pin *p, int x, int y)
{
    RECT bounds = p->bounds;
    int dx = x - bounds.left, dy = y - bounds.top;
    if (!dx && !dy)
        return;
    OffsetRect(&bounds, dx, dy);
    RECT view = pin_view(bounds), shifted = p->view;
    OffsetRect(&shifted, dx, dy);
    if (!EqualRect(&view, &shifted)) {
        present(p, bounds, p->rough, p->alpha, p->label);
        return;
    }
    p->presenting = true;
    if (SetWindowPos(p->hwnd, NULL, view.left, view.top, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER)) {
        p->bounds = bounds;
        p->view = view;
    }
    p->presenting = false;
}

static void set_zoom(Pin *p, float z, POINT anchor)
{
    float maxz = fminf(16.f, 16000.f / (float)MAXI(p->img.w, p->img.h));
    z = fminf(fmaxf(0.05f, z), maxz);
    RECT wr = p->bounds;
    float fx = (float)(anchor.x - wr.left) / (float)MAXI(1, wr.right - wr.left);
    float fy = (float)(anchor.y - wr.top) / (float)MAXI(1, wr.bottom - wr.top);
    int nw = MAXI(8, (int)lroundf((float)p->img.w * z)), nh = MAXI(8, (int)lroundf((float)p->img.h * z));
    int nx = anchor.x - (int)lroundf(fx * (float)nw), ny = anchor.y - (int)lroundf(fy * (float)nh);
    WCHAR t[16];
    wsprintfW(t, L"%d%%", (int)lroundf(z * 100.f));
    if (present(p, (RECT){nx, ny, nx + nw, ny + nh}, nw < p->img.w, p->alpha, t)) {
        p->zoom = z;
        SetTimer(p->hwnd, TIMER_LABEL, 900, NULL);
    }
}

static void set_alpha(Pin *p, int pct)
{
    pct = CLAMPI(pct, 10, 100);
    WCHAR t[24];
    wsprintfW(t, T(PIN_OPACITY), pct);
    if (present(p, p->bounds, p->rough, pct, t))
        SetTimer(p->hwnd, TIMER_LABEL, 900, NULL);
}

static void pin_copy(Pin *p)
{
    bool copied = clip_put_image(P.daemon, p->img.px, p->img.w, p->img.w, p->img.h);
    flash_label(p, copied ? T(PIN_COPIED) : T(PIN_COPY_FAILED));
}

static void pin_free(Pin *p)
{
    img_destroy(&p->img);
    mem_free(p);
}

static void pin_save(Pin *p)
{
    /* The dialog runs a nested message loop in which this pin may be closed: while a save
     * is under way, WM_NCDESTROY leaves the picture and the Pin to it. */
    if (p->saving)
        return;
    WCHAR path[MAX_PATH * 2];
    RECT r = p->bounds;
    p->saving = true;
    bool named = save_dialog(path, COUNTOF(path), (r.left + r.right) / 2, (r.top + r.bottom) / 2); /* by what lies beneath */
    bool ok = named && image_save(path, p->img.px, p->img.w, p->img.w, p->img.h);
    p->saving = false;
    if (!p->hwnd)
        pin_free(p);
    else if (named)
        flash_label(p, ok ? T(PIN_SAVED) : T(PIN_SAVE_FAILED));
}

static void pin_edit(Pin *p)
{
    if (!p->saving && !p->drag && !ov_active() &&
        !image_edit_begin(p->img.px, p->img.w, p->img.h, p->hwnd, MonitorFromWindow(p->hwnd, MONITOR_DEFAULTTONEAREST)))
        MessageBeep(MB_ICONWARNING);
}

bool pin_replace_image(HWND window, Img *img)
{
    for (Pin *p = P.list; p; p = p->next) {
        if (p->hwnd != window || p->saving || p->img.w != img->w || p->img.h != img->h)
            continue;
        Img old = p->img;
        p->img = *img;
        if (!present(p, p->bounds, p->rough, p->alpha, p->label)) {
            p->img = old;
            return false;
        }
        img_destroy(&old);
        return true;
    }
    return false;
}

bool pin_bounds(HWND window, RECT *bounds)
{
    Pin *p = pin_of(window);
    if (!p)
        return false;
    *bounds = p->bounds;
    return true;
}

void pin_restore(HWND window, HWND behind, int dx, int dy)
{
    Pin *p = pin_of(window);
    if (!p)
        return;
    pin_move(p, p->bounds.left + dx, p->bounds.top + dy);
    if (behind && IsWindow(behind))
        SetWindowPos(window, behind, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE);
    ShowWindow(window, SW_SHOWNOACTIVATE);
}

static void pin_menu(Pin *p, POINT at)
{
    HMENU m = CreatePopupMenu();
    if (!m)
        return;
    AppendMenuW(m, MF_STRING, CM_COPY, T(PM_COPY));
    AppendMenuW(m, MF_STRING | (p->saving ? MF_GRAYED : 0), CM_SAVE, T(PM_SAVE));
    AppendMenuW(m, MF_STRING | (ov_active() || p->saving ? MF_GRAYED : 0), CM_EDIT, T(PM_EDIT));
    if (ocr_there)
        AppendMenuW(m, MF_STRING, CM_OCR, T(PM_OCR));
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING | (p->zoom == 1.f ? MF_GRAYED : 0), CM_RESET, T(PM_RESET));
    AppendMenuW(m, MF_STRING | (P.top_all ? MF_CHECKED : 0), CM_TOP_ALL, T(PM_TOP_ALL));
    AppendMenuW(m, MF_STRING | (p->top ? MF_CHECKED : 0), CM_TOP, T(PM_TOP));
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, CM_CLOSE, T(PM_CLOSE));
    AppendMenuW(m, MF_STRING, CM_CLOSE_ALL, T(M_CLOSE_PINS));
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, CM_SETTINGS, T(M_SETTINGS)); /* a way in that does not need the tray icon */
    HWND h = p->hwnd;
    SetForegroundWindow(h);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, at.x, at.y, 0, h, NULL);
    DestroyMenu(m);
    PostMessageW(h, WM_NULL, 0, 0);
    if (pin_of(h) != p)
        return;
    switch (cmd) {
    case CM_COPY: pin_copy(p); break;
    case CM_SAVE: pin_save(p); break;
    case CM_EDIT: pin_edit(p); break;
    case CM_OCR: { /* the text of the picture as it was pinned, to the clipboard */
        RECT wr = p->bounds;
        ocr_picture(p->img.px, p->img.w, p->img.h, wr, NULL);
        break;
    }
    case CM_RESET: {
        RECT wr = p->bounds;
        POINT tl = {wr.left, wr.top};
        set_zoom(p, 1.f, tl);
        break;
    }
    case CM_TOP_ALL: /* change the default for this and future pins */
        if (!pin_default_top_set(!P.top_all))
            flash_label(p, T(PIN_SAVE_FAILED));
        break;
    case CM_TOP:
        p->top = !p->top;
        pin_layer(p);
        break;
    case CM_CLOSE: DestroyWindow(h); break;
    case CM_CLOSE_ALL: pin_close_all(); break;
    case CM_SETTINGS: settings_open(NULL); break;
    }
}

static LRESULT CALLBACK pin_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_NCCREATE) {
        Pin *np = ((CREATESTRUCTW *)lp)->lpCreateParams;
        np->hwnd = h;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)np);
    }
    Pin *p = pin_of(h);
    if (!p)
        return DefWindowProcW(h, m, wp, lp);
    switch (m) {
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        return editor_hotkey_focus(h, m, wp, lp);
    case WM_NCHITTEST:
        return HTCLIENT;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            POINT at;
            GetCursorPos(&at);
            int corner = p->drag ? p->corner : pin_corner(p, at, p->bounds);
            if (corner) {
                bool diagonal = corner == (EDGE_L | EDGE_T) || corner == (EDGE_R | EDGE_B);
                SetCursor(LoadCursorW(NULL, diagonal ? IDC_SIZENWSE : IDC_SIZENESW));
                return TRUE;
            }
        }
        break;
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mm = (MINMAXINFO *)lp;
        mm->ptMinTrackSize.x = mm->ptMinTrackSize.y = 1;
        mm->ptMaxTrackSize.x = mm->ptMaxTrackSize.y = 32000;
        return 0;
    }
    case WM_SYSCOMMAND: {
        UINT c = (UINT)(wp & 0xFFF0);
        if (c == SC_MAXIMIZE || c == SC_MINIMIZE || c == SC_SIZE || c == SC_RESTORE)
            return 0;
        break;
    }
    case WM_DPICHANGED:
        if (p->label[0])
            PostMessageW(h, WM_APP_OUTLINE, 0, 0);
        return 0; /* keep physical pixel size across monitors */
    case WM_ERASEBKGND:
        return 1;
    case WM_ACTIVATE: /* the outline changes color; posted, as GetForegroundWindow is right only after the activation */
        PostMessageW(h, WM_APP_OUTLINE, 0, 0);
        break;
    case WM_SHOWWINDOW:
        if (!wp && P.frame_owner == h)
            drop_frame();
        break;
    case WM_DISPLAYCHANGE: {
        RECT bounds = p->bounds;
        if (IsRectEmpty(&bounds))
            return 0;
        if (!MonitorFromRect(&bounds, MONITOR_DEFAULTTONULL)) {
            MONITORINFO mi = {sizeof mi};
            if (GetMonitorInfoW(MonitorFromRect(&bounds, MONITOR_DEFAULTTONEAREST), &mi))
                OffsetRect(&bounds, mi.rcWork.left - bounds.left, mi.rcWork.top - bounds.top);
        }
        present(p, bounds, p->rough, p->alpha, p->label);
        return 0;
    }
    case WM_APP_OUTLINE:
        if (IsWindowVisible(h) && !IsRectEmpty(&p->view))
            present(p, p->bounds, p->rough, p->alpha, p->label);
        return 0;
    case WM_WINDOWPOSCHANGED: {
        const WINDOWPOS *pos = (const WINDOWPOS *)lp;
        if (!p->presenting && !(pos->flags & SWP_NOMOVE) && !IsRectEmpty(&p->view))
            pin_move(p, p->bounds.left + pos->x - p->view.left, p->bounds.top + pos->y - p->view.top);
        break;
    }
    case WM_PAINT:
        ValidateRect(h, NULL); /* the system retains the last successful layer */
        return 0;
    case WM_PRINTCLIENT: {
        RECT image = p->bounds;
        OffsetRect(&image, -p->view.left, -p->view.top);
        draw_frame(p, (HDC)wp, image, p->rough, p->label);
        return 0;
    }
    case WM_LBUTTONDOWN:
        SetCapture(h);
        p->drag = true;
        p->drag_pt = (POINT){GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ClientToScreen(h, &p->drag_pt);
        {
            RECT wr = p->bounds;
            p->corner = pin_corner(p, p->drag_pt, wr);
            p->drag_zoom = p->zoom;
            p->win_pt.x = (p->corner & EDGE_L) ? wr.right : wr.left;
            p->win_pt.y = (p->corner & EDGE_T) ? wr.bottom : wr.top;
        }
        return 0;
    case WM_MOUSEMOVE:
    case WM_LBUTTONUP:
        if (p->drag) {
            DWORD pos = GetMessagePos();
            POINT c = {GET_X_LPARAM(pos), GET_Y_LPARAM(pos)};
            int dx = c.x - p->drag_pt.x, dy = c.y - p->drag_pt.y;
            if (p->corner) {
                float w = (float)p->img.w, height = (float)p->img.h;
                /* Project the drag onto the original image diagonal to keep its aspect ratio. */
                if (p->corner & EDGE_L) dx = -dx;
                if (p->corner & EDGE_T) dy = -dy;
                float z = p->drag_zoom + (dx * w + dy * height) / (w * w + height * height);
                if (z != p->zoom)
                    set_zoom(p, z, p->win_pt);
            } else
                pin_move(p, p->win_pt.x + dx, p->win_pt.y + dy);
            if (m == WM_LBUTTONUP) {
                p->drag = false;
                ReleaseCapture();
            }
        }
        return 0;
    case WM_CAPTURECHANGED:
        p->drag = false;
        return 0;
    case WM_LBUTTONDBLCLK:
        DestroyWindow(h);
        return 0;
    case WM_MOUSEWHEEL: {
        bool opacity = (GET_KEYSTATE_WPARAM(wp) & MK_CONTROL) != 0;
        int delta = p->wheel[opacity] + GET_WHEEL_DELTA_WPARAM(wp);
        int steps = delta / WHEEL_DELTA;
        p->wheel[opacity] = delta % WHEEL_DELTA;
        if (!steps)
            return 0;
        if (opacity) {
            set_alpha(p, p->alpha + steps * 10);
        } else {
            POINT c = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            float z = p->zoom, factor = steps > 0 ? 1.1f : 1.f / 1.1f;
            for (int n = CLAMPI(steps, -40, 40); n; n += steps > 0 ? -1 : 1)
                z *= factor;
            if ((p->zoom < 1.f && z > 1.f) || (p->zoom > 1.f && z < 1.f) || fabsf(z - 1.f) < 0.02f)
                z = 1.f; /* always stop at 100% on the way through */
            set_zoom(p, z, c);
        }
        return 0;
    }
    case WM_SYSKEYDOWN:
    case WM_KEYDOWN: {
        bool ctrl = GetKeyState(VK_CONTROL) < 0;
        UINT mods = (ctrl ? MOD_CONTROL : 0) | (GetKeyState(VK_SHIFT) < 0 ? MOD_SHIFT : 0);
        unsigned action = editor_binding((UINT)wp, mods);
        if (wp == VK_ESCAPE)
            DestroyWindow(h);
        else if (wp == VK_SPACE && !ctrl && !(lp & (1u << 30)))
            pin_edit(p);
        else if (action == BK_COPY + 1)
            pin_copy(p);
        else if (action == BK_SAVE + 1)
            pin_save(p);
        else if (m == WM_SYSKEYDOWN)
            return DefWindowProcW(h, m, wp, lp);
        return 0;
    }
    case WM_CONTEXTMENU: {
        POINT at = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (at.x == -1 && at.y == -1) {
            RECT wr;
            GetWindowRect(h, &wr);
            at.x = wr.left;
            at.y = wr.top;
        }
        pin_menu(p, at);
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_LABEL) {
            KillTimer(h, TIMER_LABEL);
            p->label[0] = 0;
            present(p, p->bounds, p->rough, p->alpha, p->label);
        } else if (wp == TIMER_REST) {
            if (p->rough) {
                p->rough = false;
                present(p, p->bounds, false, p->alpha, p->label);
            }
            KillTimer(h, TIMER_REST);
            if (P.frame_owner == h)
                drop_frame();
        }
        return 0;
    case WM_NCDESTROY: {
        editor_hotkey_blur(h);
        RemovePropW(h, L"NonRudeHWND");
        if (image_edit_pin() == h)
            image_edit_pin_destroyed(h);
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        Pin **pp = &P.list;
        while (*pp && *pp != p)
            pp = &(*pp)->next;
        if (*pp) { /* not listed yet = creation failed; pin_add frees it */
            *pp = p->next;
            if (!--P.count || P.frame_owner == h)
                drop_frame();
            p->hwnd = NULL;
            if (!p->saving)
                pin_free(p);
            PostMessageW(P.daemon, WM_APP_CAPTURE_END, 1, 0); /* a once process may quit with its last pin */
        }
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

bool pin_init(HINSTANCE inst, HWND daemon)
{
    P.inst = inst;
    P.daemon = daemon;
    P.top_all = true; /* until the settings say otherwise */
    WNDCLASSW wc = {0};
    /* A separate system shadow can outlive the layered bitmap's old bounds. */
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = pin_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, IDC_SIZEALL);
    wc.lpszClassName = L"sniplite.pin";
    return RegisterClassW(&wc) != 0;
}

bool pin_try_add(Img *img, int x, int y, bool at_cursor)
{
    Pin *p = mem_alloc(sizeof *p);
    if (!p)
        return false;
    p->img = *img;
    p->zoom = 1.f;
    p->alpha = 100;
    p->top = P.top_all;
    int w = p->img.w, h = p->img.h;
    if (at_cursor) {
        POINT c = {0, 0};
        GetCursorPos(&c);
        MONITORINFO mi = {sizeof mi};
        GetMonitorInfoW(MonitorFromPoint(c, MONITOR_DEFAULTTONEAREST), &mi);
        RECT wa = mi.rcWork;
        float fit = fminf(0.9f * (float)(wa.right - wa.left) / (float)w, 0.9f * (float)(wa.bottom - wa.top) / (float)h);
        if (fit < 1.f) {
            p->zoom = fit;
            w = MAXI(8, (int)lroundf((float)w * fit));
            h = MAXI(8, (int)lroundf((float)h * fit));
        }
        x = CLAMPI((int)c.x - w / 2, (int)wa.left, (int)wa.right - w);
        y = CLAMPI((int)c.y - h / 2, (int)wa.top, (int)wa.bottom - h);
    }
    HWND hw = CreateWindowExW((p->top ? WS_EX_TOPMOST : 0) | WS_EX_TOOLWINDOW | WS_EX_LAYERED,
                              L"sniplite.pin", L"sniplite", WS_POPUP, x, y, 1, 1, NULL, NULL, P.inst, p);
    if (!hw || !present(p, (RECT){x, y, x + w, y + h}, false, 100, L"")) {
        if (hw)
            DestroyWindow(hw);
        if (!P.count || P.frame_owner == hw)
            drop_frame();
        mem_free(p);
        return false;
    }
    memset(img, 0, sizeof *img);
    p->next = P.list;
    P.list = p;
    P.count++;
    BOOL still = TRUE;
    DwmSetWindowAttribute(hw, DWMWA_TRANSITIONS_FORCEDISABLED, &still, sizeof still);
    SetPropW(hw, L"NonRudeHWND", (HANDLE)1);
    ShowWindow(hw, SW_SHOWNOACTIVATE);
    SetForegroundWindow(hw);
    return true;
}

bool pin_add(Img *img, int x, int y, bool at_cursor)
{
    if (pin_try_add(img, x, y, at_cursor))
        return true;
    img_destroy(img);
    return false;
}

void pin_also_save(int x, int y) /* pin_add puts the newest first */
{
    const Img *im = &P.list->img;
    also_save(im->px, im->w, im->h, x + im->w / 2, y + im->h / 2);
}

bool pin_any_visible(void)
{
    if (image_edit_pin())
        return true;
    for (Pin *p = P.list; p; p = p->next)
        if (IsWindowVisible(p->hwnd))
            return true;
    return false;
}

void pin_toggle_all(void)
{
    if (pin_any_visible()) {
        if (image_edit_pin()) {
            ov_leave(LEAVE_CLOSE);
            if (image_edit_pin())
                return;
        }
        for (Pin *p = P.list; p; p = p->next)
            ShowWindow(p->hwnd, SW_HIDE);
    } else if (P.list) {
        for (Pin *p = P.list; p; p = p->next)
            ShowWindow(p->hwnd, SW_SHOWNOACTIVATE);
    }
}

void pin_close_all(void)
{
    while (P.list)
        DestroyWindow(P.list->hwnd);
}

int pin_count(void) { return P.count; }
