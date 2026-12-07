/* Fill styles and drawing colors. Capture, rendering and undo still use the
 * overlay's annotations; screen sampling reads the frozen shot, never the UI. */
#include "ov_style.h"
#include "config.h"
#include "overlay.h"
#include "shot.h"
#include "lang.h"
#include <commdlg.h>
#include <xmmintrin.h>

extern unsigned char O[OV_BYTES];
extern uint32_t kColors[8];
extern const uint32_t *ui_pal;
extern bool anno_copy(OvAnno *dst, const OvAnno *src);
extern bool op_push(int kind, int index, OvAnno *old);
extern int prop_tool(void);
extern int prop_color_idx(void);
extern void pick_style(int size_idx, int color_idx);
extern int marker_opacity_menu(int alpha);
extern int size_new(int tool, BYTE *custom);

static unsigned color_revision;
static COLORREF custom_colors[16];

static int get_int(int at) { int v; memcpy(&v, O + at, sizeof v); return v; }
static void put_int(int at, int v) { memcpy(O + at, &v, sizeof v); }
static HWND owner(void) { HWND h; memcpy(&h, O + OV_HWND, sizeof h); return h; }
static int floor_int(float x) { int n = (int)x; return n - (n > x); }

/* A system cursor follows the pointer without repainting the capture. Build
 * its antialiased dark and light edges once for each change of brush width. */
HCURSOR marker_cursor(void)
{
    static HCURSOR cached;
    static int last_width;
    BYTE custom;
    int width = get_int(OV_DRAG) == DR_DRAW ? get_int(OV_ACT + AN_SIZE) : size_new(T_MARKER, &custom);
    if (cached && last_width == width) return cached;
    int side = width + 4, center = side / 2;
    Img im = {0};
    HCURSOR next = NULL;
    if (width > 0 && img_create(&im, side, side)) {
        float radius = MAXI(1.f, width * .5f);
        for (int y = 0; y < side; ++y) {
            for (int x = 0; x < side; ++x) {
                float dx = x-center, dy = y-center;
                float dist = _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(dx*dx + dy*dy)));
                float inner = radius-dist;
                float ring = CLAMPI(inner+1.5f, 0.f, 1.f) * CLAMPI(1.5f-inner, 0.f, 1.f);
                unsigned alpha = (unsigned)(255*ring + .5f);
                unsigned light = (unsigned)(alpha*CLAMPI(inner+.5f, 0.f, 1.f) + .5f);
                im.px[y*side+x] = (alpha << 24) | (light * 0x010101);
            }
        }
        HBITMAP mask = CreateBitmap(side, side, 1, 1, NULL);
        if (mask) {
            SelectObject(im.dc, im.old);
            im.old = NULL;
            ICONINFO info = {FALSE, center, center, mask, im.bmp};
            next = CreateIconIndirect(&info);
            DeleteObject(mask);
        }
        img_destroy(&im);
    }
    if (!next) return LoadCursorW(NULL, IDC_CROSS);
    HCURSOR old = cached;
    cached = next;
    last_width = width;
    if (old) {
        if (GetCursor() == old) SetCursor(next);
        DestroyCursor(old);
    }
    return next;
}

static OvAnno *picked(void)
{
    int index = get_int(OV_PICK);
    OvAnno *ann;
    memcpy(&ann, O + OV_ANN, sizeof ann);
    return index >= 0 && index < get_int(OV_NANN) ? ann + index : NULL;
}

static bool is_shape(const OvAnno *a) { return a && (a->tool == T_RECT || a->tool == T_ELLIPSE); }

/* The two low bits select the fill style. A bordered fill stores its own
 * 24-bit stroke color above them, so copying an annotation copies both inks. */
enum { FILL_SOLID = 1, FILL_BORDERED = 2, FILL_MASK = 3 };
enum { LINE_SOLID, LINE_DASHED, LINE_DOTTED };
enum { ARROW_TAPERED, ARROW_UNIFORM };

