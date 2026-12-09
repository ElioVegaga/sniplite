/* Pixel sizes for drawing tools. The three presets remain DPI-scaled shortcuts.
 * A custom size is stored on the annotation, including when it equals a preset. */
#include "ov_style.h"

int tool_px(int tool, int preset);
int prop_tool(void);
int nearest_size_preset(void);
bool anno_copy(void *copy, const void *source);
bool op_push(int kind, int index, void *old);
void text_caret_create(void);

static struct {
    int custom[T_LAST + 1];
    int remainder, last_tool, last_pick;
    unsigned wheel_version;
    bool saved_drag, random_mosaic;
    RECT slider;
} sizes;

static int ov_int(int offset)
{
    return *(int *)(O + offset);
}

static int size_tool(void)
{
    return O[OV_TE_ON] ? T_TEXT : prop_tool();
}

static bool has_pixel_size(int tool)
{
    return (tool >= T_RECT && tool <= T_NUMBER) || tool == T_STAR;
}

static BYTE *size_target(void);

int lens_slider_max(void)
{
    return ov_lens_limit((const OvAnno *)size_target());
}

static int size_min(int tool)
{
    if (tool == T_LENS)
        return LENS_ONE;
    return tool == T_TEXT ? 6 : tool == T_NUMBER ? 4 : tool == T_MOSAIC ? 2 : 1;
}

static int size_max(int tool)
{
    if (tool == T_LENS) {
        int maximum = lens_slider_max();
        return MAXI(LENS_ONE, maximum);
    }
    /* Always include the original largest preset, even on a high DPI monitor. */
    int limit = tool == T_TEXT ? 144 : tool == T_MARKER ? 96 : 64;
    return MAXI(limit, tool_px(tool, 2));
}

static BYTE *size_target(void)
{
    if (O[OV_HAS_ACT] && ov_int(OV_DRAG) == DR_DRAW)
        return O + OV_ACT;
    int pick = ov_int(OV_PICK);
    if (pick < 0 || pick >= ov_int(OV_NANN))
        return NULL;
    return *(BYTE **)(O + OV_ANN) + (size_t)pick * AN_BYTES;
}

static int lens_value(const BYTE *target, int maximum)
{
    int value = target ? *(const int *)(target + AN_SIZE) : sizes.custom[T_LENS];
    if (!value)
        value = LENS_DEFAULT;
    return maximum > 0 ? CLAMPI(value, LENS_ONE, maximum) : value;
}

void size_reset(void)
{
    memset(&sizes, 0, sizeof sizes);
}

int size_new(int tool, BYTE *custom)
{
    if (tool == T_LENS) {
        *custom = true;
        return sizes.custom[tool] ? sizes.custom[tool] : LENS_DEFAULT;
    }
    int value = has_pixel_size(tool) ? sizes.custom[tool] : 0;
    *custom = value != 0;
    return value ? value : tool_px(tool, ov_int(OV_SIZE_IDX));
}

int size_value(void)
{
    if (O[OV_TE_ON])
        return ov_int(OV_TE_PX);
    BYTE *target = size_target();
    if (target && *(int *)(target + AN_TOOL) == T_LENS)
        return lens_value(target, lens_slider_max());
    if (target)
        return *(int *)(target + AN_SIZE);
    BYTE unused;
    return size_new(ov_int(OV_TOOL), &unused);
}

int prop_size_idx(void)
{
    if (size_tool() == T_LENS)
        return 3;
    bool manual;
    if (O[OV_TE_ON])
        manual = O[OV_TE_CUSTOM];
    else {
        BYTE *target = size_target();
        manual = target ? target[AN_CUSTOM] : sizes.custom[ov_int(OV_TOOL)] != 0;
    }
    return manual ? 3 : nearest_size_preset();
}

static bool adjust_size(int value, int preset)
{
    int tool = size_tool();
    if (tool == T_LENS ? lens_slider_max() <= 0 : !has_pixel_size(tool))
        return false;
    bool custom = preset < 0;
    if (custom)
        value = CLAMPI(value, size_min(tool), size_max(tool));
    BYTE *target = size_target();
    if (size_value() == value && (!target || *(int *)(target + AN_SIZE) == value) &&
        prop_size_idx() == (custom ? 3 : preset) &&
        sizes.custom[tool] == (custom ? value : 0) && (custom || ov_int(OV_SIZE_IDX) == preset))
        return true;
    if (O[OV_TE_ON]) {
        if (ov_int(OV_TE_PX) != value) {
            *(int *)(O + OV_TE_PX) = value;
            DestroyCaret();
            text_caret_create();
        }
        O[OV_TE_CUSTOM] = custom;
    } else if (target && (*(int *)(target + AN_SIZE) != value || target[AN_CUSTOM] != custom)) {
        bool dragging = ov_int(OV_DRAG) == DR_SLIDER;
        if (target != O + OV_ACT && !(dragging && sizes.saved_drag)) {
            /* op_push takes ownership of the copy, including on failure. */
            _Alignas(8) BYTE before[AN_BYTES];
            if (!anno_copy(before, target) || !op_push(OP_EDIT, ov_int(OV_PICK), before))
                return true;
            sizes.saved_drag = dragging;
        }
        *(int *)(target + AN_SIZE) = value;
        target[AN_CUSTOM] = custom;
    }
    sizes.custom[tool] = custom ? value : 0;
    if (!custom)
        *(int *)(O + OV_SIZE_IDX) = preset;
    ++*(unsigned *)(O + OV_ACT_VER);
    return true;
}

