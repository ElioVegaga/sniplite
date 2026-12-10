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
extern void canvas_rebuild(void);
extern int prop_tool(void);
extern int prop_color_idx(void);
extern void pick_style(int size_idx, int color_idx);
extern int marker_opacity_menu(int alpha);
extern int size_new(int tool, BYTE *custom);
extern HFONT get_font(int px, int flags);
extern RECT text_box(const WCHAR *t, int n, POINT pos, int px, POINT *caret, int *line_h);
extern void text_draw(HDC dc, const WCHAR *t, int n, POINT pos, int px, uint32_t color);
extern void text_caret_create(void);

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

static OvAnno *annotation(int index)
{
    OvAnno *ann;
    memcpy(&ann, O + OV_ANN, sizeof ann);
    return index >= 0 && index < get_int(OV_NANN) ? ann + index : NULL;
}

static OvAnno *picked(void) { return annotation(get_int(OV_PICK)); }

static bool shape_tool(int tool) { return tool == T_RECT || tool == T_ELLIPSE || tool == T_STAR; }
static bool is_shape(const OvAnno *a) { return a && shape_tool(a->tool); }

/* The two low bits select the fill style. A bordered fill stores its own
 * 24-bit stroke color above them, so copying an annotation copies both inks. */
enum { FILL_SOLID = 1, FILL_BORDERED = 2, FILL_MASK = 3 };
enum { LINE_SOLID, LINE_DASHED, LINE_DOTTED };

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

static int text_style(void)
{
    if (O[OV_TE_ON])
        return O[OV_TE_STYLE] & TEXT_STYLE_MASK;
    const OvAnno *a = picked();
    if (a && a->tool == T_TEXT)
        return a->num & TEXT_STYLE_MASK;
    return get_int(OV_TEXT_STYLE) & TEXT_STYLE_MASK;
}

