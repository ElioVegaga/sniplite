/* Recording: one monitor's desktop through DXGI duplication, converted to NV12
 * and written by Media Foundation's Sink Writer as H.264/MP4 or WMV9/ASF.
 *
 * Everything is loaded at run time: the background program must not carry MF,
 * DXGI or D3D11 in its import table, and only the short-lived --record process
 * needs them. The interface calls are the C macros of the Windows headers. */
#include "common.h"
#include "draw.h"
#include "rec.h"
#include "config.h"
#include "image.h"
#include "lang.h"
#include <d3d11.h>
#include <dxgi1_2.h>
#include <emmintrin.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <windowsx.h>

#define REC_ENCODER_THREADS 4
#define REC_MF_VERSION 0x00020070
#define REC_ENC_NV12 0x3231564Eu /* 'NV12' */
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

static const GUID k_iid_factory1 = {0x770aae78, 0xf26f, 0x4dba,
                                    {0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87}};
static const GUID k_iid_output1 = {0x00cddea8, 0x939b, 0x4b83,
                                   {0xa3, 0x40, 0xa6, 0x85, 0x22, 0x66, 0x66, 0xcc}};
static const GUID k_iid_texture2d = {0x6f15aaf2, 0xd208, 0x4e89,
                                     {0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c}};

static const GUID k_mt_major = {0x48eba18e, 0xf8c9, 0x4687,
                                {0xbf, 0x11, 0x0a, 0x74, 0xc9, 0xf9, 0x6a, 0x8f}};
static const GUID k_mt_subtype = {0xf7e34c9a, 0x42e8, 0x4714,
                                  {0xb7, 0x4b, 0xcb, 0x29, 0xd7, 0x2c, 0x35, 0xe5}};
static const GUID k_mt_bitrate = {0x20332624, 0xfb0d, 0x4d9e,
                                  {0xbd, 0x0d, 0xcb, 0xf6, 0x78, 0x6c, 0x10, 0x2e}};
static const GUID k_mt_interlace = {0xe2724bb8, 0xe676, 0x4806,
                                    {0xb4, 0xb2, 0xa8, 0xd6, 0xef, 0xb4, 0x4c, 0xcd}};
static const GUID k_mt_frame_size = {0x1652c33d, 0xd6b2, 0x4012,
                                     {0xb8, 0x34, 0x72, 0x03, 0x08, 0x49, 0xa3, 0x7d}};
static const GUID k_mt_frame_rate = {0xc459a2e8, 0x3d2c, 0x4e44,
                                     {0xb1, 0x32, 0xfe, 0xe5, 0x15, 0x6c, 0x7b, 0xb0}};
static const GUID k_mt_par = {0xc6376a1e, 0x8d0a, 0x4027,
                              {0xbe, 0x45, 0x6d, 0x9a, 0x0a, 0xd3, 0x9b, 0xb6}};
static const GUID k_mt_stride = {0x644b4e48, 0x1e02, 0x4516,
                                 {0xb0, 0xeb, 0xc0, 0x1c, 0xa9, 0xd4, 0x9a, 0xc6}};
static const GUID k_mt_indep = {0xc9173739, 0x5e56, 0x461c,
                                {0xb7, 0x13, 0x46, 0xfb, 0x99, 0x5c, 0xb9, 0x5f}};
static const GUID k_mt_fixed = {0xb8ebefaf, 0xb718, 0x4e04,
                                {0xb0, 0xa9, 0x11, 0x67, 0x75, 0xe3, 0x32, 0x1b}};
static const GUID k_mt_yuv_matrix = {0x3e23d450, 0x2c75, 0x4d25,
                                     {0xa0, 0x0e, 0xb9, 0x16, 0x70, 0xd1, 0x23, 0x27}};
static const GUID k_mt_nominal_range = {0xc21b8ee5, 0xb956, 0x4071,
                                        {0x8d, 0xaf, 0x32, 0x5e, 0xdf, 0x5c, 0xab, 0x11}};
/* CODECAPI_AVEncNumWorkerThreads */
static const GUID k_enc_threads = {0xb0c8bf60, 0x16f7, 0x4951,
                                   {0xa3, 0x0b, 0x1d, 0xb1, 0x60, 0x92, 0x93, 0xd6}};
