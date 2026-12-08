/* Small helpers shared by every module (and by the console client). */
#include "common.h"
#include "draw.h"
#include "overlay.h"
#include "shot.h"
#include "asm.inc"
#include "ov_layout.inc"
#include <limits.h>
#include <stdarg.h>
#include <stddef.h>

/* Checked on every build so the x64 offsets stay in step with their C types. */
#define ASM_FIELD(type, field, offset) _Static_assert(offsetof(type, field) == (offset), #type "." #field)
#define ASM_SIZE(type, count) _Static_assert(sizeof(type) == (count), #type)
ASM_FIELD(RECT, left, RC_L);          ASM_FIELD(RECT, top, RC_T);
ASM_FIELD(RECT, right, RC_R);         ASM_FIELD(RECT, bottom, RC_B);
ASM_FIELD(POINT, x, PT_X);            ASM_FIELD(POINT, y, PT_Y);
ASM_SIZE(RECT, RC_SIZE);

ASM_FIELD(Img, bmp, IMG_BMP);         ASM_FIELD(Img, dc, IMG_DC);
ASM_FIELD(Img, old, IMG_OLD);         ASM_FIELD(Img, px, IMG_PX);
ASM_FIELD(Img, w, IMG_W);             ASM_FIELD(Img, h, IMG_H);
ASM_SIZE(Img, IMG_SIZE);
ASM_FIELD(Str, p, STR_P);             ASM_FIELD(Str, n, STR_N);
ASM_FIELD(Str, cap, STR_CAP);         ASM_SIZE(Str, STR_SIZE);

ASM_FIELD(Surf, px, SURF_PX);         ASM_FIELD(Surf, stride, SURF_STRIDE);
ASM_FIELD(Surf, ox, SURF_OX);         ASM_FIELD(Surf, oy, SURF_OY);
ASM_FIELD(Surf, clip.left, SURF_CL);  ASM_FIELD(Surf, clip.top, SURF_CT);
ASM_FIELD(Surf, clip.right, SURF_CR); ASM_FIELD(Surf, clip.bottom, SURF_CB);
ASM_SIZE(Surf, SURF_SIZE);

ASM_FIELD(Tile, rc, TILE_RC);         ASM_FIELD(Tile, bits, TILE_BITS);
ASM_FIELD(Tile, pitch, TILE_PITCH);   ASM_FIELD(Tile, scale, TILE_SCALE);
ASM_FIELD(Tile, tex, TILE_TEX);       ASM_FIELD(Tile, ctx, TILE_CTX);
ASM_FIELD(Tile, gdi, TILE_GDI);       ASM_SIZE(Tile, TILE_BYTES);
ASM_FIELD(Shot, vx, SHOT_VX);         ASM_FIELD(Shot, vy, SHOT_VY);
ASM_FIELD(Shot, vw, SHOT_VW);         ASM_FIELD(Shot, vh, SHOT_VH);
ASM_FIELD(Shot, tile, SHOT_TILE);     ASM_FIELD(Shot, ntile, SHOT_NTILE);
ASM_FIELD(Shot, gaps, SHOT_GAPS);     ASM_FIELD(Shot, ndxgi, SHOT_NDXGI);
ASM_FIELD(Shot, grab_ms, SHOT_GRAB_MS);
ASM_SIZE(Shot, SHOT_BYTES);

ASM_FIELD(ShotShow, hwnd, SHOW_HWND); ASM_FIELD(ShotShow, x, SHOW_X);
ASM_FIELD(ShotShow, y, SHOW_Y);       ASM_FIELD(ShotShow, w, SHOW_W);
ASM_FIELD(ShotShow, h, SHOW_H);       ASM_FIELD(ShotShow, poke, SHOW_POKE);
ASM_SIZE(ShotShow, SHOW_BYTES);
ASM_FIELD(OvTiming, total, OVT_TOTAL);
ASM_FIELD(OvTiming, grab, OVT_GRAB);
ASM_FIELD(OvTiming, windows, OVT_WINDOWS);
ASM_FIELD(OvTiming, paint, OVT_PAINT);
ASM_FIELD(OvTiming, focus, OVT_FOCUS);
ASM_SIZE(OvTiming, OVT_SIZE);

void *mem_alloc(size_t n)
{
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n ? n : 1);
}

void *mem_grow(void *p, size_t n)
{
    if (!p)
        return mem_alloc(n);
    return HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, p, n ? n : 1);
}