static int stroke_style(int tool)
{
    const OvAnno *a = picked();
    if (a && a->tool == tool)
        return a->num;
    return get_int(tool == T_LINE ? OV_LINE_STYLE : OV_ARROW_STYLE);
}

static int fill_style(void)
{
    const OvAnno *a = picked();
    return is_shape(a) ? a->fill : get_int(OV_FILL);
}

void ov_style_begin(OvAnno *a)
{
    if (is_shape(a)) a->fill = get_int(OV_FILL);
    if (a->tool == T_MARKER) a->num = get_int(OV_MARKER_ALPHA);
    if (a->tool == T_LINE) a->num = get_int(OV_LINE_STYLE);
    if (a->tool == T_ARROW) a->num = get_int(OV_ARROW_STYLE);
}

static uint32_t current_color(void)
{
    if (O[OV_TE_ON]) return (uint32_t)get_int(OV_TE_COLOR);
    const OvAnno *a = picked();
    return a ? a->color : kColors[get_int(OV_COLOR_IDX)];
}

void ov_palette_load(const uint32_t colors[8])
{
    if (memcmp(kColors, colors, sizeof kColors)) {
        memcpy(kColors, colors, sizeof kColors);
        ++color_revision;
    }
}

static void apply_swatch(int slot, uint32_t color)
{
    color &= 0xffffff;
    if (kColors[slot] != color) {
        kColors[slot] = color;
        ++color_revision;
        config_set_swatch(slot, color);
    }
    put_int(OV_COLOR_IDX, slot);
    if (O[OV_TE_ON]) {
        put_int(OV_TE_COLOR, (int)color);
        put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
    } else {
        pick_style(-1, slot);
    }
}

