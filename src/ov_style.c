/* Fill styles and drawing colors. Capture, rendering and undo still use the
 * overlay's annotations; screen sampling reads the frozen shot, never the UI. */
#include "ov_style.h"
#include "shot.h"
#include "lang.h"
#include <commdlg.h>
#include <xmmintrin.h>

extern unsigned char O[OV_BYTES];
extern uint32_t kColors[9];
extern const uint32_t *ui_pal;
extern bool anno_copy(OvAnno *dst, const OvAnno *src);
extern bool op_push(int kind, int index, OvAnno *old);
extern int prop_tool(void);
extern void pick_style(int size_idx, int color_idx);

static unsigned color_revision;
static COLORREF custom_colors[16];

static int get_int(int at) { int v; memcpy(&v, O + at, sizeof v); return v; }
static void put_int(int at, int v) { memcpy(O + at, &v, sizeof v); }
static HWND owner(void) { HWND h; memcpy(&h, O + OV_HWND, sizeof h); return h; }
static int floor_int(float x) { int n = (int)x; return n - (n > x); }

static OvAnno *picked(void)
{
    int index = get_int(OV_PICK);
    OvAnno *ann;
    memcpy(&ann, O + OV_ANN, sizeof ann);
    return index >= 0 && index < get_int(OV_NANN) ? ann + index : NULL;
}

static bool is_shape(const OvAnno *a) { return a && (a->tool == T_RECT || a->tool == T_ELLIPSE); }

static int fill_style(void)
{
    const OvAnno *a = picked();
    return is_shape(a) ? a->fill : get_int(OV_FILL);
}

void ov_style_begin(OvAnno *a)
{
    if (is_shape(a)) a->fill = get_int(OV_FILL);
}

static uint32_t current_color(void)
{
    if (O[OV_TE_ON]) return (uint32_t)get_int(OV_TE_COLOR);
    const OvAnno *a = picked();
    return a ? a->color : kColors[CLAMPI(get_int(OV_COLOR_IDX), 0, 8)];
}

static void apply_color(uint32_t color)
{
    kColors[8] = color & 0xFFFFFF;
    ++color_revision;
    put_int(OV_COLOR_IDX, 8);
    if (O[OV_TE_ON]) {
        put_int(OV_TE_COLOR, (int)kColors[8]);
        put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
    } else {
        pick_style(-1, 8);
    }
}

bool ov_style_command(int id)
{
    if (id == B_CUSTOM) {
        HMODULE dll = LoadLibraryW(L"comdlg32.dll");
        if (!dll) return true;
        BOOL (WINAPI *choose)(LPCHOOSECOLORW) = (void *)GetProcAddress(dll, "ChooseColorW");
        uint32_t c = current_color();
        CHOOSECOLORW cc = {0};
        cc.lStructSize = sizeof cc;
        cc.hwndOwner = owner();
        cc.rgbResult = RGB((c >> 16) & 255, (c >> 8) & 255, c & 255);
        cc.lpCustColors = custom_colors;
        cc.Flags = CC_FULLOPEN | CC_RGBINIT;
        if (choose && choose(&cc))
            apply_color((GetRValue(cc.rgbResult) << 16) | (GetGValue(cc.rgbResult) << 8) | GetBValue(cc.rgbResult));
        FreeLibrary(dll);
        return true;
    }
    if (id == B_SAMPLE) {
        O[OV_STYLE_PICK] = !O[OV_STYLE_PICK];
        O[OV_STYLE_SKIP] = 0;
        put_int(OV_HOVER, 0);
        put_int(OV_TIP, 0);
        return true;
    }
    if (id == B_FILL || id == B_FILL + 1) {
        if (prop_tool() != T_RECT && prop_tool() != T_ELLIPSE) return true;
        int fill = id - B_FILL;
        OvAnno *a = picked();
        if (is_shape(a) && a->fill != fill) {
            OvAnno old = {0};
            if (!anno_copy(&old, a) || !op_push(OP_EDIT, get_int(OV_PICK), &old)) return true;
            a->fill = fill;
            put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
        }
        put_int(OV_FILL, fill);
        return true;
    }
    return false;
}

void ov_style_sample(POINT p)
{
    const Shot *shot = (const Shot *)(O + OV_SHOT);
    /* A virtual desktop can contain gaps between monitors. They have no color. */
    for (int i = 0; i < shot->ntile; ++i) {
        if (shot->tile[i].bits && rect_has(&shot->tile[i].rc, p.x, p.y)) {
            apply_color(shot_pixel(shot, p.x, p.y));
            O[OV_STYLE_PICK] = 0;
            O[OV_STYLE_SKIP] = 1;
            return;
        }
    }
}

uint64_t ov_style_key(void)
{
    /* Bits 0..38 belong to place_toolbar. High bits track style changes too. */
    return ((uint64_t)(fill_style() != 0) << 39) | ((uint64_t)(O[OV_STYLE_PICK] != 0) << 40) |
           ((uint64_t)(color_revision & 0xFFFF) << 41);
}

bool ov_style_active(int id)
{
    if (id == B_CUSTOM) return current_color() == kColors[8];
    if (id == B_FILL || id == B_FILL + 1) return fill_style() == id - B_FILL;
    return id == B_SAMPLE && O[OV_STYLE_PICK];
}