bool size_preset(int preset)
{
    int tool = size_tool();
    if (tool == T_LENS)
        return true;
    if (!has_pixel_size(tool))
        return false;
    sizes.remainder = 0;
    return adjust_size(tool_px(tool, preset), preset);
}

/* 0 uses the optical zoom controls, 1 consumed a fraction, 2 changed the width. */
int size_wheel(int delta)
{
    int tool = size_tool(), pick = ov_int(OV_PICK);
    if (tool != T_LENS && !has_pixel_size(tool))
        return false;
    unsigned version = *(unsigned *)(O + OV_ACT_VER);
    if (sizes.last_tool != tool || sizes.last_pick != pick || sizes.wheel_version != version) {
        sizes.wheel_version = version;
        sizes.last_tool = tool;
        sizes.last_pick = pick;
        sizes.remainder = 0;
    }
    int amount = sizes.remainder + delta;
    sizes.remainder = amount % WHEEL_DELTA;
    if (!(amount / WHEEL_DELTA))
        return 1;
    int step = tool == T_LENS ? LENS_STEP : 1;
    adjust_size(size_value() + amount / WHEEL_DELTA * step, -1);
    sizes.wheel_version = *(unsigned *)(O + OV_ACT_VER);
    return version == sizes.wheel_version ? 1 : 2;
}

static int lens_track_length(int button) { return MAXI(1, button * 12 / 5); }

static void slider_track(const RECT *r, int tool, int *left, int *right)
{
    int pad = MAXI(1, (r->bottom - r->top) / 3);
    *left = r->left + pad;
    *right = MAXI(*left + 1, r->right - pad - 1);
    if (tool == T_LENS) {
        int button = r->bottom - r->top;
        *left = r->left + MAXI(1, button / 5);
        *right = MINI(r->right - 1, *left + lens_track_length(button));
    }
}

void size_slider_move(int x)
{
    int left, right, tool = size_tool();
    if (tool != T_LENS && !has_pixel_size(tool))
        return;
    slider_track(&sizes.slider, tool, &left, &right);
    int lo = size_min(tool), hi = size_max(tool);
    adjust_size(lo + MulDiv(CLAMPI(x, left, right) - left, hi - lo, right - left), -1);
}

void size_slider_begin(int x)
{
    ToolbarItem items[BAR_ITEM_CAP];
    int n = tb_items(O + OV_VIS, items);
    for (int i = 0; i < n; i++) {
        if (items[i].id == B_FINE) {
            sizes.slider = items[i].rect;
            if (size_tool() == T_LENS) {
                int left, right;
                slider_track(&sizes.slider, T_LENS, &left, &right);
                if (lens_slider_max() <= 0 || x > right + (sizes.slider.bottom - sizes.slider.top) / 4)
                    return;
            }
            sizes.saved_drag = false;
            sizes.remainder = 0;
            *(int *)(O + OV_DRAG) = DR_SLIDER;
            size_slider_move(x);
            return;
        }
    }
}

static void zoom_text(WCHAR *text, int value)
{
    int fraction = value % LENS_ONE;
    if (fraction % 10)
        wsprintfW(text, L"%d.%03d\x00d7", value / LENS_ONE, fraction);
    else if (fraction % 100)
        wsprintfW(text, L"%d.%02d\x00d7", value / LENS_ONE, fraction / 10);
    else if (fraction)
        wsprintfW(text, L"%d.%d\x00d7", value / LENS_ONE, fraction / 100);
    else
        wsprintfW(text, L"%d\x00d7", value / LENS_ONE);
}

/* For a lens both numbers are visible, including above 65x. The compact
 * toolbar cache stores a revision instead of truncating either fixed-point value. */
int size_visual_key(void)
{
    if (size_tool() != T_LENS)
        return size_value();
    static unsigned short revision;
    static int previous_value, previous_maximum;
    int maximum = lens_slider_max();
    int value = lens_value(size_target(), maximum);
    if (value != previous_value || maximum != previous_maximum) {
        previous_value = value;
        previous_maximum = maximum;
        ++revision;
    }
    return revision;
}

