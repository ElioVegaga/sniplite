#include "image_edit.h"
#include "image.h"
#include "lang.h"
#include "ocr.h"
#include "overlay.h"
#include "ov_layout.inc"
#include "pin.h"

extern uint8_t O[];
bool ov_begin_ex(int mode);
bool output_image(Img *out);
bool show_overlay(void);
void annos_reset(void);
void canvas_free(void);
void refresh(void);
void pick_clear(void);

uint8_t image_editing;
RECT image_edit_view;
static struct {
    Img work;                 /* committed to a pin or output when confirmed */
    HWND pin;
    HMONITOR monitor;
    int x, y;                 /* source pixel at the top left of the viewport */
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
    int w = m.rcMonitor.right - m.rcMonitor.left, h = m.rcMonitor.bottom - m.rcMonitor.top;
    float scale = dpi_scale_of(E.monitor);
    int inset = MAXI(4, (int)(12 * scale)), bars = MAXI(40, (int)(94 * scale));
    int vw = MINI(E.work.w, m.rcWork.right - m.rcWork.left - 2 * inset);
    int vh = MINI(E.work.h, m.rcWork.bottom - m.rcWork.top - 2 * inset - bars);
    if (vw <= 0 || vh <= 0)
        return false;
    memset(shot, 0, sizeof *shot);
    Tile *tile = &shot->tile[0];
    if (!img_create(&tile->gdi, w, h))
        return false;
    shot->vx = m.rcMonitor.left;
    shot->vy = m.rcMonitor.top;
    shot->vw = w;
    shot->vh = h;
    shot->ntile = 1;
    tile->rc = (RECT){0, 0, w, h};
    tile->scale = scale;
    tile->pitch = w * 4;
    tile->bits = (const uint8_t *)tile->gdi.px;
    int x = m.rcWork.left - shot->vx + (m.rcWork.right - m.rcWork.left - vw) / 2;
    int y = m.rcWork.top - shot->vy + (m.rcWork.bottom - m.rcWork.top - bars - vh) / 2 + bars / 3;
    image_edit_view = (RECT){x, y, x + vw, y + vh};
    draw_view(shot);
    return true;
}

bool image_edit_begin(const uint32_t *pixels, int w, int h, HWND pin, HMONITOR monitor)
{
    if (!pixels || ov_active() || image_editing || !img_create(&E.work, w, h))
        return false;
    memcpy(E.work.px, pixels, (size_t)w * h * 4);
    E.pin = pin;
    E.monitor = monitor;
    image_editing = 1;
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

void image_edit_pan(int direction, int horizontal)
{
    if (!direction || *(int *)(O + OV_DRAG) != DR_NONE || O[OV_TE_ON])
        return;
    int w = image_edit_view.right - image_edit_view.left, h = image_edit_view.bottom - image_edit_view.top;
    int x = CLAMPI(E.x + (horizontal ? direction * MAXI(1, w / 3) : 0), 0, E.work.w - w);
    int y = CLAMPI(E.y + (horizontal ? 0 : direction * MAXI(1, h / 3)), 0, E.work.h - h);
    if (x == E.x && y == E.y)
        return;
    if (*(int *)(O + OV_NANN)) {
        Img page;
        pick_clear();
        if (!output_image(&page)) {
            MessageBeep(MB_ICONWARNING);
            return;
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
        Img work = E.work;
        bool replaced = pin && pin_replace_image(pin, &work);
        store_view(&E.work, visible->px, visible->w, selection);
        img_destroy(visible);
        if (replaced) {
            memset(&E.work, 0, sizeof E.work);
        } else if (!pin_try_add(&E.work, x, y, true)) {
            const Tile *tile = &shot->tile[0];
            store_view(&E.work, tile->gdi.px, tile->gdi.w, tile->rc);
            MessageBeep(MB_ICONWARNING);
            show_overlay();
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
        show_overlay();
        return;
    }
    memcpy(out.px, E.work.px, (size_t)out.w * out.h * 4);
    store_view(&out, visible->px, visible->w, selection);
    img_destroy(visible);
    if (action == ACT_SAVE) {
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
        img_destroy(&out);
        if (ov_active() && session == *(DWORD *)(O + OV_SESSION)) {
            if (saved)
                ov_cancel();
            else
                show_overlay();
        }
        return;
    }
    if (action == ACT_COPY && !capture_copy(*(HWND *)(O + OV_DAEMON), out.px, out.w, out.w, out.h)) {
        img_destroy(&out);
        MessageBeep(MB_ICONWARNING);
        show_overlay();
        return;
    }
    ov_cancel();
    if (action == ACT_COPY)
        capture_copied(out.px, out.w, out.h, x, y);
    if (pin && pin_replace_image(pin, &out))
        return;
    img_destroy(&out);
}

void image_edit_cancel(void)
{
    image_editing = 0;
    img_destroy(&E.work);
    memset(&E, 0, sizeof E);
}