static bool choose_color(uint32_t *color)
{
    HMODULE dll = LoadLibraryExW(L"comdlg32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll) return false;
    BOOL (WINAPI *choose)(LPCHOOSECOLORW) = (void *)GetProcAddress(dll, "ChooseColorW");
    uint32_t c = *color;
    CHOOSECOLORW cc = {0};
    cc.lStructSize = sizeof cc;
    cc.hwndOwner = owner();
    cc.rgbResult = RGB((c >> 16) & 255, (c >> 8) & 255, c & 255);
    cc.lpCustColors = custom_colors;
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    DWORD session = (DWORD)get_int(OV_SESSION);
    bool ok = choose && choose(&cc) && O[OV_ACTIVE] && (DWORD)get_int(OV_SESSION) == session;
    if (ok) *color = (GetRValue(cc.rgbResult) << 16) | (GetGValue(cc.rgbResult) << 8) | GetBValue(cc.rgbResult);
    FreeLibrary(dll);
    return ok;
}

void ov_style_edit_swatch(int slot)
{
    uint32_t color = kColors[slot];
    if (choose_color(&color))
        apply_swatch(slot, color);
}

/* Shapes and markers each own this annotation word. Changes use the same
 * before-image as edits to their primary color and width. */
static void apply_style_word(int offset, int value)
{
    OvAnno *a = picked();
    if (a && a->num != value) {
        OvAnno old = {0};
        if (!anno_copy(&old, a) || !op_push(OP_EDIT, get_int(OV_PICK), &old)) return;
        a->num = value;
        put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
    }
    put_int(offset, value);
}

bool ov_style_command(int id)
{
    if (id >= B_STROKE_STYLE && id <= B_STROKE_STYLE + LINE_DOTTED) {
        int tool = prop_tool(), style = id - B_STROKE_STYLE;
        if (tool == T_LINE || (tool == T_ARROW && style <= ARROW_UNIFORM))
            apply_style_word(tool == T_LINE ? OV_LINE_STYLE : OV_ARROW_STYLE, style);
        return true;
    }
    if (id == B_SAMPLE) {
        int slot = prop_color_idx();
        if (slot < 0)
            return true;
        O[OV_STYLE_PICK] = O[OV_STYLE_PICK] ? 0 : (BYTE)(slot + 1);
        O[OV_STYLE_SKIP] = 0;
        put_int(OV_HOVER, 0);
        put_int(OV_TIP, 0);
        return true;
    }
    if (id >= B_FILL && id <= B_FILL + FILL_BORDERED) {
        if (prop_tool() != T_RECT && prop_tool() != T_ELLIPSE) return true;
        int fill = id - B_FILL;
        if (fill == FILL_BORDERED) {
            unsigned previous = (unsigned)fill_style();
            uint32_t stroke = (previous & FILL_MASK) == FILL_BORDERED ? previous >> 2 : current_color();
            if (!choose_color(&stroke)) return true;
            fill |= (int)(stroke << 2);
        }
        apply_style_word(OV_FILL, fill);
        return true;
    }
    if (id == B_OPACITY && prop_tool() == T_MARKER) {
        OvAnno *a = picked();
        int old = a ? a->num : get_int(OV_MARKER_ALPHA);
        int session = get_int(OV_SESSION);
        int alpha = marker_opacity_menu(old ? old : 230);
        if (alpha && O[OV_ACTIVE] && get_int(OV_SESSION) == session)
            apply_style_word(OV_MARKER_ALPHA, alpha == 230 ? 0 : alpha);
        return true;
    }
    return false;
}

void ov_style_sample(POINT p)
{
    int slot = O[OV_STYLE_PICK] - 1;
    if ((unsigned)slot >= COUNTOF(kColors))
        return;
    const Shot *shot = (const Shot *)(O + OV_SHOT);
    /* A virtual desktop can contain gaps between monitors. They have no color. */
    for (int i = 0; i < shot->ntile; ++i) {
        if (shot->tile[i].bits && rect_has(&shot->tile[i].rc, p.x, p.y)) {
            apply_swatch(slot, shot_pixel(shot, p.x, p.y));
            O[OV_STYLE_PICK] = 0;
            O[OV_STYLE_SKIP] = 1;
            return;
        }
    }
}

uint16_t ov_style_key(void)
{
    int tool = prop_tool();
    int style = tool == T_LINE || tool == T_ARROW ? stroke_style(tool) : fill_style();
    return (uint16_t)((color_revision << 3) | (O[OV_STYLE_PICK] ? 4 : 0) | (style & 3));
}

bool ov_style_active(int id)
{
    if (id >= B_STROKE_STYLE && id <= B_STROKE_STYLE + LINE_DOTTED)
        return stroke_style(prop_tool()) == id - B_STROKE_STYLE;
    if (id >= B_FILL && id <= B_FILL + FILL_BORDERED) return (fill_style() & FILL_MASK) == id - B_FILL;
    return id == B_SAMPLE && O[OV_STYLE_PICK];
}

const WCHAR *ov_style_tip(int id)
{
    if (id >= B_COLOR && id < B_COLOR + 8) {
        static WCHAR text[128];
        wsprintfW(text, T(COLOR_SLOT_TIP), kColors[id - B_COLOR]);
        return text;
    }
    switch (id) {
    case B_SAMPLE: return prop_color_idx() < 0 ? T(COLOR_SAMPLE_NEEDS_SLOT) : T(COLOR_SAMPLE);
    case B_FILL: return T(SHAPE_OUTLINE);
    case B_FILL + FILL_SOLID: return T(SHAPE_FILL);
    case B_FILL + FILL_BORDERED: return T(SHAPE_BORDERED);
    case B_OPACITY: return T(MARKER_OPACITY);
    case B_STROKE_STYLE: return prop_tool() == T_ARROW ? T(ARROW_TAPER) : T(STROKE_SOLID);
    case B_STROKE_STYLE + 1: return prop_tool() == T_ARROW ? T(ARROW_EVEN) : T(STROKE_DASH);
    case B_STROKE_STYLE + 2: return T(STROKE_DOT);
    default: return L"";
    }
}

/* Fit a whole number of intervals between the endpoints. Reversing a line
 * gives the same pattern. Drawing a clipped tile keeps the original phase. */
void ov_styled_line(const Surf *s, float x0, float y0, float x1, float y1, float width, uint32_t ink, int style)
{
    if (style == LINE_SOLID) {
        d_line(s, x0, y0, x1, y1, width, ink, 255);
        return;
    }
    if (x0 > x1 || (x0 == x1 && y0 > y1)) {
        float x = x0, y = y0;
        x0 = x1;
        y0 = y1;
        x1 = x;
        y1 = y;
    }
    float dx = x1 - x0, dy = y1 - y0;
    float length = _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(dx * dx + dy * dy)));
    bool dotted = style == LINE_DOTTED;
    float spacing = dotted ? MAXI(3.f, 2.5f * width) : MAXI(8.f, 6.f * width);
    int intervals = (int)(length / spacing + .5f);
    if (!intervals) {
        if (dotted)
            d_disc(s, (x0 + x1) * .5f, (y0 + y1) * .5f, width * .5f, ink, 255);
        else
            d_line(s, x0, y0, x1, y1, width, ink, 255);
        return;
    }
    float ux = dx / length, uy = dy / length;
    float step = length / intervals, half_dash = dotted ? 0.f : step * .25f;
    /* Project the clip onto the line, including the round caps and AA fringe. */
    float left = (s->clip.left - x0) * ux, right = (s->clip.right - x0) * ux;
    float top = (s->clip.top - y0) * uy, bottom = (s->clip.bottom - y0) * uy;
    float margin = half_dash + width * .5f + 1.f;
    int first = MAXI(0, floor_int((MINI(left, right) + MINI(top, bottom) - margin) / step));
    int last = MINI(intervals, floor_int((MAXI(left, right) + MAXI(top, bottom) + margin) / step) + 1);
    for (int i = first; i <= last; ++i) {
        float center = i * step;
        if (dotted) {
            d_disc(s, x0 + ux * center, y0 + uy * center, width * .5f, ink, 255);
        } else {
            float a = MAXI(0.f, center - half_dash), b = MINI(length, center + half_dash);
            d_line(s, x0 + ux * a, y0 + uy * a, x0 + ux * b, y0 + uy * b, width, ink, 255);
        }
    }
}