void mem_free(void *p)
{
    if (p)
        HeapFree(GetProcessHeap(), 0, p);
}

WCHAR *wcs_dup(const WCHAR *s, int n)
{
    if (n < 0)
        n = (int)wcslen(s);
    WCHAR *d = mem_alloc(((size_t)n + 1) * sizeof(WCHAR));
    if (d)
        memcpy(d, s, (size_t)n * sizeof(WCHAR));
    return d;
}

double now_ms(void)
{
    static LONGLONG cached_hz;
    LONGLONG hz = __atomic_load_n(&cached_hz, __ATOMIC_RELAXED);
    LARGE_INTEGER c;
    if (!hz) {
        if (!QueryPerformanceFrequency(&c) || c.QuadPart <= 0)
            return (double)GetTickCount64();
        hz = c.QuadPart;
        __atomic_store_n(&cached_hz, hz, __ATOMIC_RELAXED);
    }
    return QueryPerformanceCounter(&c) ? (double)c.QuadPart * 1000.0 / (double)hz : (double)GetTickCount64();
}

RECT rect_isect(RECT a, RECT b)
{
    RECT r = {MAXI(a.left, b.left), MAXI(a.top, b.top), MINI(a.right, b.right), MINI(a.bottom, b.bottom)};
    if (rect_empty(&r))
        r.left = r.top = r.right = r.bottom = 0;
    return r;
}

RECT rect_union(RECT a, RECT b)
{
    if (rect_empty(&a))
        return b;
    if (rect_empty(&b))
        return a;
    RECT r = {MINI(a.left, b.left), MINI(a.top, b.top), MAXI(a.right, b.right), MAXI(a.bottom, b.bottom)};
    return r;
}

RECT rect_inflate(RECT r, int d)
{
    if (rect_empty(&r))
        return r;
    RECT o = {r.left - d, r.top - d, r.right + d, r.bottom + d};
    return o;
}

RECT rect_corners(POINT a, POINT b)
{
    RECT r = {MINI(a.x, b.x), MINI(a.y, b.y), MAXI(a.x, b.x) + 1, MAXI(a.y, b.y) + 1};
    return r;
}

/* ---- Str ---------------------------------------------------------------- */

static bool str_reserve(Str *s, int extra)
{
    if (extra > INT_MAX - s->n - 1)
        return false;
    int want = s->n + extra + 1;
    if (want <= s->cap)
        return true;
    int cap = MAXI(64, s->cap);
    while (cap < want && cap <= INT_MAX / 2)
        cap *= 2;
    cap = MAXI(cap, want);
    WCHAR *p = mem_grow(s->p, (size_t)cap * sizeof(WCHAR));
    if (!p)
        return false;
    s->p = p;
    s->cap = cap;
    return true;
}

void str_addn(Str *s, const WCHAR *t, int n)
{
    if (n <= 0 || !str_reserve(s, n))
        return;
    memcpy(s->p + s->n, t, (size_t)n * sizeof(WCHAR));
    s->n += n;
    s->p[s->n] = 0;
}

void str_add(Str *s, const WCHAR *t)
{
    str_addn(s, t, (int)wcslen(t));
}

void str_addf(Str *s, const WCHAR *fmt, ...)
{
    WCHAR buf[1025];
    va_list ap;
    va_start(ap, fmt);
    int n = wvsprintfW(buf, fmt, ap);
    va_end(ap);
    if (n > 0)
        str_addn(s, buf, n);
}

void str_add_ms(Str *s, double ms)
{
    int t = (int)(ms * 10.0 + 0.5);
    if (t < 0)
        t = 0;
    str_addf(s, L"%d.%d", t / 10, t % 10);
}

void str_add_json(Str *s, const WCHAR *t)
{
    str_add(s, L"\"");
    for (; *t; t++) {
        WCHAR c = *t;
        if (c == L'"' || c == L'\\') {
            WCHAR e[2] = {L'\\', c};
            str_addn(s, e, 2);
        } else if (c == L'\n') {
            str_add(s, L"\\n");
        } else if (c == L'\r') {
            str_add(s, L"\\r");
        } else if (c == L'\t') {
            str_add(s, L"\\t");
        } else if (c < 0x20 || c > 0x7E) {
            str_addf(s, L"\\u%04x", (unsigned)c);
        } else {
            str_addn(s, &c, 1);
        }
    }
    str_add(s, L"\"");
}

