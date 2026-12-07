/* Pixel sizes for drawing tools. The three presets remain DPI-scaled shortcuts.
 * A custom size is stored on the annotation, including when it equals a preset. */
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
    return tool >= T_RECT && tool <= T_NUMBER;
}

static int size_min(int tool)
{
    return tool == T_TEXT ? 6 : tool == T_NUMBER ? 4 : tool == T_MOSAIC ? 2 : 1;
}

static int size_max(int tool)
{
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

void size_reset(void)
{
    memset(&sizes, 0, sizeof sizes);
}

int size_new(int tool, BYTE *custom)
{
    int value = has_pixel_size(tool) ? sizes.custom[tool] : 0;
    *custom = value != 0;
    return value ? value : tool_px(tool, ov_int(OV_SIZE_IDX));
}

int size_value(void)
{
    if (O[OV_TE_ON])
        return ov_int(OV_TE_PX);
    BYTE *target = size_target();
    if (target)
        return *(int *)(target + AN_SIZE);
    BYTE unused;
    return size_new(ov_int(OV_TOOL), &unused);
}

int prop_size_idx(void)
{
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
    if (!has_pixel_size(tool))
        return false;
    bool custom = preset < 0;
    if (custom)
        value = CLAMPI(value, size_min(tool), size_max(tool));
    BYTE *target = size_target();
    if (size_value() == value && prop_size_idx() == (custom ? 3 : preset) &&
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
    if (!has_pixel_size(tool))
        return false;
    sizes.remainder = 0;
    return adjust_size(tool_px(tool, preset), preset);
}

/* 0 uses the optical zoom controls, 1 consumed a fraction, 2 changed the width. */
int size_wheel(int delta)
{
    int tool = size_tool(), pick = ov_int(OV_PICK);
    if (!has_pixel_size(tool))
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
    adjust_size(size_value() + amount / WHEEL_DELTA, -1);
    sizes.wheel_version = *(unsigned *)(O + OV_ACT_VER);
    return version == sizes.wheel_version ? 1 : 2;
}

static void slider_track(const RECT *r, int *left, int *right)
{
    int pad = MAXI(1, (r->bottom - r->top) / 3);
    *left = r->left + pad;
    *right = MAXI(*left + 1, r->right - pad - 1);
}

void size_slider_move(int x)
{
    int left, right, tool = size_tool();
    if (!has_pixel_size(tool))
        return;
    slider_track(&sizes.slider, &left, &right);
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
            sizes.saved_drag = false;
            sizes.remainder = 0;
            *(int *)(O + OV_DRAG) = DR_SLIDER;
            size_slider_move(x);
            return;
        }
    }
}

void size_slider_paint(const Surf *surf, const RECT *r, int value)
{
    int left, right, tool = size_tool();
    if (!has_pixel_size(tool))
        return;
    slider_track(r, &left, &right);
    int lo = size_min(tool), hi = size_max(tool);
    float x = left + MulDiv(CLAMPI(value, lo, hi) - lo, right - left, hi - lo) + .5f;
    float y = (r->top + r->bottom) * .5f;
    float radius = MAXI(2, (r->bottom - r->top) / 6);
    d_line(surf, left + .5f, y, right + .5f, y, MAXI(1, (r->bottom - r->top) / 13), ui_pal[P_EDGE], 255);
    d_line(surf, left + .5f, y, x, y, MAXI(1, (r->bottom - r->top) / 13), ui_pal[P_ICON], 255);
    d_disc(surf, x, y, radius, ui_pal[P_ICON], 255);
}

const WCHAR *size_tip(void)
{
    static WCHAR text[128];
    wsprintfW(text, L"%s  %d px", T(P_FINE_SIZE), size_value());
    return text;
}