bool ov_style_button(const Surf *s, int id, const RECT *button)
{
    if (id < B_SAMPLE || id > B_STROKE_STYLE + LINE_DOTTED) return false;
    RECT r = *button;
    int pad = MAXI(3, (r.right - r.left) / 4);
    r = rect_inflate(r, -pad);
    uint32_t color = ui_pal[ov_style_active(id) ? P_ICON_ON : P_ICON];
    if (id >= B_STROKE_STYLE) {
        int style = id - B_STROKE_STYLE;
        float y = (button->top + button->bottom) * .5f;
        float inset = MAXI(2.f, (button->right - button->left) * .14f);
        float x0 = button->left + inset, x1 = button->right - inset;
        if (prop_tool() == T_ARROW)
            d_arrow(s, x0, y, x1, y, MAXI(2.f, (x1 - x0) * .15f), color, style == ARROW_UNIFORM);
        else
            ov_styled_line(s, x0, y, x1, y, MAXI(1.f, (x1 - x0) * .075f), color, style);
        return true;
    }
    if (id == B_OPACITY) {
        float radius = (r.right-r.left)*.33f;
        float y = (r.top+r.bottom)*.5f;
        d_disc(s, r.left+radius, y, radius, color, 110);
        d_disc(s, r.right-radius, y, radius, color, 210);
        return true;
    }
    if (id == B_SAMPLE) {
        if (prop_color_idx() < 0)
            color = ui_pal[P_ICON_OFF];
        float side = (button->right - button->left) * .6f;
        float x = (button->left + button->right - side) * .5f;
        float y = (button->top + button->bottom - side) * .5f;
        d_icon(s, IC_SAMPLER, x, y, side, color);
        return true;
    }
    if (prop_tool() == T_ELLIPSE) {
        if (id != B_FILL) {
            POINT pt[2] = {{r.left, r.top}, {r.right - 1, r.bottom - 1}};
            OvAnno a = {.tool = T_ELLIPSE, .color = color, .pt = pt, .npt = 2, .fill = FILL_SOLID};
            ov_style_ellipse(&a, s);
            if (id == B_FILL + FILL_BORDERED)
                d_ellipse(s, (r.left+r.right)*.5f, (r.top+r.bottom)*.5f,
                          (r.right-r.left)*.5f-2.5f, (r.bottom-r.top)*.5f-2.5f, 1.5f, ui_pal[P_BG], 255);
        } else {
            d_ellipse(s, (r.left + r.right)*.5f, (r.top + r.bottom)*.5f,
                      (r.right - r.left)*.5f - 1, (r.bottom - r.top)*.5f - 1, 2, color, 255);
        }
    } else if (id != B_FILL) {
        d_fill(s, r, color);
        if (id == B_FILL + FILL_BORDERED) d_frame(s, rect_inflate(r, -2), 1, ui_pal[P_BG]);
    } else {
        d_frame(s, r, 2, color);
    }
    return true;
}

