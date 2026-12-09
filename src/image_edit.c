#include "image_edit.h"
#include "draw.h"
#include "image.h"
#include "lang.h"
#include "ocr.h"
#include "overlay.h"
#include "ov_layout.inc"
#include "pin.h"
#include <dwmapi.h>
#include <windowsx.h>

#ifndef DWMWA_TRANSITIONS_FORCEDISABLED
#define DWMWA_TRANSITIONS_FORCEDISABLED 3
#endif

extern uint8_t O[];
extern const uint32_t *ui_pal;
bool ov_begin_ex(int mode);
bool output_image(Img *out);
bool show_overlay(void);
void annos_reset(void);
void canvas_free(void);
void refresh(void);
void pick_clear(void);
void update_scale(void);
void draw_toolbar(const Surf *s, const RECT *B, const void *v);
void on_mouse_move(POINT p, int repaint);
HCURSOR cursor_for(POINT p);

typedef struct {
    HWND hwnd;
    Img img;
    RECT world_rc;
    RECT screen_rc;
    bool visible;
    bool tracking;
    bool rendered;
} FloatBar;

uint8_t image_editing;
uint8_t image_edit_live;
uint8_t image_edit_topmost;
RECT image_edit_view;
static struct {
    Img work;                 /* committed to a pin or output when confirmed */
    HWND pin;
    HMONITOR monitor;
    int x, y;                 /* source pixel at the top left of the viewport */
    bool pin_hidden;
    bool tracking;
    bool bars_ready;
    FloatBar bars[3];         /* 0: toolbar, 1: property bar, 2: tooltip */
    uint64_t last_tb_key;
    float last_scale;
    const uint32_t *last_pal;
    uint16_t last_style;
    uint8_t last_rows;
    uint32_t last_pb_runs;
    uint32_t last_handles;
    int vx0, vy0;
    POINT drag_pt;
    int drag0_x, drag0_y;
} E;

static void draw_view(Shot *shot)
{
    RECT view = image_edit_view;
    int w = view.right - view.left;
    for (int y = 0; y < view.bottom - view.top; y++)
        memcpy(shot->tile[0].gdi.px + (size_t)(view.top + y) * shot->vw + view.left,
               E.work.px + (size_t)(E.y + y) * E.work.w + E.x, (size_t)w * 4);
}