static void lens_slider_text(WCHAR *text, int value, int maximum)
{
    zoom_text(text, value);
    if (maximum) {
        lstrcatW(text, L" / ");
        zoom_text(text + lstrlenW(text), maximum);
    }
}

void ensure_ui_font(void);
SIZE text_size(HFONT font, const WCHAR *text, int count);

/* Measure only when the caption or font changes. Leave the hit map and the
 * palette stationary during a drag, even when the factor gains a digit. */
static struct {
    HFONT font;
    const WCHAR *status;
    int value, maximum, width;
} lens_caption;

static int lens_caption_width(int value, int maximum)
{
    HFONT font;
    ensure_ui_font();
    memcpy(&font, O + OV_FONT_UI, sizeof font);
    const WCHAR *status = maximum == LENS_NO_ROOM ? T(LENS_SPACE) : NULL;
    if (lens_caption.font != font || lens_caption.value != value ||
        lens_caption.maximum != maximum || lens_caption.status != status || !lens_caption.width) {
        WCHAR caption[48];
        if (!status)
            lens_slider_text(caption, value, maximum);
        const WCHAR *text = status ? status : caption;
        lens_caption.width = text_size(font, text, lstrlenW(text)).cx;
        lens_caption.font = font;
        lens_caption.value = value;
        lens_caption.maximum = maximum;
        lens_caption.status = status;
    }
    return lens_caption.width;
}

int lens_row_width(int button, int pad)
{
    int fixed = 9 * button + 2 * pad; /* eight swatches, one sampler and the outer margins */
    if (ov_int(OV_DRAG) == DR_SLIDER && sizes.slider.bottom - sizes.slider.top == button)
        return fixed + sizes.slider.right - sizes.slider.left;
    int maximum = lens_slider_max();
    int text = lens_caption_width(lens_value(size_target(), maximum), maximum);
    int gap = MAXI(1, button / 5);
    int width = text + 2 * gap;
    if (maximum != LENS_NO_ROOM)
        width += lens_track_length(button) + gap;
    return fixed + CLAMPI(width, button, button * LENS_SLIDER_UNITS);
}

void draw_text_in(const RECT *band, const RECT *rect, const WCHAR *text, uint32_t color);

void size_slider_paint(const Surf *surf, const RECT *r, int value, const RECT *band)
{
    int left, right, tool = size_tool();
    if (tool != T_LENS && !has_pixel_size(tool))
        return;
    slider_track(r, tool, &left, &right);
    int lo = size_min(tool), hi;
    if (tool == T_LENS) {
        hi = lens_slider_max();
        if (hi == LENS_NO_ROOM) {
            bool narrow = lens_caption_width(value, hi) > r->right - r->left;
            draw_text_in(band, r, narrow ? T(LENS_SPACE_SHORT) : T(LENS_SPACE), ui_pal[P_ICON]);
            GdiFlush();
            return;
        }
        value = lens_value(size_target(), hi);
        int gap = MAXI(1, (r->bottom - r->top) / 5);
        RECT label = {right + gap, r->top, r->right - gap, r->bottom};
        WCHAR text[48];
        if (lens_caption_width(value, hi) > label.right - label.left + 1)
            zoom_text(text, value);
        else
            lens_slider_text(text, value, hi);
        draw_text_in(band, &label, text, ui_pal[P_ICON]);
        GdiFlush();
    } else
        hi = size_max(tool);
    bool enabled = hi > lo;
    float x = left + (enabled ? MulDiv(CLAMPI(value, lo, hi) - lo, right - left, hi - lo) : 0) + .5f;
    float y = (r->top + r->bottom) * .5f;
    float radius = MAXI(2, (r->bottom - r->top) / 6);
    d_line(surf, left + .5f, y, right + .5f, y, MAXI(1, (r->bottom - r->top) / 13), ui_pal[P_EDGE], 255);
    d_line(surf, left + .5f, y, x, y, MAXI(1, (r->bottom - r->top) / 13), ui_pal[P_ICON], 255);
    d_disc(surf, x, y, radius, ui_pal[enabled ? P_ICON : P_ICON_OFF], 255);
}

const WCHAR *size_tip(void)
{
    static WCHAR text[128];
    if (size_tool() == T_LENS) {
        int maximum = lens_slider_max();
        if (maximum == LENS_NO_ROOM)
            return T(LENS_SPACE);
        lens_slider_text(text, lens_value(size_target(), maximum), maximum);
        return text;
    }
    wsprintfW(text, L"%s  %d px", T(P_FINE_SIZE), size_value());
    return text;
}