void ov_style_begin(OvAnno *a)
{
    if (is_shape(a)) a->fill = get_int(OV_FILL);
    if (a->tool == T_MARKER) a->num = get_int(OV_MARKER_ALPHA);
    if (a->tool == T_LINE) a->num = get_int(OV_LINE_STYLE);
    if (a->tool == T_ARROW) a->num = get_int(OV_ARROW_STYLE);
    if (a->tool == T_TEXT) a->num = get_int(OV_TEXT_STYLE) & TEXT_STYLE_MASK;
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

/* Type and style are one user edit. The points, layer, ink and width stay put. */
static bool edit_variant(OvAnno *a, int index, int tool, int value)
{
    if (a->tool == tool && a->num == value) return true;
    OvAnno old = {0};
    if (!anno_copy(&old, a) || !op_push(OP_EDIT, index, &old)) return false;
    a->tool = tool;
    a->num = value;
    put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
    if (index != get_int(OV_PICK)) canvas_rebuild();
    return true;
}

static bool apply_style_word(OvAnno *a, int offset, int value)
{
    if (a && !edit_variant(a, get_int(OV_PICK), a->tool, value)) return false;
    put_int(offset, value);
    return true;
}

bool ov_shape_or_brush_choose(int tool)
{
    int index = get_int(OV_PICK);
    if (index < 0 && O[OV_RECENT_BRUSH]) index = get_int(OV_NANN) - 1;
    OvAnno *a = annotation(index);
    if (!a) return true;
    if (shape_tool(tool) && is_shape(a)) return edit_variant(a, index, tool, a->fill);
    if ((tool == T_PEN || tool == T_MARKER) && (a->tool == T_PEN || a->tool == T_MARKER) && a->tool != tool) {
        /* Pen ignores alpha. Retain the marker's actual opacity for a round trip. */
        int alpha = a->num ? a->num : tool == T_MARKER ? get_int(OV_MARKER_ALPHA) : 230;
        return edit_variant(a, index, tool, alpha);
    }
    return true;
}

/* Arrow style packs the head in bit 0 and the shared stroke pattern above it. */
int ov_toolbar_stroke_style(int tool)
{
    int style = stroke_style(tool);
    return tool == T_ARROW ? style : style * 2;
}

int ov_stroke_choice(int tool)
{
    int style = stroke_style(tool);
    return tool == T_LINE ? style : 3 + (style & 1) * 3 + (style >> 1);
}

bool ov_stroke_choose(int choice)
{
    if ((unsigned)choice >= 9) return false;
    bool arrow = choice >= 3;
    int style = arrow ? (choice % 3) * 2 + (choice >= 6) : choice;
    OvAnno *a = picked();
    if (a && (a->tool == T_LINE || a->tool == T_ARROW) &&
        !edit_variant(a, get_int(OV_PICK), arrow ? T_ARROW : T_LINE, style)) return false;
    put_int(arrow ? OV_ARROW_STYLE : OV_LINE_STYLE, style);
    toolbar_remember_styles();
    return true;
}

bool ov_style_command(int id)
{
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
        if (!shape_tool(prop_tool())) return true;
        int fill = id - B_FILL;
        if (fill == FILL_BORDERED) {
            unsigned previous = (unsigned)fill_style();
            uint32_t stroke = (previous & FILL_MASK) == FILL_BORDERED ? previous >> 2 : current_color();
            if (!choose_color(&stroke)) return true;
            fill |= (int)(stroke << 2);
        }
        apply_style_word(picked(), OV_FILL, fill);
        return true;
    }
    if (id == B_OPACITY && prop_tool() == T_MARKER) {
        OvAnno *a = picked();
        int old = a ? a->num : get_int(OV_MARKER_ALPHA);
        int session = get_int(OV_SESSION);
        int alpha = marker_opacity_menu(old ? old : 230);
        if (alpha && O[OV_ACTIVE] && get_int(OV_SESSION) == session && prop_tool() == T_MARKER)
            apply_style_word(picked(), OV_MARKER_ALPHA, alpha == 230 ? 0 : alpha);
        return true;
    }
    if (id >= B_TEXT_BOLD && id <= B_TEXT_SHADOW) {
        int bit = 1 << (id - B_TEXT_BOLD);
        if (O[OV_TE_ON]) {
            int next = (O[OV_TE_STYLE] ^ bit) & TEXT_STYLE_MASK;
            O[OV_TE_STYLE] = (BYTE)next;
            put_int(OV_TEXT_STYLE, next);
            toolbar_remember_styles();
            if (bit & TEXT_FONT_MASK) {
                DestroyCaret();
                text_caret_create();
            }
            put_int(OV_ACT_VER, get_int(OV_ACT_VER) + 1);
            return true;
        }
        if (prop_tool() != T_TEXT) return true;
        OvAnno *a = picked();
        OvAnno *target = a && a->tool == T_TEXT ? a : NULL;
        int next = ((target ? target->num : get_int(OV_TEXT_STYLE)) ^ bit) & TEXT_STYLE_MASK;
        if (apply_style_word(target, OV_TEXT_STYLE, next))
            toolbar_remember_styles();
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
    int style = tool == T_LINE || tool == T_ARROW ? stroke_style(tool) :
                tool == T_TEXT ? text_style() : fill_style();
    return (uint16_t)((color_revision << 4) | (O[OV_STYLE_PICK] ? 8 : 0) | (style & 7));
}

bool ov_style_active(int id)
{
    if (id >= B_FILL && id <= B_FILL + FILL_BORDERED) return (fill_style() & FILL_MASK) == id - B_FILL;
    if (id >= B_TEXT_BOLD && id <= B_TEXT_SHADOW) return (text_style() & (1 << (id - B_TEXT_BOLD))) != 0;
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
    case B_TEXT_BOLD: return T(TEXT_BOLD_TIP);
    case B_TEXT_ITALIC: return T(TEXT_ITALIC_TIP);
    case B_TEXT_SHADOW: return T(TEXT_SHADOW_TIP);
    default: return L"";
    }
}

/* Fit a whole number of intervals between the endpoints. Reversing a line
 * gives the same pattern. Drawing a clipped tile keeps the original phase. */