bool image_edit_shot(Shot *shot)
{
    MONITORINFO m = {sizeof m};
    if (!GetMonitorInfoW(E.monitor, &m))
        return false;
    float scale = dpi_scale_of(E.monitor);
    int inset = MAXI(4, (int)(12 * scale)), bars = MAXI(40, (int)(94 * scale));
    int vx, vy, w, h, vw, vh, x, y;
    if (image_edit_live) {
        int m_w = m.rcWork.right - m.rcWork.left;
        int m_h = m.rcWork.bottom - m.rcWork.top;
        int bt = MAXI(1, (int)(1.5f * scale + 0.5f));
        RECT pr = {0};
        bool has_pr = E.pin && pin_bounds(E.pin, &pr);
        int pr_w = has_pr ? (int)(pr.right - pr.left) : E.work.w;
        int pr_h = has_pr ? (int)(pr.bottom - pr.top) : E.work.h;
        int pin_x, pin_y;
        if ((has_pr && E.work.w == pr_w && E.work.h == pr_h) ||
            (E.work.w <= m_w - 2 * bt && E.work.h <= m_h - 2 * bt)) {
            vw = E.work.w;
            vh = E.work.h;
            pin_x = has_pr ? (int)pr.left + (pr_w - vw) / 2 : m.rcWork.left + (m_w - vw) / 2;
            pin_y = has_pr ? (int)pr.top + (pr_h - vh) / 2 : m.rcWork.top + (m_h - vh) / 2;
        } else {
            vw = MINI(E.work.w, m_w - 2 * inset);
            vh = MINI(E.work.h, m_h - 2 * inset - bars);
            if (vw <= 0 || vh <= 0)
                return false;
            pin_x = has_pr ? (int)pr.left + (pr_w - vw) / 2 : m.rcWork.left + (m_w - vw) / 2;
            pin_y = has_pr ? (int)pr.top + (pr_h - vh) / 2 : m.rcWork.top + (m_h - bars - vh) / 2;
        }
        /* A zoom anchored near one edge can put the logical center far beyond the monitor. */
        if (has_pr && pr_w > m_w)
            pin_x = CLAMPI(pin_x, m.rcWork.left, m.rcWork.right - vw);
        if (has_pr && pr_h > m_h)
            pin_y = CLAMPI(pin_y, m.rcWork.top, m.rcWork.bottom - vh);
        vx = pin_x - bt;
        vy = pin_y - bt;
        w = vw + 2 * bt;
        h = vh + 2 * bt;
        x = bt;
        y = bt;
    } else {
        vx = m.rcMonitor.left;
        vy = m.rcMonitor.top;
        w = m.rcMonitor.right - m.rcMonitor.left;
        h = m.rcMonitor.bottom - m.rcMonitor.top;
        vw = MINI(E.work.w, m.rcWork.right - m.rcWork.left - 2 * inset);
        vh = MINI(E.work.h, m.rcWork.bottom - m.rcWork.top - 2 * inset - bars);
        if (vw <= 0 || vh <= 0)
            return false;
        x = m.rcWork.left - vx + (m.rcWork.right - m.rcWork.left - vw) / 2;
        y = m.rcWork.top - vy + (m.rcWork.bottom - m.rcWork.top - bars - vh) / 2 + bars / 3;
    }
    memset(shot, 0, sizeof *shot);
    Tile *tile = &shot->tile[0];
    if (!img_create(&tile->gdi, w, h))
        return false;
    shot->vx = vx;
    shot->vy = vy;
    shot->vw = w;
    shot->vh = h;
    shot->ntile = 1;
    tile->rc = (RECT){0, 0, w, h};
    tile->scale = scale;
    tile->pitch = w * 4;
    tile->bits = (const uint8_t *)tile->gdi.px;
    E.x = 0;
    E.y = 0;
    E.vx0 = image_edit_live ? vx : 0;
    E.vy0 = image_edit_live ? vy : 0;
    image_edit_view = (RECT){x, y, x + vw, y + vh};
    draw_view(shot);
    if (image_edit_live) {
        HWND hwnd = *(HWND *)(O + OV_HWND_GDI);
        if (hwnd)
            SetPropW(hwnd, L"NonRudeHWND", (HANDLE)1);
    }
    return true;
}