const WCHAR *ov_style_tip(int id)
{
    switch (id) {
    case B_CUSTOM: return T(COLOR_CUSTOM);
    case B_SAMPLE: return T(COLOR_SAMPLE);
    case B_FILL: return T(SHAPE_OUTLINE);
    case B_FILL + 1: return T(SHAPE_FILL);
    default: return L"";
    }
}

bool ov_style_button(const Surf *s, int id, const RECT *button)
{
    if (id != B_SAMPLE && id != B_CUSTOM && id != B_FILL && id != B_FILL + 1) return false;
    RECT r = *button;
    int pad = MAXI(3, (r.right - r.left) / 4);
    r = rect_inflate(r, -pad);
    uint32_t color = ui_pal[ov_style_active(id) ? P_ICON_ON : P_ICON];
    if (id == B_CUSTOM) {
        d_fill(s, r, kColors[8]);
        d_frame(s, r, 1, ui_pal[P_SWATCH]);
        float x = (r.left + r.right) * .5f, y = (r.top + r.bottom) * .5f;
        uint32_t ink = ((kColors[8] >> 16 & 255) * 3 + (kColors[8] >> 8 & 255) * 6 + (kColors[8] & 255)) > 1275 ? 0 : 0xFFFFFF;
        float arm = (r.right - r.left) * .25f;
        d_line(s, x - arm, y, x + arm, y, 1.5f, ink, 255);
        d_line(s, x, y - arm, x, y + arm, 1.5f, ink, 255);
        return true;
    }
    if (id == B_SAMPLE) {
        float x = (float)r.left, y = (float)r.top, u = (r.right - r.left) / 12.f;
        d_line(s, x + u, y + 11*u, x + 9*u, y + 3*u, 2*u, color, 255);
        d_line(s, x + 6*u, y + 2*u, x + 11*u, y + 7*u, 2*u, color, 255);
        d_disc(s, x + 10*u, y + 2*u, 2*u, color, 255);
        return true;
    }
    if (prop_tool() == T_ELLIPSE) {
        if (id == B_FILL + 1) {
            POINT pt[2] = {{r.left, r.top}, {r.right - 1, r.bottom - 1}};
            OvAnno a = {.tool = T_ELLIPSE, .color = color, .pt = pt, .npt = 2, .fill = 1};
            ov_style_ellipse(&a, s);
        } else {
            d_ellipse(s, (r.left + r.right)*.5f, (r.top + r.bottom)*.5f,
                      (r.right - r.left)*.5f - 1, (r.bottom - r.top)*.5f - 1, 2, color, 255);
        }
    } else if (id == B_FILL + 1) {
        d_fill(s, r, color);
    } else {
        d_frame(s, r, 2, color);
    }
    return true;
}

/* Four vertical samples give a smooth boundary, with solid spans in between.
 * sqrtss is available on every x64 CPU and needs no C runtime. */
void ov_style_ellipse(const OvAnno *a, const Surf *s)
{
    if (a->npt < 2) return;
    RECT r = rect_corners(a->pt[0], a->pt[a->npt - 1]);
    RECT clip = rect_isect(r, s->clip);
    if (rect_empty(&clip)) return;
    float rx = (r.right - r.left)*.5f, ry = (r.bottom - r.top)*.5f;
    float cx = (r.left + r.right)*.5f, cy = (r.top + r.bottom)*.5f;
    for (int y = clip.top; y < clip.bottom; ++y) {
        float spans[4], narrow = rx, wide = 0;
        for (int i = 0; i < 4; ++i) {
            float v = (y + (i + .5f)*.25f - cy) / ry;
            float w = MAXI(0.f, 1.f - v*v);
            spans[i] = rx * _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(w)));
            narrow = MINI(narrow, spans[i]);
            wide = MAXI(wide, spans[i]);
        }
        int left = MAXI(clip.left, floor_int(cx - wide));
        int right = MINI(clip.right, (int)(cx + wide) + 1);
        int inner_l = CLAMPI((int)(cx - narrow) + 1, left, right);
        int inner_r = CLAMPI((int)(cx + narrow), inner_l, right);
        RECT span = {inner_l, y, inner_r, y + 1};
        d_fill(s, span, a->color);
        for (int x = left; x < right; ++x) {
            if (x == inner_l && inner_r > inner_l) { x = inner_r - 1; continue; }
            float coverage = 0;
            for (int i = 0; i < 4; ++i)
                coverage += MAXI(0.f, MINI((float)x + 1, cx + spans[i]) - MAXI((float)x, cx - spans[i]));
            int alpha = CLAMPI((int)(coverage * 63.75f + .5f), 0, 255);
            if (alpha) {
                RECT pixel = {x, y, x + 1, y + 1};
                d_fill_alpha(s, pixel, a->color, alpha);
            }
        }
    }
}

bool ov_style_hit(const OvAnno *a, POINT p, int margin)
{
    if (!is_shape(a) || a->npt < 2) return false;
    RECT r = rect_corners(a->pt[0], a->pt[a->npt - 1]);
    RECT outer = rect_inflate(r, margin);
    if (!rect_has(&outer, p.x, p.y)) return false;
    if (a->tool == T_RECT) return true;
    float rx = (r.right - r.left)*.5f + margin, ry = (r.bottom - r.top)*.5f + margin;
    float dx = (p.x + .5f - (r.left + r.right)*.5f) / rx;
    float dy = (p.y + .5f - (r.top + r.bottom)*.5f) / ry;
    return dx*dx + dy*dy <= 1.f;
}