static void patterned_line(const Surf *s, float x0, float y0, float x1, float y1, float w0, float w1, uint32_t ink, int style)
{
    if (x0 > x1 || (x0 == x1 && y0 > y1)) {
        float x = x0, y = y0, w = w0;
        x0 = x1;
        y0 = y1;
        w0 = w1;
        x1 = x;
        y1 = y;
        w1 = w;
    }
    float width = MAXI(w0, w1);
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
    float width_step = (w1 - w0) / intervals;
    for (int i = first; i <= last; ++i) {
        float center = i * step;
        float pen = w0 + width_step * i;
        if (dotted) {
            d_disc(s, x0 + ux * center, y0 + uy * center, pen * .5f, ink, 255);
        } else {
            float a = MAXI(0.f, center - half_dash), b = MINI(length, center + half_dash);
            d_line(s, x0 + ux * a, y0 + uy * a, x0 + ux * b, y0 + uy * b, pen, ink, 255);
        }
    }
}

void ov_styled_line(const Surf *s, float x0, float y0, float x1, float y1, float width, uint32_t ink, int style)
{
    if (!style) d_line(s, x0, y0, x1, y1, width, ink, 255);
    else patterned_line(s, x0, y0, x1, y1, width, width, ink, style);
}

/* d_arrow supplies its ordinary triangular head and four shaft corners.
 * Reuse the same shaft endpoints and taper for dashes and dots. */
void ov_patterned_arrow(const Surf *s, const float p[14], int pattern, uint32_t ink)
{
    float ax = p[6] - p[12], ay = p[7] - p[13], bx = p[8] - p[10], by = p[9] - p[11];
    float w0 = _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(ax*ax + ay*ay)));
    float w1 = _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(bx*bx + by*by)));
    patterned_line(s, (p[6]+p[12])*.5f, (p[7]+p[13])*.5f, (p[8]+p[10])*.5f, (p[9]+p[11])*.5f, w0, w1, ink, pattern);
    d_convex(s, p, 3, ink, 255);
}

/* At icon size a screenshot-sized arrowhead would hide most of the shaft.
 * Keep the toolbar's 20-unit silhouette and use the drawing tool's stroke. */
void ov_toolbar_stroke_icon(const Surf *s, int variant, float x, float y, float size, uint32_t ink)
{
    float u = size * .05f;
    bool arrow = (variant & 8) != 0;
    float end = arrow ? 12.f : 17.f;
    float width = MAXI(1.f, u * 1.7f);
    float tail = arrow && !(variant & 1) ? width * .55f : width;
    patterned_line(s, x + 3*u, y + 17*u, x + end*u, y + (20-end)*u, tail, width, ink, (variant & 7) >> 1);
    if (arrow) {
        float head[] = {x + 17*u, y + 3*u, x + 9*u, y + 5*u, x + 15*u, y + 11*u};
        d_convex(s, head, 3, ink, 255);
    }
}

/* The field and its menu show the same horizontal sample as a real annotation.
 * The caller reserves room for the dropdown arrow and the selection marker. */
void ov_stroke_preview(const Surf *s, int choice, const RECT *r, uint32_t ink)
{
    float height = (float)(r->bottom - r->top);
    float pen = MAXI(1.f, height * .10f);
    float x0 = r->left + pen*.5f, x1 = r->right - pen*.5f;
    if (x1 <= x0 || height <= 0) return;
    float y = (r->top + r->bottom)*.5f;
    Surf clipped = *s;
    clipped.clip = rect_isect(s->clip, *r);
    if (choice < 3)
        ov_styled_line(&clipped, x0, y, x1, y, pen, ink, choice);
    else
        d_arrow(&clipped, x0, y, x1, y, pen, ink, (choice % 3) * 2 + (choice >= 6));
}