static const GUID k_mt_video = {0x73646976, 0x0000, 0x0010,
                                {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID k_fmt_h264 = {0x34363248, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID k_fmt_wmv3 = {0x33564d57, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID k_fmt_nv12 = {0x3231564e, 0x0000, 0x0010,
                                {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};

typedef HRESULT(WINAPI *PFN_CreateDXGIFactory1)(REFIID, void **);
typedef HRESULT(WINAPI *PFN_D3D11CreateDevice)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT,
                                               const D3D_FEATURE_LEVEL *, UINT, UINT, ID3D11Device **,
                                               D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
typedef HRESULT(WINAPI *PFN_MFStartup)(UINT32, UINT32);
typedef HRESULT(WINAPI *PFN_MFShutdown)(void);
typedef HRESULT(WINAPI *PFN_MFCreateAttributes)(IMFAttributes **, UINT32);
typedef HRESULT(WINAPI *PFN_MFCreateMediaType)(IMFMediaType **);
typedef HRESULT(WINAPI *PFN_MFCreateMemoryBuffer)(DWORD, IMFMediaBuffer **);
typedef HRESULT(WINAPI *PFN_MFCreateSample)(IMFSample **);
typedef HRESULT(WINAPI *PFN_MFCreateSinkWriterFromURL)(const WCHAR *, IMFByteStream *, IMFAttributes *,
                                                       IMFSinkWriter **);
typedef HRESULT(WINAPI *PFN_CoInitializeEx)(void *, DWORD);
typedef void(WINAPI *PFN_CoUninitialize)(void);

/* Only the hardware pointer that DXGI reports separately needs to be composited. */
typedef struct {
    DXGI_OUTDUPL_POINTER_SHAPE_INFO shape;
    uint8_t *data;
    UINT capacity;
    bool visible;
    int x, y; /* top-left in the cropped frame */
} RecCursor;

typedef struct {
    HMODULE dxgi, d3d11, mfplat, mfreadwrite, ole32;
    PFN_MFShutdown mf_shutdown;
    PFN_CoUninitialize co_uninit;
    PFN_CreateDXGIFactory1 create_factory;
    PFN_D3D11CreateDevice create_device;
    PFN_MFCreateAttributes create_attributes;
    PFN_MFCreateMediaType create_media_type;
    PFN_MFCreateMemoryBuffer create_memory_buffer;
    PFN_MFCreateSample create_sample;
    PFN_MFCreateSinkWriterFromURL create_writer;
    bool com_owned, mf_started;

    ID3D11Device *dev;
    ID3D11DeviceContext *ctx;
    IDXGIOutputDuplication *dupl;
    ID3D11Texture2D *staging;
    int src_x, src_y; /* crop inside it */
    int out_w, out_h; /* video size, even */
    DXGI_MODE_ROTATION rotation;
    D3D11_BOX crop;    /* the selected region in the duplication texture's orientation */
    RECT region;
    uint8_t *nv12;
    bool staging_ready;
    bool gdi_mode;
    Img gdi;
    RECT cursor_patch;

    IMFSinkWriter *writer;
    DWORD stream;
    RecCursor cur;
} Rec;

/* ---- diagnostics ---------------------------------------------------------------- */

static void rec_log(const WCHAR *stage, HRESULT hr)
{
    WCHAR path[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"SNIPLITE_RECORD_LOG", path, COUNTOF(path));
    if (!n || n >= COUNTOF(path))
        return;
    HANDLE f = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return;
    WCHAR buf[256];
    int len = wsprintfW(buf, L"%s hr=0x%08X\r\n", stage, (unsigned)hr);
    DWORD written;
    WriteFile(f, buf, (DWORD)len * sizeof(WCHAR), &written, NULL);
    CloseHandle(f);
}

static bool rec_int(const WCHAR *s, int *out)
{
    bool negative = *s == L'-';
    if (negative)
        s++;
    if (*s < L'0' || *s > L'9')
        return false;
    int64_t value = 0, limit = (int64_t)INT32_MAX + negative;
    while (*s) {
        if (*s < L'0' || *s > L'9')
            return false;
        value = value * 10 + (*s++ - L'0');
        if (value > limit)
            return false;
    }
    *out = (int)(negative ? -value : value);
    return true;
}

static bool rec_region(WCHAR **args, RECT *region)
{
    int x, y, w, h;
    if (!rec_int(args[0], &x) || !rec_int(args[1], &y) || !rec_int(args[2], &w) || !rec_int(args[3], &h) ||
        w < 2 || h < 2 || (int64_t)x + w > INT32_MAX || (int64_t)y + h > INT32_MAX)
        return false;
    *region = (RECT){x, y, x + w, y + h};
    return true;
}

/* ---- pixels --------------------------------------------------------------------- */

static inline uint8_t rec_y(uint32_t c)
{
    int r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
    int v = ((47 * r + 157 * g + 16 * b + 128) >> 8) + 16;
    return (uint8_t)CLAMPI(v, 0, 255);
}

static inline void nv12_pair(uint8_t *y0, uint8_t *y1, uint8_t *uv,
                             uint32_t p00, uint32_t p01, uint32_t p10, uint32_t p11)
{
    y0[0] = rec_y(p00);
    y0[1] = rec_y(p01);
    y1[0] = rec_y(p10);
    y1[1] = rec_y(p11);
    int r = (((p00 >> 16) & 255) + ((p01 >> 16) & 255) + ((p10 >> 16) & 255) + ((p11 >> 16) & 255) + 2) >> 2;
    int g = (((p00 >> 8) & 255) + ((p01 >> 8) & 255) + ((p10 >> 8) & 255) + ((p11 >> 8) & 255) + 2) >> 2;
    int b = ((p00 & 255) + (p01 & 255) + (p10 & 255) + (p11 & 255) + 2) >> 2;
    uv[0] = (uint8_t)(((-26 * r - 87 * g + 112 * b + 128) >> 8) + 128);
    uv[1] = (uint8_t)(((112 * r - 102 * g - 10 * b + 128) >> 8) + 128);
}

/* Each dot product is two signed 32-bit sums after PMADDWD. Keep the same
 * coefficients and rounding as nv12_pair, including the 2x2 RGB average. */
static inline __m128i sum_pairs(__m128i lo, __m128i hi)
{
    __m128 p = _mm_castsi128_ps(lo), q = _mm_castsi128_ps(hi);
    return _mm_add_epi32(_mm_castps_si128(_mm_shuffle_ps(p, q, _MM_SHUFFLE(2, 0, 2, 0))),
                         _mm_castps_si128(_mm_shuffle_ps(p, q, _MM_SHUFFLE(3, 1, 3, 1))));
}

static inline void store_bytes(uint8_t *dst, __m128i pixels)
{
    __m128i words = _mm_packs_epi32(pixels, pixels);
    uint32_t packed = (uint32_t)_mm_cvtsi128_si32(_mm_packus_epi16(words, words));
    memcpy(dst, &packed, sizeof packed);
}

typedef struct { const uint32_t *base; ptrdiff_t dx, dy; } RecPixels;

/* DXGI provides the surface in one orientation. Make its crop addressable in
 * screen coordinates without allocating and rotating a second full frame. */
static RecPixels screen_pixels(const Rec *r, const uint8_t *src, int pitch)
{
    const uint32_t *p = (const uint32_t *)src;
    ptrdiff_t stride = pitch / 4;
    switch (r->rotation) {
    case DXGI_MODE_ROTATION_ROTATE90:
        return (RecPixels){p + (r->out_w - 1) * stride, -stride, 1};
    case DXGI_MODE_ROTATION_ROTATE180:
        return (RecPixels){p + (r->out_h - 1) * stride + r->out_w - 1, -1, -stride};
    case DXGI_MODE_ROTATION_ROTATE270:
        return (RecPixels){p + r->out_h - 1, stride, -1};
    default:
        return (RecPixels){p, 1, stride};
    }
}

static void bgra_to_nv12(Rec *r, const uint8_t *src, int pitch, RECT rect)
{
    const int w = r->out_w, h = r->out_h;
    const __m128i zero = _mm_setzero_si128(), y_bias = _mm_set1_epi32(128 + 16 * 256);
    const __m128i y_weight = _mm_setr_epi16(16, 157, 47, 0, 16, 157, 47, 0);
    const __m128i u_weight = _mm_setr_epi16(112, -87, -26, 0, 112, -87, -26, 0);
    const __m128i v_weight = _mm_setr_epi16(-10, -102, 112, 0, -10, -102, 112, 0);
    const __m128i chroma_bias = _mm_set1_epi32(128 + 128 * 256);
    RecPixels pixels = screen_pixels(r, src, pitch);
    for (int j = rect.top; j < rect.bottom; j += 2) {
        const uint32_t *p0 = pixels.base + j * pixels.dy, *p1 = p0 + pixels.dy;
        uint8_t *y0 = r->nv12 + (size_t)j * w, *y1 = y0 + w;
        uint8_t *uv = r->nv12 + ((size_t)w * h + (size_t)(j / 2) * w);
        int i = rect.left;
        for (; pixels.dx == 1 && i + 4 <= rect.right; i += 4) {
            __m128i a = _mm_loadu_si128((const __m128i *)(p0 + i));
            __m128i b = _mm_loadu_si128((const __m128i *)(p1 + i));
            __m128i al = _mm_unpacklo_epi8(a, zero), ah = _mm_unpackhi_epi8(a, zero);
            __m128i bl = _mm_unpacklo_epi8(b, zero), bh = _mm_unpackhi_epi8(b, zero);
            __m128i ly = sum_pairs(_mm_madd_epi16(al, y_weight), _mm_madd_epi16(ah, y_weight));
            __m128i hy = sum_pairs(_mm_madd_epi16(bl, y_weight), _mm_madd_epi16(bh, y_weight));
            store_bytes(y0 + i, _mm_srli_epi32(_mm_add_epi32(ly, y_bias), 8));
            store_bytes(y1 + i, _mm_srli_epi32(_mm_add_epi32(hy, y_bias), 8));

            __m128i lo = _mm_add_epi16(al, bl), hi = _mm_add_epi16(ah, bh);
            lo = _mm_add_epi16(lo, _mm_srli_si128(lo, 8));
            hi = _mm_add_epi16(hi, _mm_srli_si128(hi, 8));
            __m128i rgb = _mm_srli_epi16(_mm_add_epi16(_mm_unpacklo_epi64(lo, hi), _mm_set1_epi16(2)), 2);
            __m128i u = _mm_madd_epi16(rgb, u_weight), v = _mm_madd_epi16(rgb, v_weight);
            u = _mm_add_epi32(u, _mm_srli_si128(u, 4));
            v = _mm_add_epi32(v, _mm_srli_si128(v, 4));
            __m128i interleaved = _mm_unpacklo_epi32(_mm_shuffle_epi32(u, _MM_SHUFFLE(2, 0, 2, 0)),
                                                      _mm_shuffle_epi32(v, _MM_SHUFFLE(2, 0, 2, 0)));
            store_bytes(uv + i, _mm_srai_epi32(_mm_add_epi32(interleaved, chroma_bias), 8));
        }
        for (; i < rect.right; i += 2) {
            ptrdiff_t a = i * pixels.dx, b = a + pixels.dx;
            nv12_pair(y0 + i, y1 + i, uv + i, p0[a], p0[b], p1[a], p1[b]);
        }
    }
}

/* ---- the pointer ----------------------------------------------------------------- */

static bool rec_cursor_shape(Rec *r, UINT bytes)
{
    RecCursor *c = &r->cur;
    c->shape.Width = 0;
    if (!bytes || bytes > 1u << 20)
        return false;
    if (bytes > c->capacity) {
        uint8_t *data = mem_grow(c->data, bytes);
        if (!data)
            return false;
        c->data = data;
        c->capacity = bytes;
    }
    DXGI_OUTDUPL_POINTER_SHAPE_INFO shape = {0};
    UINT used = 0;
    HRESULT hr = IDXGIOutputDuplication_GetFramePointerShape(r->dupl, c->capacity, c->data, &used, &shape);
    if (FAILED(hr) || !shape.Width || !shape.Height || used > c->capacity ||
        (uint64_t)shape.Pitch * shape.Height > used || shape.Width > 1024 || shape.Height > 2048)
        return false;
    if (shape.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MONOCHROME) {
        if ((shape.Height & 1) || shape.Pitch < (shape.Width + 7) / 8)
            return false;
    } else if ((shape.Type != DXGI_OUTDUPL_POINTER_SHAPE_TYPE_COLOR &&
                shape.Type != DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MASKED_COLOR) || shape.Pitch < shape.Width * 4)
        return false;
    c->shape = shape;
    return true;
}

/* A visible DXGI pointer is separate from the desktop. If the adapter already
 * included it, leave the desktop pixels alone. Position is the shape's top-left
 * in this output, including for pointer-only updates. */
static bool rec_cursor_update(Rec *r, const DXGI_OUTDUPL_FRAME_INFO *frame)
{
    RecCursor *c = &r->cur;
    bool changed = false;
    if (frame->LastMouseUpdateTime.QuadPart) {
        bool visible = frame->PointerPosition.Visible != FALSE;
        int x = (int)frame->PointerPosition.Position.x - r->src_x;
        int y = (int)frame->PointerPosition.Position.y - r->src_y;
        changed = visible != c->visible || (visible && (x != c->x || y != c->y));
        c->visible = visible;
        c->x = x;
        c->y = y;
    }
    if (frame->PointerShapeBufferSize) {
        rec_cursor_shape(r, frame->PointerShapeBufferSize);
        changed |= c->visible;
    }
    return changed;
}

static int cursor_height(const RecCursor *c)
{
    return c->shape.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MONOCHROME ?
        (int)c->shape.Height / 2 : (int)c->shape.Height;
}

static RECT cursor_rect(const Rec *r)
{
    const RecCursor *c = &r->cur;
    RECT rect = {0};
    if (!c->visible || !c->shape.Width || c->x >= r->out_w || c->y >= r->out_h ||
        c->x <= -(int)c->shape.Width || c->y <= -cursor_height(c))
        return rect;
    rect.left = MAXI(c->x, 0) & ~1;
    rect.top = MAXI(c->y, 0) & ~1;
    rect.right = MINI((c->x + (int)c->shape.Width + 1) & ~1, r->out_w);
    rect.bottom = MINI((c->y + cursor_height(c) + 1) & ~1, r->out_h);
    return rect;
}

static uint32_t cursor_pixel(const RecCursor *c, int x, int y, uint32_t bg)
{
    x -= c->x;
    y -= c->y;
    if ((UINT)x >= c->shape.Width || (UINT)y >= (UINT)cursor_height(c))
        return bg;
    const uint8_t *row = c->data + (size_t)y * c->shape.Pitch;
    if (c->shape.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MONOCHROME) {
        UINT bit = 0x80 >> (x & 7);
        uint32_t keep = row[x / 8] & bit ? bg : 0;
        uint32_t flip = row[(size_t)cursor_height(c) * c->shape.Pitch + x / 8] & bit ? 0xFFFFFF : 0;
        return keep ^ flip;
    }
    uint32_t fg;
    memcpy(&fg, row + x * 4, sizeof fg);
    unsigned int alpha = fg >> 24;
    if (c->shape.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MASKED_COLOR)
        return alpha ? bg ^ fg : fg;
    if (!alpha)
        return bg;
    if (alpha == 255)
        return fg;
    unsigned int inverse = 255 - alpha;
    unsigned int red = (((fg >> 16) & 255) * alpha + ((bg >> 16) & 255) * inverse + 127) / 255;
    unsigned int green = (((fg >> 8) & 255) * alpha + ((bg >> 8) & 255) * inverse + 127) / 255;
    unsigned int blue = ((fg & 255) * alpha + (bg & 255) * inverse + 127) / 255;
    return (red << 16) | (green << 8) | blue;
}

static void rec_cursor_patch(Rec *r, const uint8_t *src, int pitch, RECT rect)
{
    int w = r->out_w, h = r->out_h;
    RecPixels pixels = screen_pixels(r, src, pitch);
    for (int j = rect.top; j < rect.bottom; j += 2) {
        const uint32_t *p0 = pixels.base + j * pixels.dy, *p1 = p0 + pixels.dy;
        uint8_t *y0 = r->nv12 + (size_t)j * w, *y1 = y0 + w;
        uint8_t *uv = r->nv12 + ((size_t)w * h + (size_t)(j / 2) * w);
        for (int i = rect.left; i < rect.right; i += 2) {
            ptrdiff_t a = i * pixels.dx, b = a + pixels.dx;
            nv12_pair(y0 + i, y1 + i, uv + i,
                      cursor_pixel(&r->cur, i, j, p0[a]), cursor_pixel(&r->cur, i + 1, j, p0[b]),
                      cursor_pixel(&r->cur, i, j + 1, p1[a]), cursor_pixel(&r->cur, i + 1, j + 1, p1[b]));
        }
    }
}

/* ---- DXGI ----------------------------------------------------------------------- */

static D3D11_BOX texture_crop(const Rec *r, int screen_w, int screen_h)
{
    UINT l = (UINT)r->src_x, t = (UINT)r->src_y, right = l + (UINT)r->out_w, bottom = t + (UINT)r->out_h;
    switch (r->rotation) {
    case DXGI_MODE_ROTATION_ROTATE90:
        return (D3D11_BOX){t, (UINT)screen_w - right, 0, bottom, (UINT)screen_w - l, 1};
    case DXGI_MODE_ROTATION_ROTATE180:
        return (D3D11_BOX){(UINT)screen_w - right, (UINT)screen_h - bottom, 0,
                           (UINT)screen_w - l, (UINT)screen_h - t, 1};
    case DXGI_MODE_ROTATION_ROTATE270:
        return (D3D11_BOX){(UINT)screen_h - bottom, l, 0, (UINT)screen_h - t, right, 1};
    default:
        return (D3D11_BOX){l, t, 0, right, bottom, 1};
    }
}

static HRESULT rec_duplicate(Rec *r, IDXGIAdapter1 *adapter, IDXGIOutput *out, const DXGI_OUTPUT_DESC *desc, RECT region)
{
    RECT selected;
    if (!IntersectRect(&selected, &region, &desc->DesktopCoordinates) ||
        selected.right - selected.left < 2 || selected.bottom - selected.top < 2)
        return E_INVALIDARG;
    IDXGIOutput1 *out1 = NULL;
    HRESULT hr = IDXGIOutput_QueryInterface(out, &k_iid_output1, (void **)&out1);
    if (FAILED(hr))
        return hr;
    D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
    ID3D11Device *dev = NULL;
    ID3D11DeviceContext *ctx = NULL;
    IDXGIOutputDuplication *dupl = NULL;
    hr = r->create_device((IDXGIAdapter *)adapter, D3D_DRIVER_TYPE_UNKNOWN, NULL,
                          D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, COUNTOF(levels), D3D11_SDK_VERSION, &dev, NULL, &ctx);
    if (SUCCEEDED(hr))
        hr = IDXGIOutput1_DuplicateOutput(out1, (IUnknown *)dev, &dupl);
    IDXGIOutput1_Release(out1);
    if (SUCCEEDED(hr)) {
        DXGI_OUTDUPL_DESC dd = {0};
        IDXGIOutputDuplication_GetDesc(dupl, &dd);
        if (dd.ModeDesc.Format == DXGI_FORMAT_B8G8R8A8_UNORM) {
            r->dev = dev;
            r->ctx = ctx;
            r->dupl = dupl;
            r->src_x = selected.left - desc->DesktopCoordinates.left;
            r->src_y = selected.top - desc->DesktopCoordinates.top;
            r->out_w = (selected.right - selected.left) & ~1;
            r->out_h = (selected.bottom - selected.top) & ~1;
            r->region = (RECT){selected.left, selected.top, selected.left + r->out_w, selected.top + r->out_h};
            r->rotation = desc->Rotation;
            r->crop = texture_crop(r, desc->DesktopCoordinates.right - desc->DesktopCoordinates.left,
                                   desc->DesktopCoordinates.bottom - desc->DesktopCoordinates.top);
            return S_OK;
        }
        hr = DXGI_ERROR_UNSUPPORTED;
    }
    if (dupl)
        IDXGIOutputDuplication_Release(dupl);
    if (ctx)
        ID3D11DeviceContext_Release(ctx);
    if (dev)
        ID3D11Device_Release(dev);
    return hr;
}

static HRESULT rec_open_output(Rec *r, HMONITOR mon, RECT region)
{
    IDXGIFactory1 *factory = NULL;
    HRESULT hr = r->create_factory(&k_iid_factory1, (void **)&factory);
    if (FAILED(hr))
        return hr;
    HRESULT selected = DXGI_ERROR_NOT_FOUND;
    for (UINT ai = 0; FAILED(selected); ai++) {
        IDXGIAdapter1 *ad = NULL;
        hr = IDXGIFactory1_EnumAdapters1(factory, ai, &ad);
        if (FAILED(hr))
            break;
        for (UINT oi = 0; FAILED(selected); oi++) {
            IDXGIOutput *out = NULL;
            hr = IDXGIAdapter1_EnumOutputs(ad, oi, &out);
            if (FAILED(hr))
                break;
            DXGI_OUTPUT_DESC d;
            if (SUCCEEDED(IDXGIOutput_GetDesc(out, &d)) && d.AttachedToDesktop && d.Monitor == mon)
                selected = rec_duplicate(r, ad, out, &d, region);
            IDXGIOutput_Release(out);
        }
        IDXGIAdapter1_Release(ad);
    }
    IDXGIFactory1_Release(factory);
    return selected;
}

static HRESULT rec_open_gdi(Rec *r, HMONITOR mon, RECT region)
{
    MONITORINFO mi = {sizeof mi};
    if (!GetMonitorInfoW(mon, &mi))
        return E_FAIL;
    RECT selected;
    if (!IntersectRect(&selected, &region, &mi.rcMonitor))
        return E_INVALIDARG;
    int w = (selected.right - selected.left) & ~1;
    int h = (selected.bottom - selected.top) & ~1;
    if (w < 2 || h < 2)
        return E_INVALIDARG;
    if (!img_create(&r->gdi, w, h))
        return E_OUTOFMEMORY;
    r->gdi_mode = true;
    r->out_w = w;
    r->out_h = h;
    r->region = (RECT){selected.left, selected.top, selected.left + w, selected.top + h};
    r->rotation = DXGI_MODE_ROTATION_IDENTITY;
    return S_OK;
}

static HRESULT rec_grab_gdi(Rec *r, bool *got)
{
    *got = false;
    HDC sdc = GetDC(NULL);
    if (!sdc)
        return E_FAIL;
    bool ok = BitBlt(r->gdi.dc, 0, 0, r->out_w, r->out_h, sdc, r->region.left, r->region.top, SRCCOPY) != FALSE;
    ReleaseDC(NULL, sdc);
    if (!ok)
        return E_FAIL;
    CURSORINFO ci = {sizeof ci};
    if (GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING) && ci.hCursor) {
        ICONINFO ii = {0};
        if (GetIconInfo(ci.hCursor, &ii)) {
            int cx = ci.ptScreenPos.x - (int)ii.xHotspot - r->region.left;
            int cy = ci.ptScreenPos.y - (int)ii.yHotspot - r->region.top;
            DrawIconEx(r->gdi.dc, cx, cy, ci.hCursor, 0, 0, 0, NULL, DI_NORMAL);
            if (ii.hbmMask)
                DeleteObject(ii.hbmMask);
            if (ii.hbmColor)
                DeleteObject(ii.hbmColor);
        }
    }
    GdiFlush();
    bgra_to_nv12(r, (const uint8_t *)r->gdi.px, r->out_w * 4, (RECT){0, 0, r->out_w, r->out_h});
    *got = true;
    return S_OK;
}

static HRESULT rec_open_staging(Rec *r)
{
    D3D11_TEXTURE2D_DESC d = {0};
    d.Width = r->crop.right - r->crop.left;
    d.Height = r->crop.bottom - r->crop.top;
    d.MipLevels = 1;
    d.ArraySize = 1;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_STAGING;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    return ID3D11Device_CreateTexture2D(r->dev, &d, NULL, &r->staging);
}

static HRESULT rec_grab(Rec *r, UINT timeout, bool *got)
{
    if (r->gdi_mode)
        return rec_grab_gdi(r, got);
    *got = false;
    DXGI_OUTDUPL_FRAME_INFO fi = {0};
    IDXGIResource *res = NULL;
    HRESULT hr = IDXGIOutputDuplication_AcquireNextFrame(r->dupl, timeout, &fi, &res);
    if (hr == DXGI_ERROR_WAIT_TIMEOUT)
        return S_FALSE;
    if (FAILED(hr))
        return hr;

    ID3D11Texture2D *tex = NULL;
    bool copied = false;
    if (res && fi.LastPresentTime.QuadPart != 0 &&
        SUCCEEDED(IDXGIResource_QueryInterface(res, &k_iid_texture2d, (void **)&tex))) {
        D3D11_TEXTURE2D_DESC desc;
        ID3D11Texture2D_GetDesc(tex, &desc);
        if (r->crop.right <= desc.Width && r->crop.bottom <= desc.Height && desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM) {
            ID3D11DeviceContext_CopySubresourceRegion(r->ctx, (ID3D11Resource *)r->staging, 0, 0, 0, 0,
                                                      (ID3D11Resource *)tex, 0, &r->crop);
            copied = true;
        }
        ID3D11Texture2D_Release(tex);
    }
    bool pointer = rec_cursor_update(r, &fi);
    if (res)
        IDXGIResource_Release(res);
    IDXGIOutputDuplication_ReleaseFrame(r->dupl);
    if (!copied && (!r->staging_ready || !pointer))
        return S_FALSE;

    D3D11_MAPPED_SUBRESOURCE map;
    hr = ID3D11DeviceContext_Map(r->ctx, (ID3D11Resource *)r->staging, 0, D3D11_MAP_READ, 0, &map);
    if (FAILED(hr))
        return hr;
    RECT frame = {0, 0, r->out_w, r->out_h};
    bgra_to_nv12(r, map.pData, (int)map.RowPitch, copied ? frame : r->cursor_patch);
    r->cursor_patch = cursor_rect(r);
    rec_cursor_patch(r, map.pData, (int)map.RowPitch, r->cursor_patch);
    ID3D11DeviceContext_Unmap(r->ctx, (ID3D11Resource *)r->staging, 0);
    r->staging_ready = true;
    *got = true;
    return S_OK;
}

/* ---- Media Foundation ------------------------------------------------------------ */

static HRESULT rec_set_input(Rec *r, IMFMediaType *in)
{
    SYSTEM_INFO cpu;
    GetSystemInfo(&cpu);
    IMFAttributes *params = NULL;
    /* The software encoder reserves frame storage per worker. A real-time
     * capture rarely benefits from letting it use every logical processor. */
    if (cpu.dwNumberOfProcessors > REC_ENCODER_THREADS && r->create_attributes &&
        SUCCEEDED(r->create_attributes(&params, 1))) {
        HRESULT hr = IMFAttributes_SetUINT32(params, &k_enc_threads, REC_ENCODER_THREADS);
        if (SUCCEEDED(hr))
            hr = IMFSinkWriter_SetInputMediaType(r->writer, r->stream, in, params);
        IMFAttributes_Release(params);
        if (SUCCEEDED(hr))
            return hr;
    }
    return IMFSinkWriter_SetInputMediaType(r->writer, r->stream, in, NULL);
}

static bool wmv_path(const WCHAR *path)
{
    int n = lstrlenW(path);
    return n >= 4 && !lstrcmpiW(path + n - 4, L".wmv");
}

static UINT32 rec_bitrate(const Rec *r, RecOptions options)
{
    if (options.quality == REC_QUALITY_CUSTOM)
        return (UINT32)options.kbps * 1000;
    int64_t rate = (int64_t)r->out_w * r->out_h * options.fps / 10;
    UINT32 standard = (UINT32)CLAMPI(rate, 1000000, 40000000);
    if (options.quality == REC_QUALITY_SMALL)
        return standard / 2;
    return options.quality == REC_QUALITY_HIGH ? standard * 2 : standard;
}

static HRESULT rec_open_writer(Rec *r, const WCHAR *path, RecOptions options)
{
    int fps = options.fps;
    IMFMediaType *out = NULL, *in = NULL;
    HRESULT hr = r->create_writer(path, NULL, NULL, &r->writer);
    if (FAILED(hr))
        goto done;
    hr = r->create_media_type(&out);
    if (FAILED(hr))
        goto done;
    IMFMediaType_SetGUID(out, &k_mt_major, &k_mt_video);
    IMFMediaType_SetGUID(out, &k_mt_subtype, wmv_path(path) ? &k_fmt_wmv3 : &k_fmt_h264);
    hr = IMFMediaType_SetUINT32(out, &k_mt_bitrate, rec_bitrate(r, options));
    if (FAILED(hr))
        goto done;
    IMFMediaType_SetUINT32(out, &k_mt_interlace, 2);
    IMFMediaType_SetUINT64(out, &k_mt_frame_size, ((UINT64)r->out_w << 32) | (UINT32)r->out_h);
    IMFMediaType_SetUINT64(out, &k_mt_frame_rate, ((UINT64)fps << 32) | 1);
    IMFMediaType_SetUINT64(out, &k_mt_par, (1ULL << 32) | 1);
    IMFMediaType_SetUINT32(out, &k_mt_yuv_matrix, MFVideoTransferMatrix_BT709);
    IMFMediaType_SetUINT32(out, &k_mt_nominal_range, MFNominalRange_16_235);
    hr = IMFSinkWriter_AddStream(r->writer, out, &r->stream);
    if (FAILED(hr))
        goto done;

    hr = r->create_media_type(&in);
    if (FAILED(hr))
        goto done;
    IMFMediaType_SetGUID(in, &k_mt_major, &k_mt_video);
    IMFMediaType_SetGUID(in, &k_mt_subtype, &k_fmt_nv12);
    IMFMediaType_SetUINT32(in, &k_mt_interlace, 2);
    IMFMediaType_SetUINT32(in, &k_mt_stride, (UINT32)r->out_w);
    IMFMediaType_SetUINT32(in, &k_mt_indep, 1);
    IMFMediaType_SetUINT32(in, &k_mt_fixed, 1);
    IMFMediaType_SetUINT64(in, &k_mt_frame_size, ((UINT64)r->out_w << 32) | (UINT32)r->out_h);
    IMFMediaType_SetUINT64(in, &k_mt_frame_rate, ((UINT64)fps << 32) | 1);
    IMFMediaType_SetUINT64(in, &k_mt_par, (1ULL << 32) | 1);
    IMFMediaType_SetUINT32(in, &k_mt_yuv_matrix, MFVideoTransferMatrix_BT709);
    IMFMediaType_SetUINT32(in, &k_mt_nominal_range, MFNominalRange_16_235);
    hr = rec_set_input(r, in);
    if (FAILED(hr))
        goto done;
    hr = IMFSinkWriter_BeginWriting(r->writer);

done:
    if (in)
        IMFMediaType_Release(in);
    if (out)
        IMFMediaType_Release(out);
    return hr;
}

static HRESULT rec_write(Rec *r, LONGLONG ts, int fps)
{
    const DWORD len = (DWORD)((size_t)r->out_w * (size_t)r->out_h * 3 / 2);
    /* The encoder may retain the submitted sample. Reusing its storage for the
     * next frame would overwrite pixels and timestamps still queued for it. */
    IMFSample *sample = NULL;
    IMFMediaBuffer *buffer = NULL;
    HRESULT hr = r->create_sample(&sample);
    if (SUCCEEDED(hr))
        hr = r->create_memory_buffer(len, &buffer);
    if (SUCCEEDED(hr)) {
        BYTE *p = NULL;
        hr = IMFMediaBuffer_Lock(buffer, &p, NULL, NULL);
        if (SUCCEEDED(hr)) {
            memcpy(p, r->nv12, len);
            IMFMediaBuffer_Unlock(buffer);
            hr = IMFMediaBuffer_SetCurrentLength(buffer, len);
        }
    }
    if (SUCCEEDED(hr))
        hr = IMFSample_AddBuffer(sample, buffer);
    if (SUCCEEDED(hr))
        hr = IMFSample_SetSampleTime(sample, ts);
    if (SUCCEEDED(hr))
        hr = IMFSample_SetSampleDuration(sample, 10000000LL / fps);
    if (SUCCEEDED(hr))
        hr = IMFSinkWriter_WriteSample(r->writer, r->stream, sample);
    if (buffer)
        IMFMediaBuffer_Release(buffer);
    if (sample)
        IMFSample_Release(sample);
    return hr;
}

/* ---- lifecycle ------------------------------------------------------------------- */

static HRESULT rec_close(Rec *r)
{
    HRESULT result = S_OK;
    if (r->writer) {
        HRESULT hr = IMFSinkWriter_Finalize(r->writer);
        if (FAILED(hr)) {
            rec_log(L"finalize", hr);
            result = hr;
        }
        IMFSinkWriter_Release(r->writer);
        r->writer = NULL;
    }
    if (r->dupl) {
        IDXGIOutputDuplication_Release(r->dupl);
        r->dupl = NULL;
    }
    if (r->staging) {
        ID3D11Texture2D_Release(r->staging);
        r->staging = NULL;
    }
    if (r->ctx) {
        ID3D11DeviceContext_Release(r->ctx);
        r->ctx = NULL;
    }
    if (r->dev) {
        ID3D11Device_Release(r->dev);
        r->dev = NULL;
    }
    mem_free(r->nv12);
    r->nv12 = NULL;
    img_destroy(&r->gdi);
    r->gdi_mode = false;
    mem_free(r->cur.data);
    if (r->mf_started && r->mf_shutdown)
        r->mf_shutdown();
    if (r->com_owned && r->co_uninit)
        r->co_uninit();
    if (r->mfreadwrite) FreeLibrary(r->mfreadwrite);
    if (r->mfplat) FreeLibrary(r->mfplat);
    if (r->d3d11) FreeLibrary(r->d3d11);
    if (r->dxgi) FreeLibrary(r->dxgi);
    if (r->ole32) FreeLibrary(r->ole32);
    return result;
}

static HRESULT rec_open(Rec *r, RECT region, const WCHAR *path, RecOptions options)
{
    memset(r, 0, sizeof *r);
    r->ole32 = LoadLibraryExW(L"ole32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    r->mfplat = LoadLibraryExW(L"mfplat.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    r->mfreadwrite = LoadLibraryExW(L"mfreadwrite.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    r->dxgi = LoadLibraryExW(L"dxgi.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    r->d3d11 = LoadLibraryExW(L"d3d11.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!r->ole32 || !r->mfplat || !r->mfreadwrite || !r->dxgi || !r->d3d11)
        return HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);

    PFN_CoInitializeEx co_init = (PFN_CoInitializeEx)(void *)GetProcAddress(r->ole32, "CoInitializeEx");
    r->co_uninit = (PFN_CoUninitialize)(void *)GetProcAddress(r->ole32, "CoUninitialize");
    PFN_MFStartup mf_start = (PFN_MFStartup)(void *)GetProcAddress(r->mfplat, "MFStartup");
    r->mf_shutdown = (PFN_MFShutdown)(void *)GetProcAddress(r->mfplat, "MFShutdown");
    r->create_attributes =
        (PFN_MFCreateAttributes)(void *)GetProcAddress(r->mfplat, "MFCreateAttributes");
    PFN_MFCreateMediaType create_type =
        (PFN_MFCreateMediaType)(void *)GetProcAddress(r->mfplat, "MFCreateMediaType");
    r->create_media_type = create_type;
    r->create_memory_buffer = (PFN_MFCreateMemoryBuffer)(void *)GetProcAddress(r->mfplat, "MFCreateMemoryBuffer");
    r->create_sample = (PFN_MFCreateSample)(void *)GetProcAddress(r->mfplat, "MFCreateSample");
    r->create_writer =
        (PFN_MFCreateSinkWriterFromURL)(void *)GetProcAddress(r->mfreadwrite, "MFCreateSinkWriterFromURL");
    r->create_factory = (PFN_CreateDXGIFactory1)(void *)GetProcAddress(r->dxgi, "CreateDXGIFactory1");
    r->create_device = (PFN_D3D11CreateDevice)(void *)GetProcAddress(r->d3d11, "D3D11CreateDevice");
    if (!co_init || !r->co_uninit || !mf_start || !r->mf_shutdown || !create_type ||
        !r->create_memory_buffer || !r->create_sample || !r->create_writer || !r->create_factory ||
        !r->create_device)
        return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);

    HRESULT hr = co_init(NULL, COINIT_MULTITHREADED);
    r->com_owned = hr == S_OK || hr == S_FALSE;
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE)
        return hr;
    hr = mf_start(REC_MF_VERSION, 0);
    if (FAILED(hr))
        return hr;
    r->mf_started = true;

    HMONITOR mon = MonitorFromRect(&region, MONITOR_DEFAULTTONEAREST);
    hr = rec_open_output(r, mon, region);
    if (SUCCEEDED(hr))
        hr = rec_open_staging(r);
    if (FAILED(hr)) {
        if (r->dupl) {
            IDXGIOutputDuplication_Release(r->dupl);
            r->dupl = NULL;
        }
        if (r->ctx) {
            ID3D11DeviceContext_Release(r->ctx);
            r->ctx = NULL;
        }
        if (r->dev) {
            ID3D11Device_Release(r->dev);
            r->dev = NULL;
        }
        hr = rec_open_gdi(r, mon, region);
    }
    if (FAILED(hr))
        return hr;

    r->nv12 = mem_alloc((size_t)r->out_w * (size_t)r->out_h * 3 / 2);
    if (!r->nv12)
        return E_OUTOFMEMORY;
    hr = rec_open_writer(r, path, options);
    return hr;
}

/* The duplication is lost when the display mode changes, a secure desktop (the UAC prompt, the lock screen) comes up
 * or a program takes the screen for itself: it is made again for the same area. E_ABORT when the area no longer has
 * the video's size on its monitor (what was recorded is kept); another failure while it cannot be made yet. */
static HRESULT rec_reopen(Rec *r)
{
    int w = r->out_w, h = r->out_h;
    r->staging_ready = false;
    r->cur.visible = false;
    r->cur.shape.Width = 0;
    if (r->dupl) {
        IDXGIOutputDuplication_Release(r->dupl);
        r->dupl = NULL;
    }
    if (r->staging) {
        ID3D11Texture2D_Release(r->staging);
        r->staging = NULL;
    }
    if (r->ctx) {
        ID3D11DeviceContext_Release(r->ctx);
        r->ctx = NULL;
    }
    if (r->dev) {
        ID3D11Device_Release(r->dev);
        r->dev = NULL;
    }
    HMONITOR mon = MonitorFromRect(&r->region, MONITOR_DEFAULTTONULL);
    HRESULT hr = mon ? rec_open_output(r, mon, r->region) : E_FAIL;
    if (SUCCEEDED(hr) && (r->out_w != w || r->out_h != h))
        hr = E_ABORT;
    if (SUCCEEDED(hr))
        hr = rec_open_staging(r);
    r->out_w = w; /* the buffers were made for this size */
    r->out_h = h;
    if (FAILED(hr) && r->dupl) {
        IDXGIOutputDuplication_Release(r->dupl);
        r->dupl = NULL;
    }
    return hr;
}

static HRESULT rec_run(Rec *r, int fps, int duration_ms)
{
    double start = now_ms();
    int last = -1;
    bool have = false;
    for (;;) {
        double elapsed = now_ms() - start;
        if (elapsed >= duration_ms)
            break;
        int frame = (int)(elapsed * fps / 1000.0);
        if (frame <= last) {
            Sleep(1);
            continue;
        }
        bool got = false;
        HRESULT hr = rec_grab(r, have ? 0 : 100, &got);
        if (FAILED(hr))
            return hr;
        if (got)
            have = true;
        if (!have)
            continue;
        hr = rec_write(r, (LONGLONG)frame * 10000000LL / fps, fps);
        if (FAILED(hr))
            return hr;
        last = frame;
    }
    if (!have)
        return E_FAIL;
    return rec_write(r, (LONGLONG)duration_ms * 10000, fps);
}

/* Wait until the next frame or a control change. The high-resolution timer
 * belongs to this process and leaves the system's timer policy alone. */
static void rec_wait(HANDLE stop, HANDLE changed, HANDLE timer, double ms)
{
    HANDLE handles[] = {stop, changed, timer};
    if (ms < 0) {
        WaitForMultipleObjects(2, handles, FALSE, INFINITE);
        return;
    }
    LARGE_INTEGER due = {.QuadPart = -(LONGLONG)(ms * 10000.0) - 1};
    if (timer && SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE))
        WaitForMultipleObjects(3, handles, FALSE, INFINITE);
    else
        WaitForMultipleObjects(2, handles, FALSE, (DWORD)ms + 1);
}

/* Pause freezes the timeline. Report the frames the writer accepted, even if
 * a later capture or write interrupts the recording. */
static HRESULT rec_run_stop(Rec *r, int fps, HANDLE stop, HANDLE pause, HANDLE changed, unsigned *frames_written)
{
    HANDLE timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_MODIFY_STATE | SYNCHRONIZE);
    double start = now_ms();
    double paused_at = 0, paused_total = 0, retry_at = 0;
    int last = -1;
    unsigned written = 0;
    bool have = false, paused = false;
    HRESULT run = S_OK;
    for (;;) {
        if (WaitForSingleObject(stop, 0) == WAIT_OBJECT_0)
            break;
        bool want_paused = pause && WaitForSingleObject(pause, 0) == WAIT_OBJECT_0;
        if (want_paused != paused) {
            if (want_paused)
                paused_at = now_ms();
            else
                paused_total += now_ms() - paused_at;
            paused = want_paused;
        }
        if (paused) {
            rec_wait(stop, changed, timer, -1);
            continue;
        }
        double elapsed = now_ms() - start - paused_total;
        int frame = (int)(elapsed * fps / 1000.0);
        if (frame <= last) {
            double delay = (last + 1.0) * 1000.0 / fps - elapsed;
            rec_wait(stop, changed, timer, MAXI(0.0, delay));
            continue;
        }
        bool got = false;
        HRESULT hr = (r->gdi_mode || r->dupl) ? rec_grab(r, have ? 0 : 100, &got) : DXGI_ERROR_ACCESS_LOST;
        if (hr == DXGI_ERROR_ACCESS_LOST) { /* made again, four times a second; until then the last frame goes on */
            if (WaitForSingleObject(stop, 0) == WAIT_OBJECT_0)
                break;
            if (now_ms() >= retry_at) {
                retry_at = now_ms() + 250;
                if (rec_reopen(r) == E_ABORT) {
                    run = E_ABORT;
                    break;
                }
            }
            if (!have) {
                rec_wait(stop, changed, timer, 10);
                continue;
            }
            hr = S_OK;
        }
        if (FAILED(hr)) {
            run = hr;
            break;
        }
        if (got)
            have = true;
        if (!have)
            continue;
        if (WaitForSingleObject(stop, 0) == WAIT_OBJECT_0)
            break;
        hr = rec_write(r, (LONGLONG)frame * 10000000LL / fps, fps);
        if (FAILED(hr)) {
            run = hr;
            break;
        }
        last = frame;
        ++written;
    }
    if (timer)
        CloseHandle(timer);
    *frames_written = written;
    return SUCCEEDED(run) && !written ? E_FAIL : run;
}

/* ---- the recorder window --------------------------------------------------------- */

#define REC_WM_STARTED (WM_APP + 20)
#define REC_WM_FAILED (WM_APP + 21)
#define REC_WM_DONE (WM_APP + 22)
#define REC_WM_FINISHING (WM_APP + 23)
#define REC_WM_PAUSE (WM_APP + 30)

static HWND g_rec_wnd, g_rec_owner;
static HANDLE g_rec_stop;
static HANDLE g_rec_pause;
static HANDLE g_rec_changed;
static HFONT g_rec_font;
static float g_rec_scale = 1.f;
static int g_rec_w = 216, g_rec_h = 52;
static WCHAR g_rec_path[2 * MAX_PATH];
static double g_rec_started;
static bool g_rec_started_set, g_rec_stopping, g_rec_hover, g_rec_pause_hover, g_rec_ok;
static int g_rec_pressed; /* 1 stop, 2 pause */
static bool g_rec_paused;
static double g_rec_paused_at, g_rec_paused_total;

/* Four thin surfaces keep memory proportional to the perimeter. Their inner
 * edges coincide with the encoder crop, including its even-pixel alignment. */
static HWND g_rec_edges[4];
static bool g_rec_border = true;
static RECT g_rec_bounds; /* immutable while the recording is running */
#define REC_EDGE_CLASS L"sniplite.recording.edge"

static LRESULT CALLBACK rec_edge_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_NCHITTEST)
        return HTTRANSPARENT;
    if (msg == WM_MOUSEACTIVATE)
        return MA_NOACTIVATE;
    if (msg == WM_ERASEBKGND)
        return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        HBRUSH brush = GetStockObject(DC_BRUSH);
        SetDCBrushColor(dc, RGB(64, 42, 38));
        FillRect(dc, &r, brush);
        /* A dark outer pixel keeps the boundary visible on similar colors. */
        switch (GetWindowLongPtrW(h, GWLP_USERDATA)) {
        case 0: r.top++; r.left++; r.right--; break;
        case 1: r.bottom--; r.left++; r.right--; break;
        case 2: r.left++; break;
        case 3: r.right--; break;
        }
        SetDCBrushColor(dc, g_rec_paused ? RGB(255, 188, 46) : RGB(246, 73, 62));
        FillRect(dc, &r, brush);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void rec_hide_edges(void)
{
    for (int i = 0; i < COUNTOF(g_rec_edges); i++) {
        if (g_rec_edges[i])
            DestroyWindow(g_rec_edges[i]);
        g_rec_edges[i] = NULL;
    }
}

static void rec_show_edges(void)
{
    WNDCLASSW wc = {.lpfnWndProc = rec_edge_proc, .hInstance = GetModuleHandleW(NULL), .lpszClassName = REC_EDGE_CLASS};
    if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return;
    int t = MAXI(3, (int)(4 * g_rec_scale + 0.5f));
    RECT r = g_rec_bounds;
    RECT sides[] = {{r.left - t, r.top - t, r.right + t, r.top},
                    {r.left - t, r.bottom, r.right + t, r.bottom + t},
                    {r.left - t, r.top, r.left, r.bottom}, {r.right, r.top, r.right + t, r.bottom}};
    for (int i = 0; i < COUNTOF(sides); i++) {
        RECT s = sides[i];
        if (!MonitorFromRect(&s, MONITOR_DEFAULTTONULL))
            continue;
        DWORD ex = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT;
        HWND h = CreateWindowExW(ex, REC_EDGE_CLASS, NULL, WS_POPUP, s.left, s.top, s.right - s.left, s.bottom - s.top,
                                 NULL, NULL, wc.hInstance, NULL);
        g_rec_edges[i] = h;
        if (!h || !SetLayeredWindowAttributes(h, 0, 255, LWA_ALPHA)) {
            rec_hide_edges();
            return;
        }
        SetWindowLongPtrW(h, GWLP_USERDATA, i);
        SetWindowPos(h, g_rec_wnd, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
}

static RECT rec_button_rect(void)
{
    RECT b;
    int side = (int)(36.f * g_rec_scale);
    b.right = g_rec_w - (int)(8.f * g_rec_scale);
    b.left = b.right - side;
    b.top = (g_rec_h - side) / 2;
    b.bottom = b.top + side;
    return b;
}

static RECT rec_pause_rect(void)
{
    RECT b = rec_button_rect(), p;
    int side = b.right - b.left, gap = (int)(6.f * g_rec_scale);
    p.right = b.left - gap;
    p.left = p.right - side;
    p.top = b.top;
    p.bottom = b.bottom;
    return p;
}

/* Readable by the daemon even while this window is handling input. */
static void rec_publish_state(int state)
{
    if (!g_rec_owner)
        return;
    if (state == REC_IDLE)
        RemovePropW(g_rec_wnd, REC_STATE_PROP);
    else
        SetPropW(g_rec_wnd, REC_STATE_PROP, (HANDLE)(INT_PTR)state);
    PostMessageW(g_rec_owner, WM_APP_REC_CHANGED, 0, 0);
}

static void rec_stop_click(void)
{
    if (g_rec_stopping)
        return;
    g_rec_stopping = true;
    rec_hide_edges();
    rec_publish_state(REC_IDLE);
    if (g_rec_stop)
        SetEvent(g_rec_stop);
    if (g_rec_wnd) {
        KillTimer(g_rec_wnd, 1);
        InvalidateRect(g_rec_wnd, NULL, FALSE);
    }
}

static void rec_pause_toggle(void)
{
    if (g_rec_stopping || !g_rec_started_set)
        return;
    double t = now_ms();
    if (g_rec_paused) {
        g_rec_paused_total += t - g_rec_paused_at;
        g_rec_paused = false;
        if (g_rec_pause)
            ResetEvent(g_rec_pause);
    } else {
        g_rec_paused_at = t;
        g_rec_paused = true;
        if (g_rec_pause)
            SetEvent(g_rec_pause);
    }
    if (g_rec_changed)
        SetEvent(g_rec_changed);
    rec_publish_state(g_rec_paused ? REC_ON_PAUSE : REC_RUNNING);
    for (int i = 0; i < COUNTOF(g_rec_edges); i++)
        if (g_rec_edges[i])
            InvalidateRect(g_rec_edges[i], NULL, FALSE);
    if (g_rec_wnd) {
        if (g_rec_paused)
            KillTimer(g_rec_wnd, 1);
        else
            SetTimer(g_rec_wnd, 1, 200, NULL);
        InvalidateRect(g_rec_wnd, NULL, FALSE);
    }
}

static void rec_time_text(WCHAR *out, int cap)
{
    if (g_rec_stopping) {
        lstrcpynW(out, T(REC_SAVING), cap);
        return;
    }
    if (g_rec_paused) {
        lstrcpynW(out, T(REC_PAUSED), cap);
        return;
    }
    if (!g_rec_started_set) {
        lstrcpynW(out, L"00:00", cap);
        return;
    }
    int sec = (int)((now_ms() - g_rec_started - g_rec_paused_total) / 1000.0);
    if (sec < 0)
        sec = 0;
    if (sec >= 3600)
        wsprintfW(out, L"%d:%02d:%02d", sec / 3600, sec / 60 % 60, sec % 60);
    else
        wsprintfW(out, L"%02d:%02d", sec / 60, sec % 60);
}

static void rec_paint(HWND h)
{
    PAINTSTRUCT ps;
    HDC win = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    HDC mem = CreateCompatibleDC(win);
    HBITMAP bmp = mem ? CreateCompatibleBitmap(win, rc.right, rc.bottom) : NULL;
    HGDIOBJ oldbmp = bmp ? SelectObject(mem, bmp) : NULL;
    bool buffered = oldbmp && oldbmp != HGDI_ERROR;
    HDC dc = buffered ? mem : win;
    const float s = g_rec_scale;

    HBRUSH bg = CreateSolidBrush(RGB(30, 30, 34));
    FillRect(dc, &rc, bg);
    DeleteObject(bg);
    SetBkMode(dc, TRANSPARENT);

    int cy = rc.bottom / 2;
    bool lit = g_rec_stopping || !g_rec_started_set || ((GetTickCount64() / 500) & 1) == 0;
    HBRUSH dot = CreateSolidBrush(g_rec_paused ? RGB(125, 125, 133)
                                               : lit ? RGB(255, 69, 58) : RGB(92, 38, 40));
    HGDIOBJ oldbr = SelectObject(dc, dot);
    HGDIOBJ oldpen = SelectObject(dc, GetStockObject(NULL_PEN));
    int rad = (int)(5.f * s), dx = (int)(18.f * s);
    Ellipse(dc, dx - rad, cy - rad, dx + rad + 1, cy + rad + 1);
    SelectObject(dc, oldpen);
    SelectObject(dc, oldbr);
    DeleteObject(dot);

    RECT b = rec_button_rect(), pb = rec_pause_rect();
    WCHAR text[32];
    rec_time_text(text, COUNTOF(text));
    HFONT oldf = SelectObject(dc, g_rec_font);
    SetTextColor(dc, g_rec_stopping ? RGB(165, 165, 172) : RGB(245, 245, 247));
    RECT tr = {(int)(32.f * s), 0, pb.left - (int)(6.f * s), rc.bottom};
    DrawTextW(dc, text, -1, &tr, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, oldf);

    int br = (int)(9.f * s);
    HBRUSH pbg = CreateSolidBrush(g_rec_paused ? RGB(96, 96, 104)
                                               : g_rec_pause_hover ? RGB(66, 66, 74) : RGB(48, 48, 54));
    oldbr = SelectObject(dc, pbg);
    oldpen = SelectObject(dc, GetStockObject(NULL_PEN));
    RoundRect(dc, pb.left, pb.top, pb.right, pb.bottom, br, br);
    SelectObject(dc, oldpen);
    SelectObject(dc, oldbr);
    DeleteObject(pbg);
    {
        int side = (int)(10.f * s);
        int mx = (pb.left + pb.right) / 2, my = (pb.top + pb.bottom) / 2;
        HBRUSH wb = CreateSolidBrush(RGB(235, 235, 240));
        if (g_rec_paused) {
            POINT tri[3] = {{mx - side / 3, my - side / 2}, {mx - side / 3, my + side / 2}, {mx + side / 2, my}};
            oldbr = SelectObject(dc, wb);
            oldpen = SelectObject(dc, GetStockObject(NULL_PEN));
            Polygon(dc, tri, 3);
            SelectObject(dc, oldpen);
            SelectObject(dc, oldbr);
        } else {
            RECT r1 = {mx - side / 3, my - side / 2, mx - side / 10, my + side / 2};
            RECT r2 = {mx + side / 10, my - side / 2, mx + side / 3, my + side / 2};
            FillRect(dc, &r1, wb);
            FillRect(dc, &r2, wb);
        }
        DeleteObject(wb);
    }

    HBRUSH bb = CreateSolidBrush(g_rec_stopping ? RGB(78, 78, 86)
                                                : g_rec_hover ? RGB(255, 96, 101) : RGB(229, 72, 77));
    oldbr = SelectObject(dc, bb);
    oldpen = SelectObject(dc, GetStockObject(NULL_PEN));
    RoundRect(dc, b.left, b.top, b.right, b.bottom, br, br);
    SelectObject(dc, oldpen);
    SelectObject(dc, oldbr);
    DeleteObject(bb);

    if (!g_rec_stopping) {
        int side = (int)(10.f * s);
        HBRUSH wb = CreateSolidBrush(RGB(255, 255, 255));
        oldbr = SelectObject(dc, wb);
        oldpen = SelectObject(dc, GetStockObject(NULL_PEN));
        int mx = (b.left + b.right) / 2, my = (b.top + b.bottom) / 2;
        RoundRect(dc, mx - side / 2, my - side / 2, mx + side / 2, my + side / 2, (int)(2.f * s), (int)(2.f * s));
        SelectObject(dc, oldpen);
        SelectObject(dc, oldbr);
        DeleteObject(wb);
    }

    if (buffered) {
        BitBlt(win, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, oldbmp);
    }
    if (bmp)
        DeleteObject(bmp);
    if (mem)
        DeleteDC(mem);
    EndPaint(h, &ps);
}

static LRESULT CALLBACK rec_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_CREATE:
        g_rec_wnd = h;
        SetWindowDisplayAffinity(h, 0x11); /* WDA_EXCLUDEFROMCAPTURE: not in the recording */
        g_rec_font = CreateFontW(-(int)(16.f * g_rec_scale), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, T(FONT));
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        rec_paint(h);
        return 0;
    case WM_TIMER:
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_MOUSEMOVE: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        RECT b = rec_button_rect(), pb = rec_pause_rect();
        bool h1 = PtInRect(&b, p) != 0, h2 = PtInRect(&pb, p) != 0;
        if (h1 != g_rec_hover || h2 != g_rec_pause_hover) {
            g_rec_hover = h1;
            g_rec_pause_hover = h2;
            InvalidateRect(h, NULL, FALSE);
        }
        SetCursor(LoadCursorW(NULL, (h1 || h2) ? IDC_HAND : IDC_ARROW));
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (g_rec_hover || g_rec_pause_hover) {
            g_rec_hover = false;
            g_rec_pause_hover = false;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        RECT b = rec_button_rect(), pb = rec_pause_rect();
        g_rec_pressed = g_rec_stopping ? 0 : PtInRect(&b, p) ? 1 : g_rec_started_set && PtInRect(&pb, p) ? 2 : 0;
        if (g_rec_pressed) {
            SetCapture(h);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        RECT b = rec_button_rect(), pb = rec_pause_rect();
        int pressed = g_rec_pressed;
        g_rec_pressed = 0;
        if (GetCapture() == h)
            ReleaseCapture();
        if (pressed == 1 && PtInRect(&b, p))
            rec_stop_click();
        else if (pressed == 2 && PtInRect(&pb, p))
            rec_pause_toggle();
        return 0;
    }
    case WM_CANCELMODE:
        g_rec_pressed = 0;
        if (GetCapture() == h)
            ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        g_rec_pressed = 0;
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE)
            rec_stop_click();
        else if (wp == VK_SPACE && !(lp & (1u << 30))) {
            rec_pause_toggle();
        }
        return 0;
    case WM_CLOSE:
        rec_stop_click();
        return 0;
    case REC_WM_STARTED:
        if (g_rec_started_set)
            return 0;
        g_rec_started = now_ms();
        g_rec_started_set = true;
        if (!g_rec_stopping) {
            if (g_rec_border)
                rec_show_edges();
            SetTimer(h, 1, 200, NULL);
            rec_publish_state(REC_RUNNING);
        }
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case REC_WM_FINISHING:
        rec_stop_click();
        return 0;
    case REC_WM_FAILED:
        g_rec_ok = false;
        DestroyWindow(h);
        return 0;
    case REC_WM_DONE:
        g_rec_ok = wp != 0;
        DestroyWindow(h);
        return 0;
    case REC_WM_PAUSE:
        rec_pause_toggle();
        return 0;
    case REC_WM_BORDER:
        if (g_rec_border != (wp != 0)) {
            g_rec_border = wp != 0;
            if (g_rec_started_set && !g_rec_stopping) {
                if (g_rec_border)
                    rec_show_edges();
                else
                    rec_hide_edges();
            }
        }
        return 0;
    case REC_WM_CONTROL:
        if (g_rec_started_set && !g_rec_stopping) {
            if (wp == REC_CTL_END)
                rec_stop_click();
            else if ((wp == REC_CTL_PAUSE && !g_rec_paused) || (wp == REC_CTL_RESUME && g_rec_paused))
                rec_pause_toggle();
        }
        return 0;
    case WM_DESTROY:
        rec_hide_edges();
        rec_publish_state(REC_IDLE);
        KillTimer(h, 1);
        if (g_rec_font) {
            DeleteObject(g_rec_font);
            g_rec_font = NULL;
        }
        PostQuitMessage(g_rec_ok ? 0 : 1);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

typedef struct {
    RECT rc;
    RecOptions options;
    WCHAR path[2 * MAX_PATH];
    HANDLE stop;
    HANDLE pause;
    HANDLE changed;
    HWND wnd;
    RecOutput *output;
} RecJob;

/* Finalize privately, then publish without overwriting a file created while
 * recording. The container suffix is needed by Media Foundation's sink selection. */
static bool recording_temp(const WCHAR *path, WCHAR *temporary, int cap)
{
    int length = lstrlenW(path);
    if (length < 1 || length > cap - 38)
        return false;
    for (unsigned int i = 0; i < 8; ++i) {
        wsprintfW(temporary, L"%s.part-%08x-%08x-%u%s", path, (unsigned)GetCurrentProcessId(), (unsigned)GetTickCount(),
                  i, wmv_path(path) ? L".wmv" : L".mp4");
        HANDLE file = CreateFileW(temporary, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (file != INVALID_HANDLE_VALUE) {
            CloseHandle(file);
            return true;
        }
        DWORD error = GetLastError();
        if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS)
            break;
    }
    return false;
}

static bool name_taken(const WCHAR *path, DWORD error)
{
    return error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS ||
           (error == ERROR_ACCESS_DENIED && GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES);
}

/* The caller learns the actual name. Keeping the finalized temporary file is
 * preferable to discarding a recording if the filesystem refuses the rename. */
static bool rec_publish(const RecJob *j, const WCHAR *temporary)
{
    const WCHAR *saved = j->path;
    if (!MoveFileExW(temporary, saved, MOVEFILE_WRITE_THROUGH)) {
        DWORD error = GetLastError();
        if (!j->output)
            return false;
        int n = lstrlenW(j->path);
        WCHAR next[COUNTOF(j->path)];
        if (n > 4 && n + 4 < COUNTOF(next) && (wmv_path(j->path) || !lstrcmpiW(j->path + n - 4, L".mp4"))) {
            memcpy(next, j->path, (size_t)(n - 4) * sizeof(WCHAR));
            for (int i = 2; i < 100 && name_taken(saved, error); ++i) {
                wsprintfW(next + n - 4, L"_%d%s", i, j->path + n - 4);
                saved = next;
                if (MoveFileExW(temporary, saved, MOVEFILE_WRITE_THROUGH)) {
                    lstrcpynW(j->output->path, saved, COUNTOF(j->output->path));
                    return true;
                }
                error = GetLastError();
            }
        }
        rec_log(L"keep", HRESULT_FROM_WIN32(error));
        if (GetFileAttributesW(temporary) == INVALID_FILE_ATTRIBUTES)
            return false;
        saved = temporary;
    }
    if (j->output)
        lstrcpynW(j->output->path, saved, COUNTOF(j->output->path));
    return true;
}

static DWORD WINAPI rec_worker(void *arg)
{
    RecJob *j = arg;
    if (WaitForSingleObject(j->stop, 0) == WAIT_OBJECT_0) {
        PostMessageW(j->wnd, REC_WM_DONE, 0, 0);
        return 0;
    }
    WCHAR temporary[COUNTOF(j->path) + 38];
    if (!recording_temp(j->path, temporary, COUNTOF(temporary))) {
        PostMessageW(j->wnd, REC_WM_FAILED, 0, 0);
        return 0;
    }
    Rec r;
    HRESULT hr = rec_open(&r, j->rc, temporary, j->options);
    /* A display change during startup must not silently move the selection. */
    if (SUCCEEDED(hr) && !EqualRect(&r.region, &j->rc))
        hr = E_ABORT;
    if (FAILED(hr)) {
        rec_log(L"open", hr);
        (void)rec_close(&r);
        DeleteFileW(temporary);
        PostMessageW(j->wnd, REC_WM_FAILED, 0, 0);
        return 0;
    }
    PostMessageW(j->wnd, REC_WM_STARTED, 0, 0);
    unsigned written;
    hr = rec_run_stop(&r, j->options.fps, j->stop, j->pause, j->changed, &written);
    PostMessageW(j->wnd, REC_WM_FINISHING, 0, 0);
    HRESULT close_hr = rec_close(&r);
    if (FAILED(hr))
        rec_log(L"run", hr);
    bool published = false;
    if (written && SUCCEEDED(close_hr)) {
        /* An interrupted capture can still contain a complete, usable recording. */
        published = rec_publish(j, temporary);
        if (!published)
            rec_log(L"publish", HRESULT_FROM_WIN32(GetLastError()));
    } else if (!DeleteFileW(temporary)) {
        DWORD error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND)
            rec_log(L"discard", HRESULT_FROM_WIN32(error));
    }
    PostMessageW(j->wnd, REC_WM_DONE, published && SUCCEEDED(hr), 0);
    return 0;
}

int rec_main(int argc, WCHAR **argv)
{
    RECT rc;
    if ((argc != 7 && argc != 9 && argc != 10 && argc != 13 && argc != 14) || !rec_region(argv + 2, &rc) || !argv[6][0] ||
        lstrlenW(argv[6]) >= COUNTOF(g_rec_path))
        return EXIT_USAGE;
    RecOptions options;
    if (argc >= 13) {
        if (!rec_int(argv[10], &options.fps) || rec_fps_index(options.fps) < 0 ||
            !rec_int(argv[11], &options.quality) || options.quality < 0 || options.quality >= REC_QUALITY_COUNT ||
            !rec_parse_kbps(argv[12], &options.kbps))
            return EXIT_USAGE;
        if (argc == 14) {
            if (!arg_eq(argv[13], L"0") && !arg_eq(argv[13], L"1"))
                return EXIT_USAGE;
            g_rec_border = argv[13][0] == L'1';
        }
    } else {
        Config cfg;
        config_load(&cfg);
        options = cfg.recording;
        g_rec_border = cfg.rec_border;
    }
    MONITORINFO mi = {sizeof mi};
    if (!GetMonitorInfoW(MonitorFromRect(&rc, MONITOR_DEFAULTTONULL), &mi) ||
        !IntersectRect(&rc, &rc, &mi.rcMonitor) || rc.right - rc.left < 2 || rc.bottom - rc.top < 2)
        return 1;
    rc.right -= (rc.right - rc.left) & 1;
    rc.bottom -= (rc.bottom - rc.top) & 1;
    g_rec_bounds = rc;
    int x = rc.left, y = rc.top, w = rc.right - rc.left, h = rc.bottom - rc.top;
    lstrcpynW(g_rec_path, argv[6], COUNTOF(g_rec_path));

    POINT centre = {x + w / 2, y + h / 2};
    g_rec_scale = dpi_scale_at(centre);
    if (g_rec_scale < 1.f)
        g_rec_scale = 1.f;
    float room = (float)(mi.rcWork.right - mi.rcWork.left) / 216.f;
    if (room > 0 && room < g_rec_scale)
        g_rec_scale = room;
    g_rec_w = (int)(216.f * g_rec_scale);
    g_rec_h = (int)(52.f * g_rec_scale);

    int gap = (int)(12.f * g_rec_scale);
    int wx = x + (w - g_rec_w) / 2;
    int wy = y - g_rec_h - gap;
    if (wy < mi.rcWork.top)
        wy = y + h + gap;
    if (wy + g_rec_h > mi.rcWork.bottom) { /* no room above or below: the corner of the monitor */
        wx = mi.rcWork.right - g_rec_w - gap;
        wy = mi.rcWork.bottom - g_rec_h - gap;
    }
    wx = CLAMPI(wx, mi.rcWork.left, MAXI(mi.rcWork.left, mi.rcWork.right - g_rec_w));
    wy = CLAMPI(wy, mi.rcWork.top, MAXI(mi.rcWork.top, mi.rcWork.bottom - g_rec_h));

    WNDCLASSW wc = {0};
    wc.lpfnWndProc = rec_proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = REC_CLASS;
    RegisterClassW(&wc);

    RecOutput *output = NULL;
    if (argc >= 9) {
        int stop, result;
        if (!rec_int(argv[7], &stop) || !rec_int(argv[8], &result) || stop <= 0 || result <= 0)
            return EXIT_USAGE;
        if (argc >= 10) {
            int owner;
            if (!rec_int(argv[9], &owner))
                return EXIT_USAGE;
            g_rec_owner = (HWND)(INT_PTR)owner;
        }
        HANDLE mapping = (HANDLE)(INT_PTR)result;
        output = MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, sizeof *output);
        CloseHandle(mapping);
        if (!output)
            return EXIT_FAIL;
        g_rec_stop = (HANDLE)(INT_PTR)stop;
    } else {
        g_rec_stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    }
    g_rec_pause = CreateEventW(NULL, TRUE, FALSE, NULL);
    g_rec_changed = CreateEventW(NULL, FALSE, FALSE, NULL);
    int code = 1;
    if (!g_rec_stop || !g_rec_pause || !g_rec_changed)
        goto done;
    HWND hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, REC_CLASS, L"sniplite recording", WS_POPUP,
                                wx, wy, g_rec_w, g_rec_h, NULL, NULL, wc.hInstance, NULL);
    if (!hwnd)
        goto done;
    HRGN rgn = CreateRoundRectRgn(0, 0, g_rec_w + 1, g_rec_h + 1, (int)(14.f * g_rec_scale),
                                  (int)(14.f * g_rec_scale));
    if (rgn && !SetWindowRgn(hwnd, rgn, TRUE))
        DeleteObject(rgn);
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    UpdateWindow(hwnd);

    RecJob *j = mem_alloc(sizeof *j);
    HANDLE th = NULL;
    if (j) {
        j->rc = rc;
        j->options = options;
        lstrcpynW(j->path, g_rec_path, COUNTOF(j->path));
        j->stop = g_rec_stop;
        j->pause = g_rec_pause;
        j->changed = g_rec_changed;
        j->wnd = hwnd;
        j->output = output;
        th = CreateThread(NULL, 0, rec_worker, j, 0, NULL);
    }
    if (!th)
        DestroyWindow(hwnd);

    MSG msg;
    BOOL received;
    while ((received = GetMessageW(&msg, NULL, 0, 0)) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (th) {
        SetEvent(g_rec_stop);
        WaitForSingleObject(th, INFINITE);
        CloseHandle(th);
        if (!received)
            code = (int)msg.wParam;
    }
    mem_free(j);
done:
    if (output)
        UnmapViewOfFile(output);
    if (g_rec_stop)
        CloseHandle(g_rec_stop);
    g_rec_stop = NULL;
    if (g_rec_pause)
        CloseHandle(g_rec_pause);
    g_rec_pause = NULL;
    if (g_rec_changed)
        CloseHandle(g_rec_changed);
    g_rec_changed = NULL;
    g_rec_wnd = NULL;
    return code;
}

int rec_test_main(int argc, WCHAR **argv)
{
    RECT rc;
    int sec;
    if (argc < 8 || !rec_region(argv + 2, &rc) || !rec_int(argv[6], &sec) || sec <= 0 || sec > INT32_MAX / 1000)
        return 2;
    Rec r;
    Config cfg;
    config_load(&cfg);
    HRESULT hr = rec_open(&r, rc, argv[7], cfg.recording);
    if (FAILED(hr)) {
        rec_log(L"open", hr);
        (void)rec_close(&r);
        return 1;
    }
    hr = rec_run(&r, cfg.recording.fps, sec * 1000);
    HRESULT close_hr = rec_close(&r);
    if (SUCCEEDED(hr))
        hr = close_hr;
    rec_log(SUCCEEDED(hr) ? L"done" : L"run", hr);
    return SUCCEEDED(hr) ? 0 : 1;
}