void ov_style_bordered_rect(const OvAnno *a, const Surf *s, RECT r)
{
    d_frame(s, r, a->size, (uint32_t)a->fill >> 2);
    d_fill(s, rect_inflate(r, -a->size), a->color);
}

/* Four vertical samples give a smooth boundary, with solid spans in between.
 * sqrtss is available on every x64 CPU and needs no C runtime. */
static void fill_ellipse(const Surf *s, RECT r, uint32_t color)
{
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
        d_fill(s, span, color);
        for (int x = left; x < right; ++x) {
            if (x == inner_l && inner_r > inner_l) { x = inner_r - 1; continue; }
            float coverage = 0;
            for (int i = 0; i < 4; ++i)
                coverage += MAXI(0.f, MINI((float)x + 1, cx + spans[i]) - MAXI((float)x, cx - spans[i]));
            int alpha = CLAMPI((int)(coverage * 63.75f + .5f), 0, 255);
            if (alpha) {
                RECT pixel = {x, y, x + 1, y + 1};
                d_fill_alpha(s, pixel, color, alpha);
            }
        }
    }
}

void ov_style_ellipse(const OvAnno *a, const Surf *s)
{
    if (a->npt < 2) return;
    RECT r = rect_corners(a->pt[0], a->pt[a->npt - 1]);
    if ((a->fill & FILL_MASK) == FILL_BORDERED) {
        fill_ellipse(s, r, (uint32_t)a->fill >> 2);
        r = rect_inflate(r, -a->size);
    }
    fill_ellipse(s, r, a->color);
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

/* A lens stores the two corners the user sampled. Derive its display rectangle
 * from the same coordinates during hit testing, repaint, undo and export. */
typedef struct {
    RECT sample, display;
    int limit;
} Lens;

/* The crop used for the flattened annotations below the current pick. */
RECT ov_lens_canvas_area;

static RECT lens_area(void)
{
    RECT area;
    memcpy(&area, O + OV_SEL, sizeof area);
    return area;
}

static int fit_zoom(RECT space, int w, int h)
{
    if (rect_empty(&space))
        return 0;
    return (int)MINI((int64_t)(space.right - space.left) * LENS_ONE / w,
                     (int64_t)(space.bottom - space.top) * LENS_ONE / h);
}

static RECT lens_at(RECT area, int x, int y, int w, int h)
{
    x = CLAMPI(x, area.left, area.right - w);
    y = CLAMPI(y, area.top, area.bottom - h);
    return (RECT){x, y, x + w, y + h};
}

static Lens lens_layout(const OvAnno *a, RECT area)
{
    Lens l = {0};
    if (!a || !a->npt || rect_empty(&area))
        return l;
    l.sample = rect_isect(rect_corners(a->pt[0], a->pt[a->npt - 1]), area);
    if (rect_empty(&l.sample) || (const void *)a == (const void *)(O + OV_ACT))
        return l;
    int w = l.sample.right - l.sample.left, h = l.sample.bottom - l.sample.top;
    l.limit = fit_zoom(area, w, h);
    int gap = 6, separate = 0;
    RECT sides[4], max_space = area;
    if (!a->lens_x) {
        /* Try each side with breathing room, then edge to edge. An automatic
         * copy never covers the sample, even when there is no room at 1x. */
        for (;;) {
            sides[0] = (RECT){l.sample.right + gap, area.top, area.right, area.bottom};
            sides[1] = (RECT){area.left, area.top, l.sample.left - gap, area.bottom};
            sides[2] = (RECT){area.left, l.sample.bottom + gap, area.right, area.bottom};
            sides[3] = (RECT){area.left, area.top, area.right, l.sample.top - gap};
            for (int i = 0; i < 4; ++i) {
                int fit = fit_zoom(sides[i], w, h);
                if (fit > separate) {
                    separate = fit;
                    max_space = sides[i];
                }
            }
            if (separate >= LENS_ONE || !gap)
                break;
            gap = 0;
        }
        if (separate < LENS_ONE) {
            l.limit = LENS_NO_ROOM;
            return l;
        }
        l.limit = separate;
    }
    int zoom = CLAMPI(a->size, LENS_ONE, l.limit);
    int dw = MulDiv(w, zoom, LENS_ONE), dh = MulDiv(h, zoom, LENS_ONE);
    if (zoom == l.limit && zoom > LENS_ONE) {
        /* Reach the actual last pixel even if the aspect ratio is recurring. */
        int sw = max_space.right - max_space.left, sh = max_space.bottom - max_space.top;
        if ((int64_t)sw * h <= (int64_t)sh * w) {
            dw = sw;
            dh = MulDiv(h, sw, w);
        } else {
            dw = MulDiv(w, sh, h);
            dh = sh;
        }
    }
    if (a->lens_x) {
        l.display = lens_at(area, a->lens_x - 1, a->lens_y, dw, dh);
        return l;
    }
    POINT positions[] = {{l.sample.right + gap, l.sample.top}, {l.sample.left - gap - dw, l.sample.top},
                         {l.sample.left, l.sample.bottom + gap}, {l.sample.left, l.sample.top - gap - dh}};
    for (int i = 0; i < 4; ++i) {
        if (sides[i].right - sides[i].left >= dw && sides[i].bottom - sides[i].top >= dh) {
            l.display = lens_at(area, positions[i].x, positions[i].y, dw, dh);
            break;
        }
    }
    return l;
}

int ov_lens_limit(const OvAnno *a)
{
    return lens_layout(a, lens_area()).limit;
}

void ov_lens_move(OvAnno *a, const OvAnno *origin, POINT down, POINT current)
{
    RECT area = lens_area();
    Lens original = lens_layout(origin, area);
    if (rect_empty(&original.sample))
        return;
    RECT display = original.display, sample = original.sample;
    bool move_display = rect_has(&display, down.x, down.y) && !rect_has(&sample, down.x, down.y);
    RECT part = move_display ? display : sample;
    int dx = CLAMPI(current.x - down.x, area.left - part.left, area.right - part.right);
    int dy = CLAMPI(current.y - down.y, area.top - part.top, area.bottom - part.bottom);
    a->lens_x = origin->lens_x;
    a->lens_y = origin->lens_y;
    a->size = origin->size;
    for (int i = 0; i < a->npt; ++i) {
        a->pt[i].x = origin->pt[i].x + (move_display ? 0 : dx);
        a->pt[i].y = origin->pt[i].y + (move_display ? 0 : dy);
    }
    if ((dx || dy) && !rect_empty(&display)) {
        a->lens_x = display.left + (move_display ? dx : 0) + 1;
        a->lens_y = display.top + (move_display ? dy : 0);
        a->size = MINI(origin->size, original.limit);
    }
}

bool ov_lens_cache_changed(void)
{
    RECT area = lens_area(), previous = ov_lens_canvas_area;
    ov_lens_canvas_area = area;
    int count = get_int(OV_PICK);
    if (count < 0)
        count = get_int(OV_NANN);
    const OvAnno *annotations;
    memcpy(&annotations, O + OV_ANN, sizeof annotations);
    for (int i = 0; i < count; ++i) {
        if (annotations[i].tool == T_LENS) {
            Lens old = lens_layout(annotations + i, previous);
            Lens current = lens_layout(annotations + i, area);
            if (!EqualRect(&old.sample, &current.sample) || !EqualRect(&old.display, &current.display))
                return true;
        }
    }
    return false;
}

RECT ov_lens_bounds(const OvAnno *a)
{
    Lens l = lens_layout(a, lens_area());
    return rect_union(l.sample, l.display);
}

bool ov_lens_hit(const OvAnno *a, POINT point, int margin)
{
    Lens l = lens_layout(a, lens_area());
    RECT src = rect_inflate(l.sample, margin), dst = rect_inflate(l.display, margin);
    return rect_has(&src, point.x, point.y) || rect_has(&dst, point.x, point.y);
}

void ov_lens_draw(const OvAnno *a, const Surf *dst, const Surf *src, int border)
{
    Lens l = lens_layout(a, lens_area());
    RECT r = l.sample, display = l.display, clip = rect_isect(display, dst->clip);
    int w = r.right - r.left, h = r.bottom - r.top;
    if (rect_empty(&r))
        return;
    bool source_framed = false;
    if (!rect_empty(&clip)) {
        Surf read = *src;
        RECT valid = rect_isect(r, src->clip);
        RECT overlap = rect_isect(r, clip);
        uint32_t *copy = NULL;
        if (src->px == dst->px && !rect_empty(&valid) && !rect_empty(&overlap)) {
            int stride = valid.right - valid.left, rows = valid.bottom - valid.top;
            copy = mem_alloc((size_t)stride * rows * sizeof *copy);
            if (!copy)
                return;
            for (int y = 0; y < rows; ++y)
                memcpy(copy + (size_t)y * stride, surf_at(src, valid.left, valid.top + y), (size_t)stride * sizeof *copy);
            read = (Surf){copy, stride, valid.left, valid.top, valid};
        }
        /* The enlarged image covers the source outline wherever they overlap.
         * In-place rendering must keep the source pixels before either draw. */
        if (!rect_empty(&overlap)) {
            d_frame(dst, r, border, a->color);
            source_framed = true;
        }
        int dw = display.right - display.left, dh = display.bottom - display.top;
        int64_t first = (int64_t)(clip.left - display.left) * w;
        for (int y = clip.top; y < clip.bottom; ++y) {
            int sy = r.top + (int)((int64_t)(y - display.top) * h / dh);
            if (sy < valid.top || sy >= valid.bottom)
                continue;
            int sx = r.left + (int)(first / dw), phase = (int)(first % dw);
            uint32_t *out = surf_at(dst, clip.left, y);
            for (int x = clip.left; x < clip.right; ++x, ++out) {
                if (sx >= valid.left && sx < valid.right)
                    *out = *surf_at(&read, sx, sy);
                phase += w;
                if (phase >= dw) {
                    phase -= dw;
                    ++sx;
                }
            }
        }
        mem_free(copy);
        d_frame(dst, display, border, a->color);
    }
    if (!source_framed)
        d_frame(dst, r, border, a->color);
}