bool ov_style_button(const Surf *s, int id, const RECT *button)
{
    if (id < B_SAMPLE || id > B_STYLE_LAST) return false;
    RECT r = *button;
    int pad = MAXI(3, (r.right - r.left) / 4);
    r = rect_inflate(r, -pad);
    uint32_t color = ui_pal[ov_style_active(id) ? P_ICON_ON : P_ICON];
    if (id >= B_TEXT_BOLD && id <= B_TEXT_SHADOW) {
        float side = (button->right - button->left) * .56f;
        float x0 = (button->left + button->right - side) * .5f;
        float y0 = (button->top + button->bottom - side) * .5f;
        float cx = x0 + side * .5f;
        if (id == B_TEXT_BOLD) {
            float w = MAXI(1.5f, side * .17f);
            float lx = x0 + side * .22f;
            float yt = y0 + side * .12f, ym = y0 + side * .49f, yb = y0 + side * .88f;
            d_line(s, lx, yt, lx, yb, w, color, 255);
            float top[] = {lx, yt, lx + side * .35f, yt, lx + side * .50f, yt + side * .08f,
                           lx + side * .50f, ym - side * .08f, lx + side * .35f, ym, lx, ym};
            float bot[] = {lx, ym, lx + side * .41f, ym, lx + side * .56f, ym + side * .09f,
                           lx + side * .56f, yb - side * .09f, lx + side * .41f, yb, lx, yb};
            d_polyline(s, top, 6, w, color, 255, false);
            d_polyline(s, bot, 6, w, color, 255, false);
        } else if (id == B_TEXT_ITALIC) {
            float w = MAXI(1.3f, side * .13f);
            float yt = y0 + side * .13f, yb = y0 + side * .87f;
            d_line(s, cx - side * .08f, yt, cx + side * .30f, yt, w, color, 255);
            d_line(s, cx - side * .30f, yb, cx + side * .08f, yb, w, color, 255);
            d_line(s, cx + side * .11f, yt, cx - side * .11f, yb, w, color, 255);
        } else {
            float w = MAXI(1.3f, side * .13f);
            float d = MAXI(1.6f, side * .14f);
            float ax = cx - side * .05f, ay = y0 + side * .11f;
            float lx = x0 + side * .13f, rx = x0 + side * .77f, yb = y0 + side * .83f;
            float my = y0 + side * .60f, ml = x0 + side * .24f, mr = x0 + side * .66f;
            for (int pass = 0; pass < 2; ++pass) {
                float off = pass ? 0.f : d;
                int a = pass ? 255 : 95;
                d_line(s, ax + off, ay + off, lx + off, yb + off, w, color, a);
                d_line(s, ax + off, ay + off, rx + off, yb + off, w, color, a);
                d_line(s, ml + off, my + off, mr + off, my + off, w, color, a);
            }
        }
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
    if (prop_tool() == T_STAR) {
        POINT ends[] = {{r.left, r.top}, {r.right - 1, r.bottom - 1}};
        OvAnno preview = {.tool = T_STAR, .pt = ends, .npt = 2, .size = 2, .color = color, .fill = id - B_FILL};
        if (preview.fill == FILL_BORDERED) {
            preview.fill |= (int)(color << 2);
            preview.color = ui_pal[P_BG];
        }
        ov_style_star(&preview, s);
    } else if (prop_tool() == T_ELLIPSE) {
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

typedef struct { float x, y; } StarPoint;

static float star_points(const OvAnno *a, StarPoint p[11])
{
    /* Quantized vertices of a regular pentagram, normalized to its bounds.
     * Sixteen bits keep its arms collinear even on large virtual desktops. */
    static const uint16_t grid[10][2] = {
        {32767, 0}, {40502, 25032}, {65534, 25032}, {45283, 40502}, {53018, 65534},
        {32767, 50064}, {12516, 65534}, {20251, 40502}, {0, 25032}, {25032, 25032}
    };
    RECT r = rect_corners(a->pt[0], a->pt[a->npt-1]);
    float w = (float)(r.right-r.left), h = (float)(r.bottom-r.top);
    float pen = (a->fill & FILL_MASK) == FILL_SOLID ? 0.f : MINI((float)a->size, MINI(w, h));
    float sx = (w - pen) / 65534.f, sy = (h - pen) / 65534.f;
    for (int i = 0; i < 10; i++) {
        p[i].x = r.left + pen*.5f + grid[i][0]*sx;
        p[i].y = r.top + pen*.5f + grid[i][1]*sy;
    }
    p[10] = p[0];
    return pen;
}

void ov_style_star(const OvAnno *a, const Surf *s)
{
    if (a->npt < 2) return;
    StarPoint p[11];
    float pen = star_points(a, p);
    int fill = a->fill & FILL_MASK;
    if (fill) {
        /* Extend each tip to the two opposite notches. The five triangles
         * overlap inside the star and leave no seams between the arms. */
        for (int i = 0; i < 10; i += 2) {
            StarPoint arm[] = {p[i], p[(i+3)%10], p[(i+7)%10]};
            d_convex(s, (const float *)arm, 3, a->color, 255);
        }
    }
    if (pen > 0.f)
        d_polyline(s, (const float *)p, 11, pen, fill ? (uint32_t)a->fill >> 2 : a->color, 255, false);
}

bool ov_style_hit(const OvAnno *a, POINT pos, int margin)
{
    if (!is_shape(a) || a->npt < 2) return false;
    RECT r = rect_corners(a->pt[0], a->pt[a->npt-1]);
    RECT outer = rect_inflate(r, margin);
    if (!rect_has(&outer, pos.x, pos.y)) return false;
    if (a->tool == T_RECT) return true;
    if (a->tool == T_ELLIPSE) {
        float rx = (r.right - r.left)*.5f + margin, ry = (r.bottom - r.top)*.5f + margin;
        float dx = (pos.x + .5f - (r.left + r.right)*.5f) / rx;
        float dy = (pos.y + .5f - (r.top + r.bottom)*.5f) / ry;
        return dx*dx + dy*dy <= 1.f;
    }
    StarPoint p[11];
    float reach = star_points(a, p)*.5f + margin;
    float x = pos.x + .5f, y = pos.y + .5f;
    bool inside = false;
    for (int i = 0; i < 10; i++) {
        float dx = p[i+1].x - p[i].x, dy = p[i+1].y - p[i].y;
        float px = x - p[i].x, py = y - p[i].y;
        if ((p[i].y > y) != (p[i+1].y > y) && px < dx * py / dy)
            inside = !inside;
        float d2 = dx*dx + dy*dy;
        float t = d2 > 0 ? CLAMPI((px*dx + py*dy)/d2, 0.f, 1.f) : 0.f;
        px -= t*dx;
        py -= t*dy;
        if (px*px + py*py <= reach*reach) return true;
    }
    return inside && (a->fill & FILL_MASK);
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

/* ---- styled text rendering (bold, italic, soft drop shadow) ----------------------- */

enum { TEXT_TILE_W = 1024, TEXT_TILE_H = 64 };

typedef struct {
    Img dib;
    uint8_t *a0, *a1;
    int cap_px;
} TextScratch;

static TextScratch text_scratch;

static void text_shadow_params(int px, int *radius, int *ox, int *oy)
{
    *radius = CLAMPI((px + 14) / 18, 1, 6);
    *ox = MAXI(1, (px + 14) / 20);
    *oy = MAXI(1, (px + 10) / 14);
}

int ov_text_pad(int px, int style)
{
    int pad = (style & TEXT_ITALIC) ? (px / 3 + 3) : (px / 4 + 2);
    if (style & TEXT_SHADOW) {
        int r, ox, oy;
        text_shadow_params(px, &r, &ox, &oy);
        pad += 2 * r + oy;
    }
    return pad;
}

void ov_text_free(void)
{
    img_destroy(&text_scratch.dib);
    mem_free(text_scratch.a0);
    memset(&text_scratch, 0, sizeof text_scratch);
}

static bool ensure_text_scratch(int ww, int wh)
{
    if (!text_scratch.dib.px || text_scratch.dib.w < ww || text_scratch.dib.h < wh) {
        int nw = MAXI(text_scratch.dib.w, (ww + 63) & ~63);
        int nh = MAXI(text_scratch.dib.h, (wh + 31) & ~31);
        Img next = {0};
        if (!img_create(&next, nw, nh))
            return false;
        img_destroy(&text_scratch.dib);
        text_scratch.dib = next;
    }
    int need = ww * wh;
    if (text_scratch.cap_px < need) {
        uint8_t *buf = mem_alloc((size_t)need * 2);
        if (!buf)
            return false;
        mem_free(text_scratch.a0);
        text_scratch.a0 = buf;
        text_scratch.a1 = buf + need;
        text_scratch.cap_px = need;
    }
    return true;
}

static void box_h(const uint8_t *src, uint8_t *dst, int w, int h, int r, unsigned inv)
{
    for (int y = 0; y < h; ++y) {
        const uint8_t *in = src + (size_t)y * w;
        uint8_t *out = dst + (size_t)y * w;
        unsigned sum = 0;
        for (int i = 0; i <= r && i < w; ++i)
            sum += in[i];
        for (int x = 0; x < w; ++x) {
            out[x] = (uint8_t)((sum * inv + (1u << 19)) >> 20);
            int add = x + r + 1, sub = x - r;
            if (add < w) sum += in[add];
            if (sub >= 0) sum -= in[sub];
        }
    }
}

static void box_v(const uint8_t *src, uint8_t *dst, int w, int h, int r, unsigned inv)
{
    for (int x = 0; x < w; ++x) {
        const uint8_t *in = src + x;
        uint8_t *out = dst + x;
        unsigned sum = 0;
        for (int i = 0; i <= r && i < h; ++i)
            sum += in[(size_t)i * w];
        for (int y = 0; y < h; ++y) {
            out[(size_t)y * w] = (uint8_t)((sum * inv + (1u << 19)) >> 20);
            int add = y + r + 1, sub = y - r;
            if (add < h) sum += in[(size_t)add * w];
            if (sub >= 0) sum -= in[(size_t)sub * w];
        }
    }
}

static inline uint32_t blend_rgb(uint32_t dst, uint32_t src, unsigned a)
{
    unsigned inv = 255u - a;
    unsigned r = ((dst >> 16) & 255u) * inv + ((src >> 16) & 255u) * a + 128u;
    unsigned g = ((dst >> 8) & 255u) * inv + ((src >> 8) & 255u) * a + 128u;
    unsigned b = (dst & 255u) * inv + (src & 255u) * a + 128u;
    r = (r + (r >> 8)) >> 8;
    g = (g + (g >> 8)) >> 8;
    b = (b + (b >> 8)) >> 8;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

void ov_text_draw(const Surf *s, HDC dc, const WCHAR *text, int len, POINT pos, int px, uint32_t color, int style)
{
    if (len <= 0 || !text)
        return;
    int px_spec = (px & 0xFFFF) | ((style & TEXT_FONT_MASK) << 16);
    if (!(style & TEXT_SHADOW) || !s || !s->px) {
        text_draw(dc, text, len, pos, px_spec, color);
        GdiFlush();
        return;
    }
    RECT box = text_box(text, len, pos, px_spec, NULL, NULL);
    box = rect_inflate(box, ov_text_pad(px, style));
    RECT dst = rect_isect(box, s->clip);
    if (rect_empty(&dst))
        return;
    HFONT font = get_font(px, style & TEXT_FONT_MASK);
    if (!font)
        return;
    int r, ox, oy;
    text_shadow_params(px, &r, &ox, &oy);
    int pad_l = 2 * r + ox, pad_t = 2 * r + oy, pad_r = 2 * r, pad_b = 2 * r;
    unsigned k = (unsigned)(2 * r + 1);
    unsigned inv = ((1u << 20) + (k >> 1)) / k;
    unsigned luma = (((color >> 16) & 255u) * 77u + ((color >> 8) & 255u) * 150u + (color & 255u) * 29u) >> 8;
    bool light_shadow = luma < 56u;
    uint32_t srgb = light_shadow ? 0xFFFFFFu : 0x000000u;
    unsigned amb_mul = light_shadow ? 135u : luma >= 180u ? 90u : 46u;
    unsigned drp_mul = light_shadow ? 145u : luma >= 180u ? 185u : 150u;
    for (int ty = dst.top; ty < dst.bottom; ty += TEXT_TILE_H) {
        int th = MINI(TEXT_TILE_H, dst.bottom - ty);
        for (int tx = dst.left; tx < dst.right; tx += TEXT_TILE_W) {
            int tw = MINI(TEXT_TILE_W, dst.right - tx);
            int wl = tx - pad_l, wt = ty - pad_t;
            int ww = tw + pad_l + pad_r, wh = th + pad_t + pad_b;
            if (!ensure_text_scratch(ww, wh)) {
                text_draw(dc, text, len, pos, px_spec, color);
                GdiFlush();
                return;
            }
            for (int y = 0; y < wh; ++y)
                memset(text_scratch.dib.px + (size_t)y * text_scratch.dib.w, 0, (size_t)ww * 4);
            HGDIOBJ old = SelectObject(text_scratch.dib.dc, font);
            SetBkMode(text_scratch.dib.dc, TRANSPARENT);
            SetTextColor(text_scratch.dib.dc, RGB(255, 255, 255));
            SetViewportOrgEx(text_scratch.dib.dc, -wl, -wt, NULL);
            RECT draw_rc = {pos.x, pos.y, pos.x + 32000, pos.y + 32000};
            DrawTextW(text_scratch.dib.dc, text, len, &draw_rc, DT_LEFT | DT_TOP | DT_NOPREFIX | DT_NOCLIP);
            SetViewportOrgEx(text_scratch.dib.dc, 0, 0, NULL);
            SelectObject(text_scratch.dib.dc, old);
            GdiFlush();
            uint8_t *a0 = text_scratch.a0, *a1 = text_scratch.a1;
            uint8_t *btmp = (uint8_t *)text_scratch.dib.px;
            unsigned any = 0;
            for (int y = 0; y < wh; ++y) {
                const uint32_t *row = text_scratch.dib.px + (size_t)y * text_scratch.dib.w;
                uint8_t *out = a0 + (size_t)y * ww;
                for (int x = 0; x < ww; ++x) {
                    uint8_t v = (uint8_t)(row[x] & 255u);
                    out[x] = v;
                    any |= v;
                }
            }
            if (!any)
                continue;
            box_h(a0, a1, ww, wh, r, inv);
            box_v(a1, btmp, ww, wh, r, inv);
            box_h(btmp, a1, ww, wh, r, inv);
            box_v(a1, btmp, ww, wh, r, inv);
            for (int y = 0; y < th; ++y) {
                int wy = y + pad_t;
                const uint8_t *grow = a0 + (size_t)wy * ww + pad_l;
                const uint8_t *arow = btmp + (size_t)wy * ww + pad_l;
                const uint8_t *drow = btmp + (size_t)(wy - oy) * ww + (pad_l - ox);
                uint32_t *out = surf_at(s, tx, ty + y);
                for (int x = 0; x < tw; ++x) {
                    unsigned g = grow[x], amb = arow[x], drp = drow[x];
                    if (!(g | amb | drp))
                        continue;
                    uint32_t p = out[x];
                    if (amb | drp) {
                        unsigned ag = MINI(255u, (amb * 5u) >> 2);
                        unsigned dg = MINI(255u, (drp * 5u) >> 2);
                        unsigned sa0 = (ag * amb_mul + 127u) / 255u;
                        unsigned sa1 = (dg * drp_mul + 127u) / 255u;
                        unsigned sa = sa1 + sa0 - (sa1 * sa0 + 127u) / 255u;
                        if (sa)
                            p = blend_rgb(p, srgb, sa);
                    }
                    if (g)
                        p = blend_rgb(p, color, g);
                    out[x] = p | 0xFF000000u;
                }
            }
        }
    }
}
