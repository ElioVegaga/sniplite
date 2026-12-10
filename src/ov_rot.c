/* Rotated capture selection: the selection remains a rectangle (never arbitrary
 * shape, never mirrored) in a rotated right-handed coordinate system (det = +1). */
#include "ov_rot.h"
#include "ov_layout.inc"
#include <xmmintrin.h>

extern uint8_t O[OV_BYTES];
extern void sel_changed(void);
extern bool canvas_rebuild(void);
extern int S(float v);
extern void pr_dim_xform(const float m[24]);
extern void pr_frame_xform(const float m[24]);
extern void pr_handles_xform(const float m[48], int n);
extern void pr_handles_clear_xform(void);
extern void pr_dim(RECT bright);
extern int pr_gen;

#define PI_F 3.14159265358979323846f
#define HALF_PI_F (PI_F * 0.5f)
#define QUARTER_PI_F (PI_F * 0.25f)
#define SNAP_90_RAD (5.0f * PI_F / 180.0f)

static inline int ov_i32(int off) { int v; memcpy(&v, O + off, 4); return v; }
static inline void ov_set_i32(int off, int v) { memcpy(O + off, &v, 4); }
static inline float ov_f32(int off) { float v; memcpy(&v, O + off, 4); return v; }
static inline RECT ov_rect(int off) { RECT r; memcpy(&r, O + off, sizeof r); return r; }
static inline void ov_set_rect(int off, RECT r) { memcpy(O + off, &r, sizeof r); }
static inline POINT ov_pt(int off) { POINT p; memcpy(&p, O + off, sizeof p); return p; }
static inline float sqrt_f(float x) { return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(x))); }
static inline float abs_f(float x) { return x < 0.0f ? -x : x; }
static inline int round_f(float x) { return _mm_cvtss_si32(_mm_set_ss(x)); }
static inline int floor_f(float x) { int i = (int)x; return i - (i > x); }
static inline int ceil_f(float x) { int i = (int)x; return i + (i < x); }
static inline float clamp_f(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static inline void sincos_f(float a, float *s, float *c)
{
    double sd, cd;
    __asm__("fsincos" : "=t"(cd), "=u"(sd) : "0"((double)a));
    *s = (float)sd;
    *c = (float)cd;
}

static inline float atan2_f(float y, float x)
{
    double r;
    __asm__("fpatan" : "=t"(r) : "0"((double)x), "u"((double)y) : "st(1)");
    return (float)r;
}

static float norm_angle(float a)
{
    while (a > PI_F) a -= 2.0f * PI_F;
    while (a <= -PI_F) a += 2.0f * PI_F;
    return a;
}

typedef struct {
    uint32_t ver;
    RECT aabb;
    uint8_t was;
} DirtyState;

uint8_t ov_rotate_on = 1;

static struct {
    float cx, cy, w, h, angle;
    float ux, uy, vx, vy;
    float cx0, cy0, w0, h0, angle0;
    float ptr0;
    float lab_x, lab_y;
    int lab_w, lab_h;
    uint32_t ver, sync_ver;
    int sync_gen;
    DirtyState dirty[2];
    uint8_t valid;
    uint8_t was_rot_sync;
} R;

/* Exact unit axes at multiples of 90 deg avoid rounding drift and keep 90/180/270 lossless. */
static int exact_quadrant(float a)
{
    int q = round_f(a / HALF_PI_F);
    return abs_f(a - (float)q * HALF_PI_F) < 1e-4f ? (q & 3) : -1;
}

static void update_axes(void)
{
    static const float qa[4] = {0.0f, HALF_PI_F, PI_F, -HALF_PI_F};
    static const float qux[4] = {1.0f, 0.0f, -1.0f, 0.0f};
    static const float quy[4] = {0.0f, 1.0f, 0.0f, -1.0f};
    int q = exact_quadrant(R.angle);
    if (q >= 0) {
        R.angle = qa[q];
        R.ux = qux[q];
        R.uy = quy[q];
    } else {
        sincos_f(R.angle, &R.uy, &R.ux);
    }
    /* Right-handed frame: det(u, v) = ux*vy - uy*vx = +1 (never mirrored). */
    R.vx = -R.uy;
    R.vy = R.ux;
}

static void sync_from_sel(void)
{
    RECT s = ov_rect(OV_SEL);
    R.cx = (float)(s.left + s.right) * 0.5f;
    R.cy = (float)(s.top + s.bottom) * 0.5f;
    R.w = (float)MAXI(1, s.right - s.left);
    R.h = (float)MAXI(1, s.bottom - s.top);
    R.angle = 0.0f;
    R.ux = 1.0f; R.uy = 0.0f;
    R.vx = 0.0f; R.vy = 1.0f;
    R.valid = 1;
}

static void rot_half_ext(float *hx, float *hy)
{
    *hx = 0.5f * (R.w * abs_f(R.ux) + R.h * abs_f(R.vx));
    *hy = 0.5f * (R.w * abs_f(R.uy) + R.h * abs_f(R.vy));
}

void ov_rot_aabb(RECT *out)
{
    int vw = ov_i32(OV_SHOT + SHOT_VW), vh = ov_i32(OV_SHOT + SHOT_VH);
    if (!R.valid || R.angle == 0.0f) {
        *out = ov_rect(OV_SEL);
        return;
    }
    float hx, hy;
    rot_half_ext(&hx, &hy);
    int l = CLAMPI(floor_f(R.cx - hx), 0, vw);
    int t = CLAMPI(floor_f(R.cy - hy), 0, vh);
    int r = CLAMPI(ceil_f(R.cx + hx), 0, vw);
    int b = CLAMPI(ceil_f(R.cy + hy), 0, vh);
    if (r <= l) { l = CLAMPI(l, 0, MAXI(0, vw - 1)); r = MINI(vw, l + 1); }
    if (b <= t) { t = CLAMPI(t, 0, MAXI(0, vh - 1)); b = MINI(vh, t + 1); }
    *out = (RECT){l, t, r, b};
}

static void bump_ver(void)
{
    R.ver++;
    ov_set_i32(OV_ACT_VER, ov_i32(OV_ACT_VER) + 1);
}

static void commit_rot(void)
{
    int vw = ov_i32(OV_SHOT + SHOT_VW), vh = ov_i32(OV_SHOT + SHOT_VH);
    RECT r;
    if (R.angle == 0.0f) {
        int w = MAXI(1, round_f(R.w)), h = MAXI(1, round_f(R.h));
        int l = CLAMPI(round_f(R.cx - w * 0.5f), 0, MAXI(0, vw - w));
        int t = CLAMPI(round_f(R.cy - h * 0.5f), 0, MAXI(0, vh - h));
        r = (RECT){l, t, MINI(vw, MAXI(l + 1, l + w)), MINI(vh, MAXI(t + 1, t + h))};
    } else {
        ov_rot_aabb(&r);
    }
    ov_set_rect(OV_SEL, r);
    bump_ver();
    sel_changed();
}

void ov_rot_reset(void)
{
    R.angle = 0.0f;
    R.ux = 1.0f; R.uy = 0.0f;
    R.vx = 0.0f; R.vy = 1.0f;
    R.valid = (uint8_t)(ov_i32(OV_PHASE) == PH_EDIT);
    if (R.valid)
        sync_from_sel();
    R.ver++;
}

bool ov_rot_active(void) { return ov_i32(OV_PHASE) == PH_EDIT && R.valid && R.angle != 0.0f; }
bool ov_rot_show_arrow(void) { return ov_i32(OV_PHASE) == PH_EDIT && R.valid && (ov_i32(OV_DRAG) == DR_ROTATE || R.angle != 0.0f); }
uint32_t ov_rot_ver(void) { return R.ver; }
int ov_rot_out_w(void) { return R.valid ? MAXI(1, round_f(R.w)) : (ov_rect(OV_SEL).right - ov_rect(OV_SEL).left); }
int ov_rot_out_h(void) { return R.valid ? MAXI(1, round_f(R.h)) : (ov_rect(OV_SEL).bottom - ov_rect(OV_SEL).top); }

static void to_local(float px, float py, float *lx, float *ly)
{
    float dx = px - R.cx, dy = py - R.cy;
    *lx = dx * R.ux + dy * R.uy;
    *ly = dx * R.vx + dy * R.vy;
}

bool ov_rot_has(POINT p)
{
    if (!ov_rot_active()) {
        RECT s = ov_rect(OV_SEL);
        return rect_has(&s, p.x, p.y);
    }
    float lx, ly;
    to_local((float)p.x + 0.5f, (float)p.y + 0.5f, &lx, &ly);
    return abs_f(lx) <= R.w * 0.5f && abs_f(ly) <= R.h * 0.5f;
}

static int handle_tol(void) { return ((S(7.0f) | 1) >> 1) + S(3.0f); }

int ov_rot_hit_edges(POINT p)
{
    if (!ov_rot_active())
        return 0;
    float lx, ly;
    to_local((float)p.x, (float)p.y, &lx, &ly);
    float hw = R.w * 0.5f, hh = R.h * 0.5f, tol = (float)handle_tol();
    for (int j = -1; j <= 1; j++) {
        if (abs_f(ly - (float)j * hh) > tol) continue;
        for (int i = -1; i <= 1; i++) {
            if (!i && !j) continue;
            if (abs_f(lx - (float)i * hw) <= tol)
                return (i < 0 ? EDGE_L : i > 0 ? EDGE_R : 0) |
                       (j < 0 ? EDGE_T : j > 0 ? EDGE_B : 0);
        }
    }
    if (ov_i32(OV_TOOL) != T_NONE)
        return 0;
    float t = (float)S(4.0f);
    int e = 0;
    if (ly >= -hh - t && ly < hh + t) {
        if (abs_f(lx + hw) <= t) e |= EDGE_L;
        else if (abs_f(lx - hw) <= t) e |= EDGE_R;
    }
    if (lx >= -hw - t && lx < hw + t) {
        if (abs_f(ly + hh) <= t) e |= EDGE_T;
        else if (abs_f(ly - hh) <= t) e |= EDGE_B;
    }
    return e;
}

bool ov_rot_label_has(POINT p)
{
    if (!ov_rot_active()) {
        RECT lab = ov_rect(OV_VIS + VIS_LABEL);
        return rect_has(&lab, p.x, p.y);
    }
    if (R.lab_w <= 0 || R.lab_h <= 0)
        return false;
    float lx, ly;
    to_local((float)p.x + 0.5f, (float)p.y + 0.5f, &lx, &ly);
    return lx >= R.lab_x && lx <= R.lab_x + (float)R.lab_w &&
           ly >= R.lab_y && ly <= R.lab_y + (float)R.lab_h;
}

bool ov_rot_hit(POINT p)
{
    if (!ov_rotate_on || ov_i32(OV_PHASE) != PH_EDIT || ov_rot_has(p) || ov_rot_label_has(p))
        return false;
    if (ov_i32(OV_TOOL) == T_NONE)
        return true;
    if (!R.valid) sync_from_sel();
    float lx, ly;
    to_local((float)p.x, (float)p.y, &lx, &ly);
    float cx_d = abs_f(lx) - R.w * 0.5f, cy_d = abs_f(ly) - R.h * 0.5f;
    float lim = (float)(handle_tol() + S(16.0f));
    return cx_d * cx_d + cy_d * cy_d <= lim * lim;
}

HCURSOR ov_rot_edge_cursor(int e)
{
    static const int off[4] = {OV_C_WE, OV_C_NWSE, OV_C_NS, OV_C_NESW};
    HCURSOR hc;
    if (e & (END_A | END_B)) {
        memcpy(&hc, O + OV_C_MOVE, 8);
        return hc;
    }
    int base = 2;
    if ((e & (EDGE_L | EDGE_T)) == (EDGE_L | EDGE_T) || (e & (EDGE_R | EDGE_B)) == (EDGE_R | EDGE_B))
        base = 1;
    else if ((e & (EDGE_R | EDGE_T)) == (EDGE_R | EDGE_T) || (e & (EDGE_L | EDGE_B)) == (EDGE_L | EDGE_B))
        base = 3;
    else if (e & (EDGE_L | EDGE_R))
        base = 0;
    int step = ov_rot_active() ? round_f(R.angle / QUARTER_PI_F) : 0;
    memcpy(&hc, O + off[(base + step) & 3], 8);
    return hc;
}

/* Crisp DPI-scaled Nomacs-style curved double-headed rotate arrow cursor (24x24 2bpp). */
HCURSOR ov_rot_cursor(void)
{
    static const uint8_t bits[24 * 6] = {
        0x00,0x50,0x05,0x00,0x00,0x00, 0x00,0xd0,0x07,0x00,0x00,0x00,
        0x00,0xe4,0x57,0x15,0x00,0x00, 0x00,0xe4,0xbe,0x6b,0x01,0x00,
        0x00,0xe4,0xff,0xff,0x16,0x00, 0x00,0xf4,0xff,0xfe,0x5f,0x00,
        0x00,0xf4,0xff,0x96,0x7f,0x00, 0x00,0x94,0xaa,0x41,0xbe,0x01,
        0x00,0x00,0x54,0x00,0xf9,0x01, 0x00,0x00,0x00,0x00,0xf4,0x06,
        0x00,0x00,0x00,0x00,0xf4,0x06, 0x00,0x00,0x00,0x00,0xe4,0x07,
        0x00,0x00,0x00,0x00,0xe4,0x07, 0x00,0x00,0x00,0x00,0xf4,0x06,
        0x00,0x00,0x00,0x00,0xf4,0x06, 0x00,0x00,0x00,0x54,0xf9,0x01,
        0x00,0x00,0x00,0xf9,0xbe,0x01, 0x00,0x00,0x40,0xfe,0x7f,0x00,
        0x00,0x00,0x90,0xff,0x5f,0x00, 0x00,0x00,0xd0,0xff,0x16,0x00,
        0x00,0x00,0x90,0x7f,0x01,0x00, 0x00,0x00,0x40,0xfe,0x01,0x00,
        0x00,0x00,0x00,0xf9,0x06,0x00, 0x00,0x00,0x00,0x94,0x01,0x00,
    };
    static const uint32_t pal[4] = {0, 0xFFFFFFFFu, 0xFF686868u, 0xFF141414u};
    static HCURSOR cached;
    static int cached_side;
    int side = CLAMPI(S(24.0f), 20, 48);
    if (cached && cached_side == side)
        return cached;
    Img im = {0};
    HCURSOR next = NULL;
    if (img_create(&im, side, side)) {
        for (int y = 0; y < side; y++) {
            const uint8_t *row = bits + (y * 24 / side) * 6;
            for (int x = 0; x < side; x++) {
                int sx = x * 24 / side;
                im.px[(size_t)y * side + x] = pal[(row[sx >> 2] >> ((sx & 3) * 2)) & 3u];
            }
        }
        HBITMAP mask = CreateBitmap(side, side, 1, 1, NULL);
        if (mask) {
            SelectObject(im.dc, im.old);
            im.old = NULL;
            ICONINFO ii = {FALSE, (DWORD)(side / 2), (DWORD)(side / 2), mask, im.bmp};
            next = CreateIconIndirect(&ii);
            DeleteObject(mask);
        }
        img_destroy(&im);
    }
    if (!next) {
        HCURSOR arr;
        memcpy(&arr, O + OV_C_ARROW, 8);
        return arr;
    }
    HCURSOR old = cached;
    cached = next;
    cached_side = side;
    if (old) {
        if (GetCursor() == old) SetCursor(next);
        DestroyCursor(old);
    }
    return next;
}

void ov_rot_drag_save(void)
{
    if (!R.valid || R.angle == 0.0f)
        sync_from_sel();
    R.cx0 = R.cx; R.cy0 = R.cy;
    R.w0 = R.w; R.h0 = R.h;
    R.angle0 = R.angle;
}

void ov_rot_begin(POINT p)
{
    ov_rot_drag_save();
    R.ptr0 = atan2_f((float)p.y - R.cy0, (float)p.x - R.cx0);
    ov_set_i32(OV_DRAG, DR_ROTATE);
    bump_ver();
}

void ov_rot_update(POINT p)
{
    float dx = (float)p.x - R.cx0, dy = (float)p.y - R.cy0;
    if (dx * dx + dy * dy < 4.0f)
        return;
    float raw = norm_angle(R.angle0 + (atan2_f(dy, dx) - R.ptr0));
    float a = raw;
    if (GetKeyState(VK_SHIFT) < 0) {
        /* Force 45-degree increments relative to the screen's original orientation (0 deg). */
        a = norm_angle((float)round_f(raw / QUARTER_PI_F) * QUARTER_PI_F);
    } else if (GetKeyState(VK_MENU) >= 0) {
        /* Default magnetic snap near multiples of 90 degrees (0, +/-90, 180). */
        float near90 = (float)round_f(raw / HALF_PI_F) * HALF_PI_F;
        if (abs_f(raw - near90) <= SNAP_90_RAD)
            a = norm_angle(near90);
    }
    R.cx = R.cx0; R.cy = R.cy0;
    R.w = R.w0; R.h = R.h0;
    R.angle = a;
    update_axes();
    commit_rot();
}

void ov_rot_end(void)
{
    ov_set_i32(OV_DRAG, DR_NONE);
    bump_ver();
}

void ov_rot_cancel(void)
{
    R.cx = R.cx0; R.cy = R.cy0;
    R.w = R.w0; R.h = R.h0;
    R.angle = R.angle0;
    update_axes();
    commit_rot();
}

bool ov_rot_move(POINT p)
{
    if (!ov_rot_active())
        return false;
    POINT d0 = ov_pt(OV_DRAG0);
    float ncx = R.cx0 + (float)(p.x - d0.x), ncy = R.cy0 + (float)(p.y - d0.y);
    float vw = (float)ov_i32(OV_SHOT + SHOT_VW), vh = (float)ov_i32(OV_SHOT + SHOT_VH);
    float hx, hy;
    rot_half_ext(&hx, &hy);
    ncx = 2.0f * hx <= vw ? clamp_f(ncx, hx, vw - hx) : clamp_f(ncx, 0.0f, vw);
    ncy = 2.0f * hy <= vh ? clamp_f(ncy, hy, vh - hy) : clamp_f(ncy, 0.0f, vh);
    if (ncx != R.cx || ncy != R.cy) {
        R.cx = ncx; R.cy = ncy;
        commit_rot();
    }
    return true;
}

bool ov_rot_resize(POINT p)
{
    if (!ov_rot_active())
        return false;
    POINT d0 = ov_pt(OV_DRAG0);
    float sdx = (float)(p.x - d0.x), sdy = (float)(p.y - d0.y);
    float du = sdx * R.ux + sdy * R.uy, dv = sdx * R.vx + sdy * R.vy;
    float l = -R.w0 * 0.5f, r = R.w0 * 0.5f, t = -R.h0 * 0.5f, b = R.h0 * 0.5f;
    int e = ov_i32(OV_EDGES);
    if (e & EDGE_L) l += du;
    if (e & EDGE_R) r += du;
    if (e & EDGE_T) t += dv;
    if (e & EDGE_B) b += dv;
    /* Crossing an edge past its opposite normalizes bounds without flipping axes (never mirrors). */
    if (l > r) { float tmp = l; l = r; r = tmp; }
    if (t > b) { float tmp = t; t = b; b = tmp; }
    if (r - l < 1.0f) r = l + 1.0f;
    if (b - t < 1.0f) b = t + 1.0f;
    float ml = (l + r) * 0.5f, mt = (t + b) * 0.5f;
    float vw = (float)ov_i32(OV_SHOT + SHOT_VW), vh = (float)ov_i32(OV_SHOT + SHOT_VH);
    R.cx = clamp_f(R.cx0 + ml * R.ux + mt * R.vx, 0.0f, vw);
    R.cy = clamp_f(R.cy0 + ml * R.uy + mt * R.vy, 0.0f, vh);
    R.w = r - l; R.h = b - t;
    commit_rot();
    return true;
}

bool ov_rot_arrow(int dx, int dy, bool ctrl, bool shift)
{
    if (!ov_rot_active())
        return false;
    float vw = (float)ov_i32(OV_SHOT + SHOT_VW), vh = (float)ov_i32(OV_SHOT + SHOT_VH);
    if (!ctrl) {
        R.cx = clamp_f(R.cx + (float)dx, 0.0f, vw);
        R.cy = clamp_f(R.cy + (float)dy, 0.0f, vh);
    } else {
        float step = shift ? -1.0f : 1.0f;
        if (dx && (!shift || R.w > 1.0f)) {
            R.w += step;
            R.cx += (float)dx * 0.5f * R.ux;
            R.cy += (float)dx * 0.5f * R.uy;
        }
        if (dy && (!shift || R.h > 1.0f)) {
            R.h += step;
            R.cx += (float)dy * 0.5f * R.vx;
            R.cy += (float)dy * 0.5f * R.vy;
        }
    }
    commit_rot();
    return true;
}

/* ---- Label formatting ------------------------------------------------------------------ */

void ov_rot_label_text(WCHAR *dst, int *out_w, int *out_h)
{
    int w = ov_rot_out_w(), h = ov_rot_out_h();
    *out_w = w;
    *out_h = h;
    int tenths = round_f(R.angle * (1800.0f / PI_F));
    if (tenths == -1800) tenths = 1800;
    int n = wsprintfW(dst, L"%d \x00D7 %d  %s", w, h, tenths < 0 ? L"-" : L"");
    int at = tenths < 0 ? -tenths : tenths;
    if (at % 10 == 0)
        wsprintfW(dst + n, L"%d\x00B0", at / 10);
    else
        wsprintfW(dst + n, L"%d.%d\x00B0", at / 10, at % 10);
}

static void lab_bounds(float lx0, float ly0, float w, float h, RECT *aabb)
{
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (int k = 0; k < 4; k++) {
        float lx = lx0 + ((k & 1) ? w : 0.0f);
        float ly = ly0 + ((k & 2) ? h : 0.0f);
        float wx = R.cx + lx * R.ux + ly * R.vx;
        float wy = R.cy + lx * R.uy + ly * R.vy;
        if (wx < x0) x0 = wx;
        if (wx > x1) x1 = wx;
        if (wy < y0) y0 = wy;
        if (wy > y1) y1 = wy;
    }
    aabb->left = floor_f(x0) - 1;
    aabb->top = floor_f(y0) - 1;
    aabb->right = ceil_f(x1) + 1;
    aabb->bottom = ceil_f(y1) + 1;
}

void ov_rot_place_label(RECT *out, int w, int h, const RECT *mon)
{
    float hw = R.w * 0.5f, hh = R.h * 0.5f, gap = (float)S(4.0f);
    float lx0 = -hw, ly0 = -hh - gap - (float)h;
    RECT bb;
    lab_bounds(lx0, ly0, (float)w, (float)h, &bb);
    if (bb.left < mon->left || bb.top < mon->top || bb.right > mon->right || bb.bottom > mon->bottom) {
        /* If hugging outside the top edge clips the monitor, tuck inside the top-left corner. */
        float ilx = -hw + gap, ily = -hh + gap;
        RECT ibb;
        lab_bounds(ilx, ily, (float)w, (float)h, &ibb);
        if (ibb.left >= mon->left && ibb.top >= mon->top && ibb.right <= mon->right && ibb.bottom <= mon->bottom) {
            lx0 = ilx; ly0 = ily; bb = ibb;
        }
    }
    R.lab_x = lx0; R.lab_y = ly0;
    R.lab_w = w; R.lab_h = h;
    int vw = ov_i32(OV_SHOT + SHOT_VW), vh = ov_i32(OV_SHOT + SHOT_VH);
    RECT cl = {CLAMPI(bb.left, 0, vw), CLAMPI(bb.top, 0, vh),
               CLAMPI(bb.right, 0, vw), CLAMPI(bb.bottom, 0, vh)};
    *out = (cl.right > cl.left && cl.bottom > cl.top) ? cl : (RECT){0, 0, 0, 0};
}

void ov_rot_draw_label(const Surf *s, const WCHAR *text)
{
    int w = R.lab_w, h = R.lab_h;
    if (w <= 0 || h <= 0)
        return;
    RECT cl = rect_isect(ov_rect(OV_VIS + VIS_LABEL), s->clip);
    if (rect_empty(&cl))
        return;
    static Img lim;
    static WCHAR ltxt[80];
    static HFONT lfont;
    HFONT font;
    memcpy(&font, O + OV_FONT_UI, 8);
    if (!lim.px || lim.w != w || lim.h != h || lfont != font || lstrcmpW(ltxt, text) != 0) {
        if (lim.w != w || lim.h != h) {
            img_destroy(&lim);
            if (!img_create(&lim, w, h))
                return;
        }
        memset(lim.px, 0, (size_t)w * h * 4);
        HGDIOBJ old = SelectObject(lim.dc, font);
        SetBkMode(lim.dc, TRANSPARENT);
        SetTextColor(lim.dc, RGB(255, 255, 255));
        RECT tr = {0, 0, w, h};
        DrawTextW(lim.dc, text, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(lim.dc, old);
        GdiFlush();
        /* Collapse ClearType RGB subpixels to monochrome coverage to prevent color fringing when rotated. */
        int n = w * h;
        for (int i = 0; i < n; i++) {
            uint32_t p = lim.px[i];
            lim.px[i] = (((p >> 16) & 255u) * 77u + ((p >> 8) & 255u) * 150u + (p & 255u) * 29u) >> 8;
        }
        lstrcpynW(ltxt, text, COUNTOF(ltxt));
        lfont = font;
    }
    float fw = (float)w, fh = (float)h;
    int mw = w - 1, mh = h - 1;
    for (int y = cl.top; y < cl.bottom; y++) {
        uint32_t *row = surf_at(s, cl.left, y);
        float dy = (float)y + 0.5f - R.cy;
        for (int x = cl.left; x < cl.right; x++, row++) {
            float dx = (float)x + 0.5f - R.cx;
            float fx = dx * R.ux + dy * R.uy - R.lab_x;
            float fy = dx * R.vx + dy * R.vy - R.lab_y;
            float dx_e = fx < fw - fx ? fx : fw - fx;
            float dy_e = fy < fh - fy ? fy : fh - fy;
            float edge = clamp_f(dx_e + 0.5f, 0.0f, 1.0f) * clamp_f(dy_e + 0.5f, 0.0f, 1.0f);
            if (edge <= 1e-3f)
                continue;
            float sx = fx - 0.5f, sy = fy - 0.5f;
            int ix = floor_f(sx), iy = floor_f(sy);
            float tx = sx - (float)ix, ty = sy - (float)iy;
            int x0 = ix < 0 ? 0 : ix > mw ? mw : ix, x1 = ix + 1 < 0 ? 0 : ix + 1 > mw ? mw : ix + 1;
            int y0 = iy < 0 ? 0 : iy > mh ? mh : iy, y1 = iy + 1 < 0 ? 0 : iy + 1 > mh ? mh : iy + 1;
            const uint32_t *r0 = lim.px + (size_t)y0 * w, *r1 = lim.px + (size_t)y1 * w;
            float lum = ((float)r0[x0] * (1.0f - tx) + (float)r0[x1] * tx) * (1.0f - ty) +
                        ((float)r1[x0] * (1.0f - tx) + (float)r1[x1] * tx) * ty;
            int a = round_f((185.0f + (70.0f / 255.0f) * lum) * edge);
            int c = round_f(lum * edge);
            if (c > a) c = a;
            uint32_t dp = *row, uinv = (uint32_t)(255 - a), uc = (uint32_t)c;
            uint32_t rb = ((((dp & 0x00FF00FFu) * uinv + 0x00800080u) >> 8) & 0x00FF00FFu) + (uc | (uc << 16));
            uint32_t ag = ((((dp >> 8) & 0x00FF00FFu) * uinv + 0x00800080u) >> 8) & 0x00FF00FFu;
            *row = rb | ((ag + (uc | ((uint32_t)a << 16))) << 8);
        }
    }
}

/* ---- Up-arrow orientation indicator ---------------------------------------------------- */

static bool arrow_box(RECT *out, float *acx, float *acy, float *r_bg)
{
    if (!ov_rot_show_arrow()) {
        *out = (RECT){0, 0, 0, 0};
        return false;
    }
    bool rotating = ov_i32(OV_DRAG) == DR_ROTATE;
    float m = R.w < R.h ? R.w : R.h;
    float r = rotating ? clamp_f(m * 0.24f, (float)S(10.0f), (float)S(24.0f))
                       : clamp_f(m * 0.16f, (float)S(8.0f), (float)S(14.0f));
    r = clamp_f(r, 4.0f, m * 0.45f);
    float off = rotating ? 0.0f : R.h * 0.5f - r - (float)S(6.0f);
    if (off < 0.0f) off = 0.0f;
    float cx = R.cx - off * R.vx, cy = R.cy - off * R.vy;
    int pad = ceil_f(r) + 3;
    int vw = ov_i32(OV_SHOT + SHOT_VW), vh = ov_i32(OV_SHOT + SHOT_VH);
    RECT rr = {CLAMPI(floor_f(cx) - pad, 0, vw), CLAMPI(floor_f(cy) - pad, 0, vh),
               CLAMPI(ceil_f(cx) + pad, 0, vw), CLAMPI(ceil_f(cy) + pad, 0, vh)};
    if (rr.right <= rr.left || rr.bottom <= rr.top) {
        *out = (RECT){0, 0, 0, 0};
        return false;
    }
    *out = rr;
    if (acx) { *acx = cx; *acy = cy; *r_bg = r; }
    return true;
}

void ov_rot_arrow_rect(RECT *out) { arrow_box(out, NULL, NULL, NULL); }

void ov_rot_draw_arrow(const Surf *s)
{
    RECT ar;
    float acx, acy, r;
    if (!arrow_box(&ar, &acx, &acy, &r))
        return;
    RECT cl = rect_isect(ar, s->clip);
    if (rect_empty(&cl))
        return;
    bool rotating = ov_i32(OV_DRAG) == DR_ROTATE;
    float bg_a = rotating ? 0.65f : 0.53f, fg_a = rotating ? 0.96f : 0.88f, inv_r = 1.0f / r;
    for (int y = cl.top; y < cl.bottom; y++) {
        uint32_t *row = surf_at(s, cl.left, y);
        float dy = (float)y + 0.5f - acy;
        for (int x = cl.left; x < cl.right; x++, row++) {
            float dx = (float)x + 0.5f - acx;
            float rad = sqrt_f(dx * dx + dy * dy);
            if (rad > r + 1.5f) continue;
            float a0 = clamp_f(r + 0.5f - rad, 0.0f, 1.0f) * bg_a;
            /* Filled crisp up-arrow in normalized local coords (pointing toward local -Y = output UP). */
            float u = abs_f(dx * R.ux + dy * R.uy) * inv_r;
            float v = (dx * R.vx + dy * R.vy) * inv_r;
            float dh = u - (v + 0.48f) * 0.92f;
            float d0 = -0.48f - v; if (d0 > dh) dh = d0;
            if (v - 0.02f > dh) dh = v - 0.02f;
            float ds = u - 0.15f;
            if (-v > ds) ds = -v;
            if (v - 0.46f > ds) ds = v - 0.46f;
            float a1 = clamp_f(0.5f - (dh < ds ? dh : ds) * r, 0.0f, 1.0f) * fg_a;
            if (rad > r - 1.4f && rad < r + 0.4f) a1 = clamp_f(a1 + 0.25f, 0.0f, 1.0f);
            float oa = a1 + a0 * (1.0f - a1);
            if (oa <= 1e-3f) continue;
            int a = round_f(oa * 255.0f), inv = 255 - a;
            int c = round_f(a1 * 255.0f + a0 * (1.0f - a1) * 24.0f);
            if (c > a) c = a;
            uint32_t dp = *row, uinv = (uint32_t)inv, uc = (uint32_t)c;
            uint32_t rb = ((((dp & 0x00FF00FFu) * uinv + 0x00800080u) >> 8) & 0x00FF00FFu) + (uc | (uc << 16));
            uint32_t ag = ((((dp >> 8) & 0x00FF00FFu) * uinv + 0x00800080u) >> 8) & 0x00FF00FFu;
            *row = rb | ((ag + (uc | ((uint32_t)a << 16))) << 8);
        }
    }
}

/* ---- Scanline span of rotated box on pixel row y --------------------------------------- */

static bool rot_row_span(int y, int clamp_l, int clamp_r, int *xa, int *xb)
{
    float dy = (float)y + 0.5f - R.cy;
    float ax[2] = {R.ux, R.vx}, ay[2] = {R.uy, R.vy}, he[2] = {R.w * 0.5f, R.h * 0.5f};
    float lo = -1e9f, hi = 1e9f;
    for (int k = 0; k < 2; k++) {
        float c = dy * ay[k];
        if (abs_f(ax[k]) < 1e-6f) {
            if (abs_f(c) > he[k]) return false;
        } else {
            float a = (-he[k] - c) / ax[k], b = (he[k] - c) / ax[k];
            if (a > b) { float t = a; a = b; b = t; }
            if (a > lo) lo = a;
            if (b < hi) hi = b;
        }
    }
    if (lo > hi) return false;
    int x0 = CLAMPI(ceil_f(R.cx + lo - 0.5f), clamp_l, clamp_r);
    int x1 = CLAMPI(floor_f(R.cx + hi - 0.5f) + 1, clamp_l, clamp_r);
    if (x1 <= x0) return false;
    *xa = x0; *xb = x1;
    return true;
}

void ov_rot_compose_gdi(const Surf *s, const RECT *B)
{
    const Shot *sh = (const Shot *)(O + OV_SHOT);
    if (sh->gaps) d_fill(s, *B, 0);
    bool have_c = O[OV_CANVAS_OK] != 0;
    RECT crect = have_c ? ov_rect(OV_CRECT) : (RECT){0, 0, 0, 0};
    const Img *cv = (const Img *)(O + OV_CANVAS);
    for (int ti = 0; ti < sh->ntile; ti++) {
        const Tile *t = &sh->tile[ti];
        if (!t->bits) continue;
        RECT I = rect_isect(*B, t->rc);
        if (rect_empty(&I)) continue;
        int w = I.right - I.left;
        for (int y = I.top; y < I.bottom; y++) {
            uint32_t *dst = surf_at(s, I.left, y);
            const uint32_t *src = tile_row(t, I.left, y);
            int xa, xb;
            if (!rot_row_span(y, I.left, I.right, &xa, &xb)) {
                d_dim_row(dst, src, w);
                continue;
            }
            int a = xa - I.left, b = xb - I.left;
            if (a > 0) d_dim_row(dst, src, a);
            memcpy(dst + a, src + a, (size_t)(b - a) * 4);
            if (have_c && y >= crect.top && y < crect.bottom) {
                int ca = CLAMPI(crect.left, xa, xb), cb = CLAMPI(crect.right, xa, xb);
                if (cb > ca)
                    memcpy(dst + (ca - I.left), cv->px + (size_t)(y - crect.top) * cv->w + (ca - crect.left), (size_t)(cb - ca) * 4);
            }
            if (w > b) d_dim_row(dst + b, src + b, w - b);
        }
    }
    if (sh->gaps && have_c) {
        RECT I = rect_isect(*B, crect);
        for (int y = I.top; y < I.bottom; y++) {
            int xa, xb;
            if (rot_row_span(y, I.left, I.right, &xa, &xb))
                memcpy(surf_at(s, xa, y), cv->px + (size_t)(y - crect.top) * cv->w + (xa - crect.left), (size_t)(xb - xa) * 4);
        }
    }
}

/* Clip PASS_UI annotations cleanly to the rotated rectangle. */
void ov_rot_mask_band(const Surf *s, const RECT *B)
{
    if (!ov_rot_active())
        return;
    int w = B->right - B->left;
    for (int y = B->top; y < B->bottom; y++) {
        uint32_t *dst = surf_at(s, B->left, y);
        int xa, xb;
        if (!rot_row_span(y, B->left, B->right, &xa, &xb)) {
            memset(dst, 0, (size_t)w * 4);
            continue;
        }
        int a = xa - B->left, b = xb - B->left;
        if (a > 0) memset(dst, 0, (size_t)a * 4);
        if (w > b) memset(dst + b, 0, (size_t)(w - b) * 4);
    }
}

/* ---- Rotated GDI frame & handles ------------------------------------------------------- */

static void draw_lbox(const Surf *s, float x0, float y0, float x1, float y1, uint32_t col)
{
    float lx[4] = {x0, x1, x1, x0}, ly[4] = {y0, y0, y1, y1}, q[8];
    for (int i = 0; i < 4; i++) {
        q[i * 2 + 0] = R.cx + lx[i] * R.ux + ly[i] * R.vx;
        q[i * 2 + 1] = R.cy + lx[i] * R.uy + ly[i] * R.vy;
    }
    d_convex(s, q, 4, col, 255);
}

void ov_rot_draw_frame(const Surf *s, bool handles)
{
    if (O[OV_PICKER] || !ov_rot_active())
        return;
    float hw = R.w * 0.5f, hh = R.h * 0.5f;
    float t = (float)MAXI(1, round_f(1.5f * ov_f32(OV_S)));
    draw_lbox(s, -hw - t, -hh - t,  hw + t, -hh,     ACCENT);
    draw_lbox(s, -hw - t,  hh,      hw + t,  hh + t, ACCENT);
    draw_lbox(s, -hw - t, -hh,     -hw,      hh,     ACCENT);
    draw_lbox(s,  hw,     -hh,      hw + t,  hh,     ACCENT);
    if (!handles)
        return;
    float hs = (float)(S(7.0f) | 1) * 0.5f;
    for (int j = -1; j <= 1; j++) {
        for (int i = -1; i <= 1; i++) {
            if (!i && !j) continue;
            float x = (float)i * hw, y = (float)j * hh;
            for (int p = 0; p < 2; p++) {
                float d = hs - (float)p;
                if (d > 0.2f)
                    draw_lbox(s, x - d, y - d, x + d, y + d, p ? ACCENT : 0xFFFFFFu);
            }
        }
    }
}

/* ---- DirectComposition GPU-accelerated rotated dim / frame / handles ------------------- */

static void mat_local_rect(float m[6], float x0, float y0, float w, float h)
{
    m[0] = w * R.ux;  m[1] = w * R.uy;
    m[2] = h * R.vx;  m[3] = h * R.vy;
    m[4] = R.cx + x0 * R.ux + y0 * R.vx;
    m[5] = R.cy + x0 * R.uy + y0 * R.vy;
}

static void fill_4_bars(float m[24], float t)
{
    float hw = R.w * 0.5f, hh = R.h * 0.5f;
    mat_local_rect(m +  0, -hw - t, -hh - t, R.w + 2.0f * t, t);
    mat_local_rect(m +  6, -hw - t,  hh,     R.w + 2.0f * t, t);
    mat_local_rect(m + 12, -hw - t, -hh,     t,              R.h);
    mat_local_rect(m + 18,  hw,     -hh,     t,              R.h);
}

void ov_rot_dc_dim(void)
{
    float big = (float)(ov_i32(OV_SHOT + SHOT_VW) + ov_i32(OV_SHOT + SHOT_VH)) + R.w + R.h + 1024.0f;
    float m[24];
    fill_4_bars(m, big);
    pr_dim_xform(m);
}

int ov_rot_dc_sync(int border_t, int hs, bool handles)
{
    if (R.sync_gen != pr_gen) {
        R.sync_gen = pr_gen;
        R.was_rot_sync = 0;
    }
    if (!ov_rot_active()) {
        if (!R.was_rot_sync) return 0;
        R.was_rot_sync = 0;
        pr_handles_clear_xform();
        pr_dim(ov_rect(OV_VIS + VIS_BRIGHT));
        return 2;
    }
    if (R.was_rot_sync && R.sync_ver == R.ver)
        return 3;
    ov_rot_dc_dim();
    float fm[24];
    fill_4_bars(fm, (float)border_t);
    pr_frame_xform(fm);
    if (handles) {
        float hw = R.w * 0.5f, hh = R.h * 0.5f, hhalf = (float)hs * 0.5f;
        float hm[48];
        int k = 0;
        for (int j = -1; j <= 1; j++) {
            for (int i = -1; i <= 1; i++) {
                if (!i && !j) continue;
                mat_local_rect(hm + k * 6, (float)i * hw - hhalf, (float)j * hh - hhalf, 1.0f, 1.0f);
                k++;
            }
        }
        pr_handles_xform(hm, 8);
    } else {
        pr_handles_xform(NULL, 0);
    }
    R.was_rot_sync = 1;
    R.sync_ver = R.ver;
    return 1;
}

static bool rot_dirty(int idx, RECT *old_r, RECT *new_r, int ring)
{
    DirtyState *d = &R.dirty[idx];
    bool active = ov_rot_active();
    if (!active && !d->was)
        return false;
    if (d->ver == R.ver && active == (d->was != 0))
        return false;
    RECT cur = {0, 0, 0, 0};
    if (active) {
        ov_rot_aabb(&cur);
        if (ring) cur = rect_inflate(cur, ring);
    }
    *old_r = d->aabb;
    *new_r = cur;
    d->aabb = cur;
    d->ver = R.ver;
    d->was = (uint8_t)active;
    return true;
}

bool ov_rot_gdi_dirty(RECT *old_r, RECT *new_r, int ring) { return rot_dirty(0, old_r, new_r, ring); }
bool ov_rot_dc_dirty(RECT *old_r, RECT *new_r) { return rot_dirty(1, old_r, new_r, 0); }

/* ---- Rotated output & OCR pixel sampling (bilinear + exact-90 fast path) --------------- */

static inline int clamp0(int v, int hi) { return v < 0 ? 0 : v > hi ? hi : v; }

static uint32_t bilerp_px(uint32_t p00, uint32_t p10, uint32_t p01, uint32_t p11, int fx, int fy)
{
    int ix = 256 - fx, iy = 256 - fy;
    uint32_t w00 = (uint32_t)((ix * iy) >> 8), w10 = (uint32_t)((fx * iy) >> 8), w01 = (uint32_t)((ix * fy) >> 8);
    uint32_t w11 = 256u - w00 - w10 - w01;
    uint32_t rb = (((p00 & 0x00FF00FFu) * w00 + (p10 & 0x00FF00FFu) * w10 +
                    (p01 & 0x00FF00FFu) * w01 + (p11 & 0x00FF00FFu) * w11 + 0x00800080u) >> 8) & 0x00FF00FFu;
    uint32_t g = ((((p00 >> 8) & 0xFFu) * w00 + ((p10 >> 8) & 0xFFu) * w10 +
                   ((p01 >> 8) & 0xFFu) * w01 + ((p11 >> 8) & 0xFFu) * w11 + 128u) >> 8) << 8;
    return 0xFF000000u | rb | g;
}

static bool rot_sample_shot(const Shot *sh, bool with_canvas, uint32_t *dst, int dw, int dh)
{
    RECT aabb;
    ov_rot_aabb(&aabb);
    if (sh->gaps && !shot_region_ready(sh, aabb))
        return false;
    RECT pad = {MAXI(0, aabb.left - 1), MAXI(0, aabb.top - 1),
                MINI(sh->vw, aabb.right + 1), MINI(sh->vh, aabb.bottom + 1)};
    int sw = pad.right - pad.left, shh = pad.bottom - pad.top;
    if (sw <= 0 || shh <= 0 || dw <= 0 || dh <= 0)
        return false;
    uint32_t *src = mem_alloc((size_t)sw * shh * 4);
    if (!src)
        return false;
    shot_copy(sh, pad, src, sw);
    if (with_canvas) {
        RECT crect = ov_rect(OV_CRECT), I = rect_isect(pad, crect);
        if (!rect_empty(&I)) {
            const Img *cv = (const Img *)(O + OV_CANVAS);
            size_t bytes = (size_t)(I.right - I.left) * 4;
            for (int y = I.top; y < I.bottom; y++)
                memcpy(src + (size_t)(y - pad.top) * sw + (I.left - pad.left),
                       cv->px + (size_t)(y - crect.top) * cv->w + (I.left - crect.left), bytes);
        }
    }
    float hw = (float)dw * 0.5f, hh = (float)dh * 0.5f;
    float base_x = R.cx - hw * R.ux - hh * R.vx + 0.5f * (R.ux + R.vx) - 0.5f - (float)pad.left;
    float base_y = R.cy - hw * R.uy - hh * R.vy + 0.5f * (R.uy + R.vy) - 0.5f - (float)pad.top;
    if (exact_quadrant(R.angle) >= 0) {
        base_x = (float)round_f(base_x);
        base_y = (float)round_f(base_y);
    }
    int mw = sw - 1, mh = shh - 1;
    for (int y = 0; y < dh; y++) {
        uint32_t *out = dst + (size_t)y * dw;
        float sx = base_x + (float)y * R.vx, sy = base_y + (float)y * R.vy;
        for (int x = 0; x < dw; x++, sx += R.ux, sy += R.uy) {
            int ix = floor_f(sx), iy = floor_f(sy);
            int x0 = clamp0(ix, mw), x1 = clamp0(ix + 1, mw);
            const uint32_t *r0 = src + (size_t)clamp0(iy, mh) * sw;
            const uint32_t *r1 = src + (size_t)clamp0(iy + 1, mh) * sw;
            out[x] = bilerp_px(r0[x0], r0[x1], r1[x0], r1[x1],
                               (int)((sx - (float)ix) * 256.0f), (int)((sy - (float)iy) * 256.0f));
        }
    }
    mem_free(src);
    return true;
}

bool ov_rot_copy_shot(const Shot *sh, uint32_t *dst, int w, int h)
{
    return rot_sample_shot(sh, false, dst, w, h);
}

bool ov_rot_output_image(Img *out)
{
    if (!O[OV_CANVAS_OK] && ov_i32(OV_NANN) > 0 && !canvas_rebuild())
        return false;
    int w = ov_rot_out_w(), h = ov_rot_out_h();
    if (!img_create(out, w, h))
        return false;
    if (!rot_sample_shot((const Shot *)(O + OV_SHOT), O[OV_CANVAS_OK] != 0, out->px, w, h)) {
        img_destroy(out);
        return false;
    }
    return true;
}