void str_add_quoted(Str *s, const WCHAR *a)
{
    str_add(s, L"\"");
    int bs = 0;
    for (const WCHAR *p = a; *p; p++) {
        if (*p == L'\\') {
            bs++;
            continue;
        }
        for (int i = 0; i < (*p == L'"' ? bs * 2 + 1 : bs); i++)
            str_add(s, L"\\");
        bs = 0;
        str_addn(s, p, 1);
    }
    for (int i = 0; i < bs * 2; i++) /* backslashes before the closing quote must be doubled */
        str_add(s, L"\\");
    str_add(s, L"\"");
}

void str_free(Str *s)
{
    mem_free(s->p);
    s->p = NULL;
    s->n = s->cap = 0;
}

/* ---- command line ----------------------------------------------------- */

WCHAR **cmdline_split(const WCHAR *cmd, int *argc)
{
    size_t len = wcslen(cmd);
    int maxargs = (int)len / 2 + 2;
    WCHAR **argv = mem_alloc((size_t)maxargs * sizeof(WCHAR *) + (len + (size_t)maxargs) * sizeof(WCHAR));
    if (!argv) {
        *argc = 0;
        return NULL;
    }
    WCHAR *out = (WCHAR *)(argv + maxargs);
    const WCHAR *p = cmd;
    int n = 0;

    /* argv[0]: quotes delimit, backslashes are literal */
    while (*p == L' ' || *p == L'\t')
        p++;
    if (*p) {
        argv[n++] = out;
        if (*p == L'"') {
            for (p++; *p && *p != L'"'; p++)
                *out++ = *p;
            if (*p)
                p++;
        } else {
            while (*p && *p != L' ' && *p != L'\t')
                *out++ = *p++;
        }
        *out++ = 0;
    }

    for (;;) {
        while (*p == L' ' || *p == L'\t')
            p++;
        if (!*p)
            break;
        argv[n++] = out;
        bool quoted = false;
        while (*p) {
            if (!quoted && (*p == L' ' || *p == L'\t'))
                break;
            if (*p == L'\\') {
                int bs = 0;
                while (*p == L'\\') {
                    bs++;
                    p++;
                }
                if (*p == L'"') {
                    for (int i = 0; i < bs / 2; i++)
                        *out++ = L'\\';
                    if (bs & 1) {
                        *out++ = L'"';
                        p++;
                    }
                } else {
                    for (int i = 0; i < bs; i++)
                        *out++ = L'\\';
                }
            } else if (*p == L'"') {
                if (quoted && p[1] == L'"') {
                    *out++ = L'"';
                    p += 2;
                } else {
                    quoted = !quoted;
                    p++;
                }
            } else {
                *out++ = *p++;
            }
        }
        *out++ = 0;
    }
    *argc = n;
    return argv;
}

bool arg_eq(const WCHAR *a, const WCHAR *b)
{
    return CompareStringOrdinal(a, -1, b, -1, TRUE) == CSTR_EQUAL;
}

int command_path_arg(int argc, WCHAR **argv)
{
    if (argc && arg_eq(argv[0], L"capture")) {
        int opt = capture_option_index(argc, argv, L"--out");
        return opt && opt + 1 < argc ? opt + 1 : 0;
    }
    if (argc && arg_eq(argv[0], L"pin"))
        for (int i = 1; i < argc; i++)
            if (argv[i][0] != L'-')
                return i;
    return 0;
}

/* Before leaving the caller's current directory, expand paths that depend on
 * the per-drive working directory or on a cwd too long to carry in the request. */
const WCHAR *caller_path(const WCHAR *name, bool have_cwd, WCHAR *full, int cap)
{
    if (!name[0] || (have_cwd && (name[1] != L':' || name[2] == L'\\' || name[2] == L'/')))
        return name;
    DWORD n = GetFullPathNameW(name, (DWORD)cap, full, NULL);
    return n && n < (DWORD)cap ? full : NULL;
}

/* ---- DPI ----------------------------------------------------------------- */

typedef HRESULT(WINAPI *PFN_GetDpiForMonitor)(HMONITOR, int, UINT *, UINT *);

static PFN_GetDpiForMonitor get_dpi;