bool image_edit_begin(const uint32_t *pixels, int w, int h, HWND pin, HMONITOR monitor)
{
    if (!pixels || ov_active() || image_editing || !img_create(&E.work, w, h))
        return false;
    memcpy(E.work.px, pixels, (size_t)w * h * 4);
    E.pin = pin;
    E.monitor = monitor;
    image_edit_topmost = (pin && (GetWindowLongW(pin, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0) ? 1 : 0;
    image_editing = 1;
    image_edit_live = pin ? 1 : 0;
    if (ov_begin_ex(0))
        return true;
    image_edit_cancel();
    return false;
}

static void store_view(Img *target, const uint32_t *px, int stride, RECT source)
{
    RECT inside = rect_isect(source, image_edit_view);
    if (rect_empty(&inside))
        return;
    const int width = inside.right - inside.left;
    for (int y = inside.top; y < inside.bottom; y++) {
        uint32_t *dst = target->px + (size_t)(E.y + y - image_edit_view.top) * target->w +
                        E.x + inside.left - image_edit_view.left;
        const uint32_t *src = px + (size_t)(y - source.top) * stride + inside.left - source.left;
        memcpy(dst, src, (size_t)width * 4);
    }
}

bool image_edit_pan(int direction, int horizontal)
{
    int w = image_edit_view.right - image_edit_view.left, h = image_edit_view.bottom - image_edit_view.top;
    if (horizontal ? (E.work.w <= w) : (E.work.h <= h))
        return false;
    if (!direction || *(int *)(O + OV_DRAG) != DR_NONE || O[OV_TE_ON])
        return true;
    int x = CLAMPI(E.x + (horizontal ? direction * MAXI(1, w / 3) : 0), 0, E.work.w - w);
    int y = CLAMPI(E.y + (horizontal ? 0 : direction * MAXI(1, h / 3)), 0, E.work.h - h);
    if (x == E.x && y == E.y)
        return true;
    if (*(int *)(O + OV_NANN)) {
        Img page;
        pick_clear();
        if (!output_image(&page)) {
            MessageBeep(MB_ICONWARNING);
            return true;
        }
        store_view(&E.work, page.px, page.w, *(RECT *)(O + OV_SEL));
        img_destroy(&page);
    }
    ocr_hide();
    annos_reset();
    canvas_free();
    E.x = x;
    E.y = y;
    draw_view((Shot *)(O + OV_SHOT));
    InvalidateRect(*(HWND *)(O + OV_HWND), &image_edit_view, FALSE);
    refresh();
    return true;
}

static void restore_overlay(void)
{
    HWND hwnd = *(HWND *)(O + OV_HWND);
    if (!hwnd || !IsWindowVisible(hwnd)) {
        if (!show_overlay())
            ov_cancel();
    } else {
        refresh();
    }
}

void image_edit_done(int action, Img *visible)
{
    RECT selection = *(RECT *)(O + OV_SEL);
    HWND pin = E.pin;
    const Shot *shot = (const Shot *)(O + OV_SHOT);
    int x = shot->vx + (image_edit_view.left + image_edit_view.right) / 2;
    int y = shot->vy + (image_edit_view.top + image_edit_view.bottom) / 2;
    if (action == ACT_PIN) {
        /* Transfer the work bitmap without allocating a second long image. */
        store_view(&E.work, visible->px, visible->w, selection);
        img_destroy(visible);
        Img work = E.work;
        bool replaced = pin && pin_replace_image(pin, &work);
        if (replaced) {
            memset(&E.work, 0, sizeof E.work);
        } else if (!pin_try_add(&E.work, x, y, true)) {
            const Tile *tile = &shot->tile[0];
            store_view(&E.work, tile->gdi.px, tile->gdi.w, tile->rc);
            MessageBeep(MB_ICONWARNING);
            restore_overlay();
            return;
        } else {
            capture_image_size(work.w, work.h);
            capture_note(END_PIN, NULL, true);
        }
        ov_cancel();
        return;
    }
    Img out;
    if (!img_create(&out, E.work.w, E.work.h)) {
        img_destroy(visible);
        MessageBeep(MB_ICONWARNING);
        restore_overlay();
        return;
    }
    memcpy(out.px, E.work.px, (size_t)out.w * out.h * 4);
    store_view(&out, visible->px, visible->w, selection);
    img_destroy(visible);
    if (action == ACT_SAVE) {
        if (image_edit_live) {
            image_edit_before_hide();
            HWND hwnd = *(HWND *)(O + OV_HWND);
            if (hwnd)
                ShowWindow(hwnd, SW_HIDE);
        }
        WCHAR path[2 * MAX_PATH];
        DWORD session = *(DWORD *)(O + OV_SESSION);
        bool named = save_dialog(path, COUNTOF(path), x, y);
        if (!ov_active() || session != *(DWORD *)(O + OV_SESSION)) {
            img_destroy(&out);
            return;
        }
        bool saved = named && capture_saved(path, out.px, out.w, out.w, out.h);
        if (named && !saved)
            MessageBoxW(NULL, T(OV_SAVE_FAILED), L"sniplite", MB_OK | MB_ICONWARNING | MB_TOPMOST);
        if (!saved || !pin || !pin_replace_image(pin, &out))
            img_destroy(&out);
        if (ov_active() && session == *(DWORD *)(O + OV_SESSION)) {
            if (saved)
                ov_cancel();
            else
                restore_overlay();
        }
        return;
    }
    if (action == ACT_COPY && !capture_copy(*(HWND *)(O + OV_DAEMON), out.px, out.w, out.w, out.h)) {
        img_destroy(&out);
        MessageBeep(MB_ICONWARNING);
        restore_overlay();
        return;
    }
    const uint32_t *copied_px = out.px;
    int copied_w = out.w, copied_h = out.h;
    bool replaced = pin && pin_replace_image(pin, &out);
    ov_cancel();
    if (action == ACT_COPY)
        capture_copied(copied_px, copied_w, copied_h, x, y);
    if (!replaced)
        img_destroy(&out);
}

static void hide_bars(void)
{
    for (int i = 0; i < 3; i++) {
        FloatBar *b = &E.bars[i];
        if (b->hwnd && b->visible)
            ShowWindow(b->hwnd, SW_HIDE);
        b->visible = false;
        b->tracking = false;
        b->rendered = false;
    }
}

static void destroy_bars(void)
{
    for (int i = 0; i < 3; i++) {
        FloatBar *b = &E.bars[i];
        if (b->hwnd) {
            DestroyWindow(b->hwnd);
            b->hwnd = NULL;
        }
        img_destroy(&b->img);
        memset(b, 0, sizeof *b);
    }
    E.bars_ready = false;
}

static void bar_focus_owner(void)
{
    HWND owner = *(HWND *)(O + OV_HWND_GDI);
    if (owner && GetForegroundWindow() != owner)
        SetForegroundWindow(owner);
}

static LRESULT CALLBACK bar_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    int idx = (int)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (idx < 0 || idx >= 3)
        return DefWindowProcW(h, m, wp, lp);
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        FloatBar *b = &E.bars[idx];
        if (b->img.px && b->img.dc)
            BitBlt(dc, 0, 0, b->img.w, b->img.h, b->img.dc, 0, 0, SRCCOPY);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            const Shot *shot = (const Shot *)(O + OV_SHOT);
            POINT cur;
            POINT p = GetCursorPos(&cur) ? (POINT){cur.x - shot->vx, cur.y - shot->vy}
                                         : *(const POINT *)(O + OV_CUR);
            SetCursor(cursor_for(p));
            return TRUE;
        }
        break;
    case WM_MOUSEMOVE: {
        FloatBar *b = &E.bars[idx];
        POINT p = {b->world_rc.left + GET_X_LPARAM(lp), b->world_rc.top + GET_Y_LPARAM(lp)};
        on_mouse_move(p, 1);
        if (image_edit_live && b->hwnd == h && b->visible && !b->tracking) {
            TRACKMOUSEEVENT tme = {sizeof tme, TME_LEAVE, h, 0};
            if (TrackMouseEvent(&tme))
                b->tracking = true;
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        E.bars[idx].tracking = false;
        image_edit_on_leave();
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
    case WM_MBUTTONUP:
    case WM_MOUSEWHEEL: {
        HWND owner = GetWindow(h, GW_OWNER);
        if (!owner || !IsWindowEnabled(owner))
            return 0;
        if (m != WM_MOUSEWHEEL) { /* wheel coordinates are already screen-relative */
            POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            MapWindowPoints(h, owner, &pt, 1);
            lp = MAKELPARAM(pt.x, pt.y);
        }
        if (m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK || m == WM_MBUTTONUP)
            bar_focus_owner();
        return SendMessageW(owner, m, wp, lp);
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

static HWND ensure_bar_hwnd(int idx, HWND owner)
{
    FloatBar *b = &E.bars[idx];
    if (b->hwnd && IsWindow(b->hwnd))
        return b->hwnd;
    HINSTANCE inst = (HINSTANCE)GetWindowLongPtrW(owner, GWLP_HINSTANCE);
    static bool class_ok;
    if (!class_ok) {
        WNDCLASSW wc = {0};
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = bar_proc;
        wc.hInstance = inst;
        wc.lpszClassName = L"sniplite.imgbar";
        if (!RegisterClassW(&wc))
            return NULL;
        class_ok = true;
    }
    DWORD ex = (image_edit_topmost ? WS_EX_TOPMOST : 0) | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE |
               (idx == 2 ? WS_EX_TRANSPARENT : 0);
    HWND hw = CreateWindowExW(ex, L"sniplite.imgbar", L"", WS_POPUP, 0, 0, 1, 1, owner, NULL, inst, NULL);
    if (!hw)
        return NULL;
    SetWindowLongPtrW(hw, GWLP_USERDATA, (LONG_PTR)idx);
    BOOL still = TRUE;
    DwmSetWindowAttribute(hw, DWMWA_TRANSITIONS_FORCEDISABLED, &still, sizeof still);
    b->hwnd = hw;
    return hw;
}

static void render_bar_panel(int idx, RECT world_rc)
{
    int w = world_rc.right - world_rc.left, h = world_rc.bottom - world_rc.top;
    if (w <= 0 || h <= 0)
        return;
    FloatBar *b = &E.bars[idx];
    if (!b->img.px || b->img.w != w || b->img.h != h) {
        img_destroy(&b->img);
        if (!img_create(&b->img, w, h))
            return;
    }
    RECT *tip_rc = (RECT *)(O + OV_VIS + VIS_TIP);
    RECT saved_tip = *tip_rc;
    if (idx < 2)
        *tip_rc = (RECT){0};
    Img *band = (Img *)(O + OV_BAND);
    Img saved_band = *band;
    *band = b->img;
    SetViewportOrgEx(b->img.dc, -world_rc.left, -world_rc.top, NULL);
    Surf s = surf_img(&b->img, world_rc.left, world_rc.top);
    draw_toolbar(&s, &world_rc, O + OV_VIS);
    GdiFlush();
    SetViewportOrgEx(b->img.dc, 0, 0, NULL);
    SelectClipRgn(b->img.dc, NULL);
    *band = saved_band;
    if (idx < 2)
        *tip_rc = saved_tip;
}

void image_edit_cancel(void)
{
    HWND pin = E.pin;
    bool hidden = E.pin_hidden;
    const Shot *shot = (const Shot *)(O + OV_SHOT);
    int dx = (image_edit_live && shot->vw > 0) ? shot->vx - E.vx0 : 0;
    int dy = (image_edit_live && shot->vw > 0) ? shot->vy - E.vy0 : 0;
    destroy_bars();
    if (image_edit_live) {
        HWND hwnd = *(HWND *)(O + OV_HWND_GDI);
        if (hwnd)
            RemovePropW(hwnd, L"NonRudeHWND");
    }
    image_editing = 0;
    image_edit_live = 0;
    image_edit_topmost = 0;
    img_destroy(&E.work);
    memset(&E, 0, sizeof E);
    if (pin && IsWindow(pin)) {
        if (hidden || dx || dy)
            pin_restore(pin, NULL, dx, dy);
    }
}

void image_edit_sync_bars(int show)
{
    if (!image_edit_live)
        return;
    HWND owner = *(HWND *)(O + OV_HWND_GDI);
    const Shot *shot = (const Shot *)(O + OV_SHOT);
    if (!owner || shot->vw <= 0 || shot->vh <= 0)
        return;
    const uint8_t *vis = O + OV_VIS;
    uint64_t tb_key = *(const uint64_t *)(vis + VIS_TB_KEY);
    float scale = *(const float *)(vis + VIS_S);
    const uint32_t *pal = ui_pal;
    uint8_t rows = vis[VIS_BAR_ROWS];
    uint16_t style = *(const uint16_t *)(vis + VIS_STYLE);
    uint32_t pb_runs = *(const uint32_t *)(vis + VIS_PB_RUNS);
    uint32_t handles = *(const uint32_t *)(vis + VIS_HANDLES);
    bool look_changed = !E.bars_ready || tb_key != E.last_tb_key || scale != E.last_scale ||
                        pal != E.last_pal || style != E.last_style || rows != E.last_rows || pb_runs != E.last_pb_runs ||
                        handles != E.last_handles;
    RECT rc[3] = {
        *(const RECT *)(vis + VIS_TB),
        *(const RECT *)(vis + VIS_PB),
        *(const RECT *)(vis + VIS_TIP),
    };
    for (int i = 0; i < 3; i++) {
        FloatBar *b = &E.bars[i];
        if (rect_empty(&rc[i])) {
            if (b->hwnd && b->visible)
                ShowWindow(b->hwnd, SW_HIDE);
            b->visible = false;
            b->tracking = false;
            b->rendered = false;
            continue;
        }
        HWND hw = ensure_bar_hwnd(i, owner);
        if (!hw)
            continue;
        int w = rc[i].right - rc[i].left, h = rc[i].bottom - rc[i].top;
        RECT scr = {shot->vx + rc[i].left, shot->vy + rc[i].top, shot->vx + rc[i].right, shot->vy + rc[i].bottom};
        bool size_changed = !b->img.px || b->img.w != w || b->img.h != h;
        bool need_render = size_changed || look_changed || !b->rendered;
        if (need_render) {
            render_bar_panel(i, rc[i]);
            b->rendered = b->img.px && b->img.w == w && b->img.h == h;
            if (!b->rendered) {
                ShowWindow(hw, SW_HIDE);
                b->visible = false;
                continue;
            }
        }
        b->world_rc = rc[i];
        if (show) {
            bool was_visible = b->visible;
            bool pos_changed = !was_visible || memcmp(&b->screen_rc, &scr, sizeof scr) != 0;
            if (pos_changed) {
                SetWindowPos(hw, NULL, scr.left, scr.top, w, h,
                             SWP_NOACTIVATE | SWP_NOZORDER | (was_visible ? 0 : SWP_SHOWWINDOW));
                b->screen_rc = scr;
                b->visible = true;
            }
            if (need_render || !was_visible) {
                InvalidateRect(hw, NULL, FALSE);
                UpdateWindow(hw);
            }
        }
    }
    E.last_tb_key = tb_key;
    E.last_scale = scale;
    E.last_pal = pal;
    E.last_style = style;
    E.last_rows = rows;
    E.last_pb_runs = pb_runs;
    E.last_handles = handles;
    E.bars_ready = true;
}

void image_edit_mon_rect(RECT *out, int x, int y)
{
    const Shot *shot = (const Shot *)(O + OV_SHOT);
    POINT pt = {shot->vx + x, shot->vy + y};
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {sizeof mi};
    if (GetMonitorInfoW(mon, &mi)) {
        *out = (RECT){
            mi.rcWork.left - shot->vx,
            mi.rcWork.top - shot->vy,
            mi.rcWork.right - shot->vx,
            mi.rcWork.bottom - shot->vy,
        };
    } else {
        *out = (RECT){0, 0, shot->vw, shot->vh};
    }
}

float image_edit_scale(void)
{
    const Shot *shot = (const Shot *)(O + OV_SHOT);
    const RECT *sel = (const RECT *)(O + OV_SEL);
    POINT pt = {
        shot->vx + (sel->left + sel->right) / 2,
        shot->vy + (sel->top + sel->bottom) / 2,
    };
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    float s = dpi_scale_of(mon);
    return s > 0.f ? s : 1.f;
}

void image_edit_after_show(void)
{
    if (!image_edit_live)
        return;
    image_edit_sync_bars(1);
    if (E.pin && !E.pin_hidden && IsWindow(E.pin)) {
        GdiFlush();
        DwmFlush();
        ShowWindow(E.pin, SW_HIDE);
        E.pin_hidden = true;
    }
}

void image_edit_set_topmost(bool on)
{
    if (!image_edit_live)
        return;
    image_edit_topmost = on ? 1 : 0;
    HWND after = on ? HWND_TOPMOST : HWND_NOTOPMOST;
    HWND hwnd = *(HWND *)(O + OV_HWND_GDI);
    if (hwnd)
        SetWindowPos(hwnd, after, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    for (int i = 0; i < 3; i++) {
        if (E.bars[i].hwnd && IsWindow(E.bars[i].hwnd))
            SetWindowPos(E.bars[i].hwnd, after, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

void image_edit_before_hide(void)
{
    if (!image_edit_live)
        return;
    hide_bars();
    if (!E.pin || !E.pin_hidden || !IsWindow(E.pin))
        return;
    const Shot *shot = (const Shot *)(O + OV_SHOT);
    int dx = shot->vx - E.vx0, dy = shot->vy - E.vy0;
    HWND ov = *(HWND *)(O + OV_HWND_GDI);
    bool had_fg = ov && GetForegroundWindow() == ov;
    pin_restore(E.pin, ov, dx, dy);
    DwmFlush();
    if (had_fg)
        SetForegroundWindow(E.pin);
    E.pin_hidden = false;
    E.vx0 = shot->vx;
    E.vy0 = shot->vy;
}

void image_edit_drag_begin(POINT p)
{
    const Shot *shot = (const Shot *)(O + OV_SHOT);
    E.drag_pt = (POINT){shot->vx + p.x, shot->vy + p.y};
    ocr_hide();
    E.drag0_x = shot->vx;
    E.drag0_y = shot->vy;
}

void image_edit_drag_move(void)
{
    /* A moving window also moves its client origin. Use the screen position
     * recorded with the message, including the final button release. */
    DWORD pos = GetMessagePos();
    Shot *shot = (Shot *)(O + OV_SHOT);
    int nx = E.drag0_x + GET_X_LPARAM(pos) - E.drag_pt.x;
    int ny = E.drag0_y + GET_Y_LPARAM(pos) - E.drag_pt.y;
    if (nx == shot->vx && ny == shot->vy)
        return;
    shot->vx = nx;
    shot->vy = ny;
    HWND hwnd = *(HWND *)(O + OV_HWND_GDI);
    if (hwnd)
        SetWindowPos(hwnd, NULL, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    update_scale();
}

void image_edit_drag_cancel(void)
{
    Shot *shot = (Shot *)(O + OV_SHOT);
    if (shot->vx == E.drag0_x && shot->vy == E.drag0_y)
        return;
    shot->vx = E.drag0_x;
    shot->vy = E.drag0_y;
    HWND hwnd = *(HWND *)(O + OV_HWND_GDI);
    if (hwnd)
        SetWindowPos(hwnd, NULL, E.drag0_x, E.drag0_y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    update_scale();
}

void image_edit_track_leave(void)
{
    if (!image_edit_live || E.tracking)
        return;
    HWND hwnd = *(HWND *)(O + OV_HWND_GDI);
    if (!hwnd)
        return;
    TRACKMOUSEEVENT tme = {sizeof tme, TME_LEAVE, hwnd, 0};
    if (TrackMouseEvent(&tme))
        E.tracking = true;
}

void image_edit_on_leave(void)
{
    E.tracking = false;
    if (!image_edit_live)
        return;
    POINT cur;
    if (GetCursorPos(&cur)) {
        HWND under = WindowFromPoint(cur);
        if (under && (under == E.bars[0].hwnd || under == E.bars[1].hwnd || under == *(HWND *)(O + OV_HWND_GDI)))
            return;
    }
    int *hover = (int *)(O + OV_HOVER);
    int *tip = (int *)(O + OV_TIP);
    if (*hover || *tip) {
        *hover = 0;
        *tip = 0;
        HWND hwnd = *(HWND *)(O + OV_HWND);
        if (hwnd)
            KillTimer(hwnd, TIMER_TIP);
        refresh();
    }
}

HWND image_edit_pin(void)
{
    return image_edit_live ? E.pin : NULL;
}

void image_edit_pin_destroyed(HWND pin)
{
    if (E.pin == pin) {
        E.pin = NULL;
        E.pin_hidden = false;
        ov_cancel();
    }
}