static BOOL CALLBACK init_dpi(PINIT_ONCE once, void *parameter, void **context)
{
    (void)once;
    (void)parameter;
    (void)context;
    HMODULE module = LoadLibraryExW(L"shcore.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (module)
        get_dpi = (PFN_GetDpiForMonitor)(void *)GetProcAddress(module, "GetDpiForMonitor");
    return TRUE;
}

float dpi_scale_of(HMONITOR mon)
{
    static INIT_ONCE init = INIT_ONCE_STATIC_INIT;
    InitOnceExecuteOnce(&init, init_dpi, NULL, NULL);
    UINT x = 0, y = 0;
    if (!get_dpi || !mon || FAILED(get_dpi(mon, 0 /* MDT_EFFECTIVE_DPI */, &x, &y)) || !x)
        x = GetDpiForSystem();
    return (float)x / 96.0f;
}

float dpi_scale_at(POINT pt)
{
    return dpi_scale_of(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST));
}

/* ---- Img ----------------------------------------------------------------- */

bool img_create(Img *im, int w, int h)
{
    memset(im, 0, sizeof *im);
    if (w <= 0 || h <= 0 || (int64_t)w * h > ((int64_t)1 << 28))
        return false;
    BITMAPINFO bi = {0};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h; /* top-down */
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    im->bmp = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    im->dc = im->bmp && bits ? CreateCompatibleDC(NULL) : NULL;
    im->old = im->dc ? SelectObject(im->dc, im->bmp) : NULL;
    if (!im->old || im->old == HGDI_ERROR) {
        img_destroy(im);
        return false;
    }
    im->px = bits;
    im->w = w;
    im->h = h;
    return true;
}

void img_destroy(Img *im)
{
    if (im->dc) {
        if (im->old && im->old != HGDI_ERROR)
            SelectObject(im->dc, im->old);
        DeleteDC(im->dc);
    }
    if (im->bmp)
        DeleteObject(im->bmp);
    memset(im, 0, sizeof *im);
}

#if !defined(CONSOLE) && !defined(SETUP)
void win_set_hollow_rgn(HWND hwnd, int w, int h, int t)
{
    if (!hwnd || w <= 0 || h <= 0 || t <= 0)
        return;
    HRGN ring = CreateRectRgn(0, 0, w + 2 * t, h + 2 * t);
    HRGN hole = CreateRectRgn(t, t, t + w, t + h);
    if (ring && hole) {
        CombineRgn(ring, ring, hole, RGN_DIFF);
        DeleteObject(hole);
        SetWindowRgn(hwnd, ring, TRUE);
    } else {
        if (ring)
            DeleteObject(ring);
        if (hole)
            DeleteObject(hole);
    }
}

HWND win_make_frame(const WCHAR *cls, RECT rc, int t, DWORD extra_ex)
{
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0 || t <= 0)
        return NULL;
    HWND wnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | extra_ex, cls, L"sniplite",
                               WS_POPUP, rc.left - t, rc.top - t, w + 2 * t, h + 2 * t, NULL, NULL,
                               GetModuleHandleW(NULL), NULL);
    if (!wnd)
        return NULL;
    SetWindowDisplayAffinity(wnd, 0x11); /* WDA_EXCLUDEFROMCAPTURE */
    if (extra_ex & WS_EX_LAYERED)
        SetLayeredWindowAttributes(wnd, 0, 255, LWA_ALPHA);
    win_set_hollow_rgn(wnd, w, h, t);
    return wnd;
}

void win_move_frame(HWND hwnd, RECT rc, int t)
{
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (!hwnd || w <= 0 || h <= 0 || t <= 0)
        return;
    SetWindowPos(hwnd, HWND_TOPMOST, rc.left - t, rc.top - t, w + 2 * t, h + 2 * t,
                 SWP_NOACTIVATE | SWP_NOZORDER);
    win_set_hollow_rgn(hwnd, w, h, t);
}

bool theme_is_dark(int theme_setting)
{
    if (theme_setting == 2) /* THEME_DARK */
        return true;
    if (theme_setting == 1) /* THEME_LIGHT */
        return false;
    typedef LSTATUS(WINAPI *PFN_RegGetValueW)(HKEY, LPCWSTR, LPCWSTR, DWORD, LPDWORD, PVOID, LPDWORD);
    static PFN_RegGetValueW get;
    if (!get) {
        HMODULE k = GetModuleHandleW(L"kernelbase.dll");
        if (k)
            get = (PFN_RegGetValueW)(void *)GetProcAddress(k, "RegGetValueW");
    }
    DWORD light = 1, n = sizeof light;
    if (get && get(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                   L"AppsUseLightTheme", RRF_RT_REG_DWORD, NULL, &light, &n) == ERROR_SUCCESS)
        return !light;
    return false;
}
#endif
