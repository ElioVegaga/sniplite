/* Recording A/V engine: DXGI desktop duplication (with GDI fallback and 4-rotation
 * support), live-toggleable cursor + click-ripple compositing, Media Foundation
 * H.264/MP4 (+ optional WASAPI AAC system loopback / mic audio) or WMV9/ASF,
 * and incremental dirty-rect WIC animated GIF output.
 *
 * All COM/DXGI/D3D11/MF/WASAPI DLLs are loaded dynamically from System32 so
 * the background process carries none of them in its static import table. */
#include "common.h"
#include "config.h"
#include "draw.h"
#include "rec.h"
#include <audioclient.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <emmintrin.h>
#include <math.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mmdeviceapi.h>
#include <wincodec.h>

#define REC_ENCODER_THREADS 4
#define REC_MF_VERSION      0x00020070
#define REC_AUD_RATE        48000
#define REC_AUD_CHUNK       960   /* 20ms at 48kHz */
#define REC_AUD_RING        48000 /* 1s stereo int16 ring buffer */
#define REC_MAX_RIPPLE      8

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

static const GUID k_iid_factory1 = {0x770aae78, 0xf26f, 0x4dba, {0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87}};
static const GUID k_iid_output1 = {0x00cddea8, 0x939b, 0x4b83, {0xa3, 0x40, 0xa6, 0x85, 0x22, 0x66, 0x66, 0xcc}};
static const GUID k_iid_texture2d = {0x6f15aaf2, 0xd208, 0x4e89, {0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c}};

static const GUID k_mt_major = {0x48eba18e, 0xf8c9, 0x4687, {0xbf, 0x11, 0x0a, 0x74, 0xc9, 0xf9, 0x6a, 0x8f}};
static const GUID k_mt_subtype = {0xf7e34c9a, 0x42e8, 0x4714, {0xb7, 0x4b, 0xcb, 0x29, 0xd7, 0x2c, 0x35, 0xe5}};
static const GUID k_mt_bitrate = {0x20332624, 0xfb0d, 0x4d9e, {0xbd, 0x0d, 0xcb, 0xf6, 0x78, 0x6c, 0x10, 0x2e}};
static const GUID k_mt_interlace = {0xe2724bb8, 0xe676, 0x4806, {0xb4, 0xb2, 0xa8, 0xd6, 0xef, 0xb4, 0x4c, 0xcd}};
static const GUID k_mt_frame_size = {0x1652c33d, 0xd6b2, 0x4012, {0xb8, 0x34, 0x72, 0x03, 0x08, 0x49, 0xa3, 0x7d}};
static const GUID k_mt_frame_rate = {0xc459a2e8, 0x3d2c, 0x4e44, {0xb1, 0x32, 0xfe, 0xe5, 0x15, 0x6c, 0x7b, 0xb0}};
static const GUID k_mt_par = {0xc6376a1e, 0x8d0a, 0x4027, {0xbe, 0x45, 0x6d, 0x9a, 0x0a, 0xd3, 0x9b, 0xb6}};
static const GUID k_mt_stride = {0x644b4e48, 0x1e02, 0x4516, {0xb0, 0xeb, 0xc0, 0x1c, 0xa9, 0xd4, 0x9a, 0xc6}};
static const GUID k_mt_indep = {0xc9173739, 0x5e56, 0x461c, {0xb7, 0x13, 0x46, 0xfb, 0x99, 0x5c, 0xb9, 0x5f}};
static const GUID k_mt_fixed = {0xb8ebefaf, 0xb718, 0x4e04, {0xb0, 0xa9, 0x11, 0x67, 0x75, 0xe3, 0x32, 0x1b}};
static const GUID k_mt_yuv_matrix = {0x3e23d450, 0x2c75, 0x4d25, {0xa0, 0x0e, 0xb9, 0x16, 0x70, 0xd1, 0x23, 0x27}};
static const GUID k_mt_nominal_range = {0xc21b8ee5, 0xb956, 0x4071, {0x8d, 0xaf, 0x32, 0x5e, 0xdf, 0x5c, 0xab, 0x11}};
static const GUID k_enc_threads = {0xb0c8bf60, 0x16f7, 0x4951, {0xa3, 0x0b, 0x1d, 0xb1, 0x60, 0x92, 0x93, 0xd6}};
static const GUID k_rw_hw_transforms = {0xa634a91c, 0x822b, 0x41b9, {0xa4, 0x94, 0x4d, 0xe4, 0x64, 0x36, 0x12, 0xb0}};
static const GUID k_sw_disable_throttle = {0x08b845d8, 0x2b74, 0x4afe, {0x9d, 0x53, 0xbe, 0x16, 0xd2, 0xd5, 0xae, 0x4f}};

static const GUID k_mt_video = {0x73646976, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID k_fmt_h264 = {0x34363248, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID k_fmt_wmv3 = {0x33564d57, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID k_fmt_nv12 = {0x3231564e, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};

static const GUID k_mt_audio = {0x73647561, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID k_fmt_aac = {0x00001610, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID k_fmt_pcm = {0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID k_mt_aud_ch = {0x37e48bf5, 0x645e, 0x4c5b, {0x89, 0xde, 0xad, 0xa9, 0xe2, 0x9b, 0x69, 0x6a}};
static const GUID k_mt_aud_rate = {0x5faeeae7, 0x0290, 0x4c31, {0x9e, 0x8a, 0xc5, 0x34, 0xf6, 0x8d, 0x9d, 0xba}};
static const GUID k_mt_aud_avg = {0x1aab75c8, 0xcfef, 0x451c, {0xab, 0x95, 0xac, 0x03, 0x4b, 0x8e, 0x17, 0x31}};
static const GUID k_mt_aud_align = {0x322de230, 0x9eeb, 0x43bd, {0xab, 0x7a, 0xff, 0x41, 0x22, 0x51, 0x54, 0x1d}};
static const GUID k_mt_aud_bits = {0xf2deb57f, 0x40fa, 0x4764, {0xaa, 0x33, 0xed, 0x4f, 0x2d, 0x1f, 0xf6, 0x69}};
static const GUID k_mt_aac_pt = {0xbfbabe79, 0x7434, 0x4d1c, {0x94, 0xf0, 0x72, 0xa3, 0xb9, 0xe1, 0x71, 0x88}};

static const GUID k_clsid_mmdev = {0xbcde0395, 0xe52f, 0x467c, {0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e}};
static const GUID k_iid_mmdev = {0xa95664d2, 0x9614, 0x4f35, {0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6}};
static const GUID k_iid_ac = {0x1cb9ad4c, 0xdbfa, 0x4c32, {0xb1, 0x78, 0xc2, 0xf5, 0x68, 0xa7, 0x03, 0xb2}};
static const GUID k_iid_acc = {0xc8adbd64, 0xe71e, 0x48a0, {0xa4, 0xde, 0x18, 0x5c, 0x39, 0x5c, 0xd3, 0x17}};
static const GUID k_sub_float = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID k_sub_pcm = {0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};

static const GUID k_clsid_wic = {0xcacaf262, 0x9370, 0x4615, {0xa1, 0x3b, 0x9f, 0x55, 0x39, 0xda, 0x4c, 0x0a}};
static const GUID k_iid_wic = {0xec5ec8a9, 0xc395, 0x4314, {0x9c, 0x77, 0x54, 0xd7, 0xa9, 0x35, 0xff, 0x70}};
static const GUID k_fmt_gif = {0x1f8a5601, 0x7d4d, 0x4cbd, {0x9c, 0x82, 0x1b, 0xc8, 0xd4, 0xee, 0xb9, 0xa5}};
static const GUID k_wic_bgr32 = {0x6fddc324, 0x4e03, 0x4bfe, {0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x0e}};
static const GUID k_wic_idx8 = {0x6fddc324, 0x4e03, 0x4bfe, {0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x04}};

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
typedef HRESULT(WINAPI *PFN_CoCreateInstance)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID *);
typedef void(WINAPI *PFN_CoTaskMemFree)(LPVOID);

typedef struct {
    HCURSOR handle;
    int w, h, hot_x, hot_y;
    uint32_t *px;
    uint8_t *alpha; /* 0 transparent (or invert when px == 0xFFFFFFFFu), 1..254 alpha blend, 255 opaque */
} RecCursor;

typedef struct {
    bool active, right;
    int x, y; /* relative to cropped output frame */
    double t0;
} RecRipple;

typedef struct {
    IAudioClient *client;
    IAudioCaptureClient *cap;
    int rate, ch, bits;
    bool is_float;
    int16_t *ring; /* REC_AUD_RING stereo frames */
    int rd, wr, count;
    double frac;
    float prev_l, prev_r;
} RecAudSrc;

typedef struct {
    HMODULE dxgi, d3d11, mfplat, mfreadwrite, ole32;
    PFN_MFShutdown mf_shutdown;
    PFN_CoUninitialize co_uninit;
    PFN_CoCreateInstance co_create;
    PFN_CoTaskMemFree co_free;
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
    int src_x, src_y, out_w, out_h;
    float scale;
    DXGI_MODE_ROTATION rotation;
    D3D11_BOX crop;
    HMONITOR mon;
    RECT region;
    int format, fps;
    bool gdi_mode;
    Img gdi;

    uint32_t *clean_bgra; /* unmodified cropped desktop frame */
    uint32_t *work_bgra;  /* composited with ripples + cursor */
    uint8_t *nv12;

    /* MF video + optional audio writer */
    IMFSinkWriter *writer;
    DWORD vstream, astream;
    bool audio_on;
    RecAudSrc aud_sys, aud_mic;
    int64_t aud_written;

    /* WIC incremental dirty-rect GIF writer */
    IWICImagingFactory *wic;
    IWICStream *gstream;
    IWICBitmapEncoder *genc;
    uint32_t *gif_pending, *gif_tile;
    size_t gif_tile_cap;
    bool gif_have_pending;
    RECT gif_dirty;
    double gif_start_ms, gif_cs_err;
    unsigned gif_written;

    RecCursor cur;
    RecRipple rip[REC_MAX_RIPPLE];
    bool btn_l, btn_r;
} Rec;

/* ---- shared parsing & logging --------------------------------------------------- */

void rec_log(const WCHAR *stage, HRESULT hr)
{
    WCHAR path[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"SNIPLITE_RECORD_LOG", path, COUNTOF(path));
    if (!n || n >= COUNTOF(path))
        return;
    HANDLE f = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return;
    WCHAR buf[256];
    int len = wsprintfW(buf, L"%s hr=0x%08X\r\n", stage, (unsigned)hr);
    DWORD written;
    WriteFile(f, buf, (DWORD)len * sizeof(WCHAR), &written, NULL);
    CloseHandle(f);
}

bool rec_int(const WCHAR *s, int *out)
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

bool rec_region(WCHAR **args, RECT *region)
{
    int x, y, w, h;
    if (!rec_int(args[0], &x) || !rec_int(args[1], &y) || !rec_int(args[2], &w) || !rec_int(args[3], &h) ||
        w < 2 || h < 2 || (int64_t)x + w > INT32_MAX || (int64_t)y + h > INT32_MAX)
        return false;
    *region = (RECT){x, y, x + w, y + h};
    return true;
}

/* ---- pixels (rotation-normalized BGRA & SSE2 BT.709 NV12) ---------------------- */

typedef struct {
    const uint32_t *base;
    ptrdiff_t dx, dy;
} RecPixels;

/* DXGI provides the surface in the display's orientation. Normalize the crop
 * into standard top-down screen order when updating clean_bgra. */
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

static void bgra_copy_clean(Rec *r, const uint8_t *src, int pitch)
{
    RecPixels pixels = screen_pixels(r, src, pitch);
    for (int j = 0; j < r->out_h; j++) {
        const uint32_t *s = pixels.base + j * pixels.dy;
        uint32_t *d = r->clean_bgra + (size_t)j * (size_t)r->out_w;
        if (pixels.dx == 1) {
            memcpy(d, s, (size_t)r->out_w * 4);
        } else {
            for (int i = 0; i < r->out_w; i++)
                d[i] = s[i * pixels.dx];
        }
    }
}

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

static void bgra_to_nv12(Rec *r, const uint32_t *src)
{
    const int w = r->out_w, h = r->out_h;
    const __m128i zero = _mm_setzero_si128(), y_bias = _mm_set1_epi32(128 + 16 * 256);
    const __m128i y_weight = _mm_setr_epi16(16, 157, 47, 0, 16, 157, 47, 0);
    const __m128i u_weight = _mm_setr_epi16(112, -87, -26, 0, 112, -87, -26, 0);
    const __m128i v_weight = _mm_setr_epi16(-10, -102, 112, 0, -10, -102, 112, 0);
    const __m128i chroma_bias = _mm_set1_epi32(128 + 128 * 256);
    for (int j = 0; j < h; j += 2) {
        const uint32_t *p0 = src + (size_t)j * (size_t)w, *p1 = p0 + w;
        uint8_t *y0 = r->nv12 + (size_t)j * (size_t)w, *y1 = y0 + w;
        uint8_t *uv = r->nv12 + ((size_t)w * (size_t)h + (size_t)(j / 2) * (size_t)w);
        int i = 0;
        for (; i + 4 <= w; i += 4) {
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
        for (; i < w; i += 2)
            nv12_pair(y0 + i, y1 + i, uv + i, p0[i], p0[i + 1], p1[i], p1[i + 1]);
    }
}

/* ---- cursor & click ripple ------------------------------------------------------ */

static void rec_cursor_free(RecCursor *c)
{
    mem_free(c->px);
    mem_free(c->alpha);
    c->px = NULL;
    c->alpha = NULL;
    c->w = c->h = 0;
}

static bool cursor_decode_mask(HBITMAP hbmMask, int w, int h, uint32_t *px, uint8_t *a)
{
    BITMAP mb = {0};
    if (!hbmMask || !GetObjectW(hbmMask, sizeof mb, &mb) || mb.bmWidth != w || mb.bmHeight < h * 2)
        return false;
    int stride = ((w + 31) / 32) * 4;
    uint8_t *bits = mem_alloc((size_t)stride * (size_t)h * 2);
    if (!bits)
        return false;
    BITMAPINFO mi = {0};
    mi.bmiHeader.biSize = sizeof mi.bmiHeader;
    mi.bmiHeader.biWidth = w;
    mi.bmiHeader.biHeight = -2 * h;
    mi.bmiHeader.biPlanes = 1;
    mi.bmiHeader.biBitCount = 1;
    mi.bmiHeader.biCompression = BI_RGB;
    HDC dc = GetDC(NULL);
    int got = dc && GetDIBits(dc, hbmMask, 0, 2 * h, bits, &mi, DIB_RGB_COLORS);
    if (dc)
        ReleaseDC(NULL, dc);
    if (got) {
        for (int j = 0; j < h; j++)
            for (int i = 0; i < w; i++) {
                int byte = i >> 3, bit = 7 - (i & 7);
                int and_bit = (bits[j * stride + byte] >> bit) & 1;
                int xor_bit = (bits[(h + j) * stride + byte] >> bit) & 1;
                int k = j * w + i;
                if (and_bit) {
                    a[k] = 0;
                    px[k] = xor_bit ? 0xFFFFFFFFu : 0; /* 0xFFFFFFFF marks XOR invert (I-beam) */
                } else {
                    px[k] = xor_bit ? 0x00FFFFFFu : 0;
                    a[k] = 255;
                }
            }
    }
    mem_free(bits);
    return got != 0;
}

static void rec_cursor_load(Rec *r, HCURSOR hcur)
{
    RecCursor *c = &r->cur;
    rec_cursor_free(c);
    c->handle = hcur;
    ICONINFO ii;
    if (!GetIconInfo(hcur, &ii))
        return;
    BITMAP bm = {0};
    int w = 0, h = 0;
    bool ok = false;
    if (ii.hbmColor && GetObjectW(ii.hbmColor, sizeof bm, &bm)) {
        w = bm.bmWidth;
        h = bm.bmHeight;
        if (w > 0 && h > 0 && w <= 256 && h <= 256) {
            uint32_t *px = mem_alloc((size_t)w * (size_t)h * 4);
            uint8_t *a = mem_alloc((size_t)w * (size_t)h);
            if (px && a) {
                BITMAPINFO bi = {0};
                bi.bmiHeader.biSize = sizeof bi.bmiHeader;
                bi.bmiHeader.biWidth = w;
                bi.bmiHeader.biHeight = -h;
                bi.bmiHeader.biPlanes = 1;
                bi.bmiHeader.biBitCount = 32;
                bi.bmiHeader.biCompression = BI_RGB;
                HDC dc = GetDC(NULL);
                int got = dc && GetDIBits(dc, ii.hbmColor, 0, h, px, &bi, DIB_RGB_COLORS);
                if (dc)
                    ReleaseDC(NULL, dc);
                if (got) {
                    bool any = false;
                    for (int i = 0; i < w * h; i++) {
                        a[i] = (uint8_t)(px[i] >> 24);
                        px[i] &= 0x00FFFFFFu;
                        any |= a[i] != 0;
                    }
                    if (!any && ii.hbmMask)
                        cursor_decode_mask(ii.hbmMask, w, h, px, a);
                    c->px = px;
                    c->alpha = a;
                    c->w = w;
                    c->h = h;
                    ok = true;
                }
            }
            if (!ok) {
                mem_free(px);
                mem_free(a);
            }
        }
    } else if (ii.hbmMask && GetObjectW(ii.hbmMask, sizeof bm, &bm)) {
        w = bm.bmWidth;
        h = bm.bmHeight / 2;
        if (w > 0 && h > 0 && w <= 256 && h <= 256) {
            uint32_t *px = mem_alloc((size_t)w * (size_t)h * 4);
            uint8_t *a = mem_alloc((size_t)w * (size_t)h);
            if (px && a && cursor_decode_mask(ii.hbmMask, w, h, px, a)) {
                c->px = px;
                c->alpha = a;
                c->w = w;
                c->h = h;
                ok = true;
            } else {
                mem_free(px);
                mem_free(a);
            }
        }
    }
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    if (!ok)
        return;

    int ow = w, oh = h;
    UINT dpi = (UINT)(96.f * r->scale + 0.5f);
    int tw = GetSystemMetricsForDpi(SM_CXCURSOR, dpi);
    if (tw < 8 || tw > 256)
        tw = ow;
    int th = MAXI(1, oh * tw / ow);
    if (tw != ow || th != oh) {
        uint32_t *np = mem_alloc((size_t)tw * (size_t)th * 4);
        uint8_t *na = mem_alloc((size_t)tw * (size_t)th);
        if (np && na) {
            for (int j = 0; j < th; j++)
                for (int i = 0; i < tw; i++) {
                    int sx = i * ow / tw, sy = j * oh / th;
                    np[j * tw + i] = c->px[sy * ow + sx];
                    na[j * tw + i] = c->alpha[sy * ow + sx];
                }
            mem_free(c->px);
            mem_free(c->alpha);
            c->px = np;
            c->alpha = na;
            c->w = tw;
            c->h = th;
        } else {
            mem_free(np);
            mem_free(na);
        }
    }
    c->hot_x = (int)((int64_t)ii.xHotspot * c->w / ow);
    c->hot_y = (int)((int64_t)ii.yHotspot * c->h / oh);
}

static void rec_ripple_spawn(Rec *r, int sx, int sy, bool right, double now)
{
    int slot = 0;
    double oldest = 1e30;
    for (int i = 0; i < REC_MAX_RIPPLE; i++) {
        if (!r->rip[i].active) {
            slot = i;
            break;
        }
        if (r->rip[i].t0 < oldest) {
            oldest = r->rip[i].t0;
            slot = i;
        }
    }
    r->rip[slot].active = true;
    r->rip[slot].right = right;
    r->rip[slot].x = sx - r->region.left;
    r->rip[slot].y = sy - r->region.top;
    r->rip[slot].t0 = now;
}

static void rec_ripple_poll_and_draw(Rec *r, bool enabled, double now)
{
    bool dl = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    bool dr = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
    if (enabled && ((dl && !r->btn_l) || (dr && !r->btn_r))) {
        POINT pt;
        if (GetCursorPos(&pt)) {
            if (dl && !r->btn_l)
                rec_ripple_spawn(r, pt.x, pt.y, false, now);
            if (dr && !r->btn_r)
                rec_ripple_spawn(r, pt.x, pt.y, true, now);
        }
    }
    r->btn_l = dl;
    r->btn_r = dr;

    Surf s = {r->work_bgra, r->out_w, 0, 0, {0, 0, r->out_w, r->out_h}};
    for (int i = 0; i < REC_MAX_RIPPLE; i++) {
        RecRipple *rp = &r->rip[i];
        if (!rp->active)
            continue;
        double age = now - rp->t0;
        if (age < 0.0 || age >= 360.0) {
            rp->active = false;
            continue;
        }
        float t = (float)(age / 360.0);
        float ease = 1.f - (1.f - t) * (1.f - t);
        float rad = (6.f + 22.f * ease) * r->scale;
        int alpha = CLAMPI((int)((1.f - t) * 225.f), 0, 255);
        uint32_t col = rp->right ? 0xFF8C24u : 0x1A8CFFu;
        d_disc(&s, (float)rp->x + 0.5f, (float)rp->y + 0.5f, rad, col, alpha / 4);
        d_ellipse(&s, (float)rp->x + 0.5f, (float)rp->y + 0.5f, rad, rad, 2.2f * r->scale, col, alpha);
    }
}

static void rec_cursor_composite(Rec *r)
{
    RecCursor *c = &r->cur;
    CURSORINFO ci = {sizeof ci};
    if (!GetCursorInfo(&ci) || !(ci.flags & CURSOR_SHOWING))
        return;
    if (ci.hCursor != c->handle)
        rec_cursor_load(r, ci.hCursor);
    if (!c->px)
        return;
    int cx = (int)ci.ptScreenPos.x - r->region.left - c->hot_x;
    int cy = (int)ci.ptScreenPos.y - r->region.top - c->hot_y;
    for (int j = 0; j < c->h; j++) {
        int y = cy + j;
        if (y < 0 || y >= r->out_h)
            continue;
        uint32_t *row = r->work_bgra + (size_t)y * (size_t)r->out_w;
        for (int i = 0; i < c->w; i++) {
            int x = cx + i;
            if (x < 0 || x >= r->out_w)
                continue;
            uint8_t a = c->alpha[j * c->w + i];
            uint32_t fg = c->px[j * c->w + i], bg = row[x];
            if (!a) {
                if (fg == 0xFFFFFFFFu)
                    row[x] = (bg ^ 0x00FFFFFFu) | 0xFF000000u;
                continue;
            }
            if (a == 255) {
                row[x] = (fg & 0xFFFFFFu) | 0xFF000000u;
            } else {
                int nb = 255 - a;
                int rr = (((fg >> 16) & 255) * a + ((bg >> 16) & 255) * nb + 127) / 255;
                int gg = (((fg >> 8) & 255) * a + ((bg >> 8) & 255) * nb + 127) / 255;
                int bb = ((fg & 255) * a + (bg & 255) * nb + 127) / 255;
                row[x] = 0xFF000000u | ((uint32_t)rr << 16) | ((uint32_t)gg << 8) | (uint32_t)bb;
            }
        }
    }
}

/* ---- DXGI capture (4-rotation crop) + GDI fallback ------------------------------ */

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
        int ow = (selected.right - selected.left) & ~1;
        int oh = (selected.bottom - selected.top) & ~1;
        if (dd.ModeDesc.Format == DXGI_FORMAT_B8G8R8A8_UNORM && ow >= 2 && oh >= 2) {
            r->dev = dev;
            r->ctx = ctx;
            r->dupl = dupl;
            r->src_x = selected.left - desc->DesktopCoordinates.left;
            r->src_y = selected.top - desc->DesktopCoordinates.top;
            r->out_w = ow;
            r->out_h = oh;
            r->region = (RECT){selected.left, selected.top, selected.left + ow, selected.top + oh};
            r->rotation = desc->Rotation;
            r->crop = texture_crop(r, desc->DesktopCoordinates.right - desc->DesktopCoordinates.left,
                                   desc->DesktopCoordinates.bottom - desc->DesktopCoordinates.top);
            return S_OK;
        }
        hr = DXGI_ERROR_UNSUPPORTED;
    }
    if (dupl) IDXGIOutputDuplication_Release(dupl);
    if (ctx) ID3D11DeviceContext_Release(ctx);
    if (dev) ID3D11Device_Release(dev);
    return hr;
}

static HRESULT rec_open_output(Rec *r, HMONITOR mon, RECT region)
{
    if (!r->create_factory || !r->create_device)
        return E_NOINTERFACE;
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

static void rec_release_display(Rec *r)
{
    if (r->dupl) { IDXGIOutputDuplication_Release(r->dupl); r->dupl = NULL; }
    if (r->staging) { ID3D11Texture2D_Release(r->staging); r->staging = NULL; }
    if (r->ctx) { ID3D11DeviceContext_Release(r->ctx); r->ctx = NULL; }
    if (r->dev) { ID3D11Device_Release(r->dev); r->dev = NULL; }
}

static HRESULT rec_open_capture(Rec *r)
{
    HRESULT hr = rec_open_output(r, r->mon, r->region);
    if (SUCCEEDED(hr))
        hr = rec_open_staging(r);
    if (FAILED(hr)) {
        rec_log(L"DXGI unavailable, trying GDI", hr);
        rec_release_display(r);
        hr = rec_open_gdi(r, r->mon, r->region);
    }
    return hr;
}

static HRESULT rec_reopen(Rec *r)
{
    int w = r->out_w, h = r->out_h;
    rec_release_display(r);
    HMONITOR mon = MonitorFromRect(&r->region, MONITOR_DEFAULTTONULL);
    HRESULT hr = mon ? rec_open_output(r, mon, r->region) : E_FAIL;
    if (SUCCEEDED(hr) && (r->out_w != w || r->out_h != h))
        hr = E_ABORT;
    if (SUCCEEDED(hr))
        hr = rec_open_staging(r);
    r->out_w = w;
    r->out_h = h;
    if (FAILED(hr))
        rec_release_display(r);
    return hr;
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
    GdiFlush();
    memcpy(r->clean_bgra, r->gdi.px, (size_t)r->out_w * (size_t)r->out_h * 4);
    *got = true;
    return S_OK;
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
        if (r->crop.right <= desc.Width && r->crop.bottom <= desc.Height &&
            desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM) {
            ID3D11DeviceContext_CopySubresourceRegion(r->ctx, (ID3D11Resource *)r->staging, 0, 0, 0, 0,
                                                      (ID3D11Resource *)tex, 0, &r->crop);
            copied = true;
        }
        ID3D11Texture2D_Release(tex);
    }
    if (res)
        IDXGIResource_Release(res);
    IDXGIOutputDuplication_ReleaseFrame(r->dupl);
    if (!copied)
        return S_FALSE;

    D3D11_MAPPED_SUBRESOURCE map;
    hr = ID3D11DeviceContext_Map(r->ctx, (ID3D11Resource *)r->staging, 0, D3D11_MAP_READ, 0, &map);
    if (FAILED(hr))
        return hr;
    bgra_copy_clean(r, map.pData, (int)map.RowPitch);
    ID3D11DeviceContext_Unmap(r->ctx, (ID3D11Resource *)r->staging, 0);
    *got = true;
    return S_OK;
}

/* ---- WASAPI audio (loopback & microphone -> 48kHz stereo PCM16 ring) ------------ */

static void rec_aud_src_close(RecAudSrc *s)
{
    if (s->client) {
        IAudioClient_Stop(s->client);
        IAudioClient_Release(s->client);
        s->client = NULL;
    }
    if (s->cap) {
        IAudioCaptureClient_Release(s->cap);
        s->cap = NULL;
    }
    mem_free(s->ring);
    s->ring = NULL;
    s->rd = s->wr = s->count = 0;
}

static bool rec_aud_src_open(Rec *r, RecAudSrc *s, IMMDeviceEnumerator *en, bool loopback)
{
    memset(s, 0, sizeof *s);
    IMMDevice *dev = NULL;
    HRESULT hr = IMMDeviceEnumerator_GetDefaultAudioEndpoint(en, loopback ? eRender : eCapture, eConsole, &dev);
    if (FAILED(hr) || !dev)
        return false;
    hr = IMMDevice_Activate(dev, &k_iid_ac, CLSCTX_ALL, NULL, (void **)&s->client);
    IMMDevice_Release(dev);
    if (FAILED(hr) || !s->client)
        return false;
    WAVEFORMATEX *wf = NULL;
    hr = IAudioClient_GetMixFormat(s->client, &wf);
    if (FAILED(hr) || !wf) {
        rec_aud_src_close(s);
        return false;
    }
    bool fmt_ok = false;
    if (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT && wf->wBitsPerSample == 32) {
        s->is_float = true;
        fmt_ok = true;
    } else if (wf->wFormatTag == WAVE_FORMAT_PCM && wf->wBitsPerSample == 16) {
        s->is_float = false;
        fmt_ok = true;
    } else if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
        WAVEFORMATEXTENSIBLE *ex = (WAVEFORMATEXTENSIBLE *)wf;
        if (!memcmp(&ex->SubFormat, &k_sub_float, sizeof(GUID)) && wf->wBitsPerSample == 32) {
            s->is_float = true;
            fmt_ok = true;
        } else if (!memcmp(&ex->SubFormat, &k_sub_pcm, sizeof(GUID)) && wf->wBitsPerSample == 16) {
            s->is_float = false;
            fmt_ok = true;
        }
    }
    s->rate = (int)wf->nSamplesPerSec;
    s->ch = (int)wf->nChannels;
    s->bits = (int)wf->wBitsPerSample;
    if (fmt_ok && s->rate >= 8000 && s->rate <= 192000 && s->ch >= 1) {
        DWORD flags = loopback ? AUDCLNT_STREAMFLAGS_LOOPBACK : 0;
        hr = IAudioClient_Initialize(s->client, AUDCLNT_SHAREMODE_SHARED, flags, 2000000, 0, wf, NULL);
    } else {
        hr = E_FAIL;
    }
    r->co_free(wf);
    if (FAILED(hr)) {
        rec_aud_src_close(s);
        return false;
    }
    hr = IAudioClient_GetService(s->client, &k_iid_acc, (void **)&s->cap);
    if (FAILED(hr) || !s->cap) {
        rec_aud_src_close(s);
        return false;
    }
    s->ring = mem_alloc((size_t)REC_AUD_RING * 2 * sizeof(int16_t));
    if (!s->ring || FAILED(IAudioClient_Start(s->client))) {
        rec_aud_src_close(s);
        return false;
    }
    return true;
}

static inline int16_t f32_to_i16(float v)
{
    int x = (int)lroundf(fmaxf(-1.f, fminf(1.f, v)) * 32767.f);
    return (int16_t)CLAMPI(x, -32768, 32767);
}

static void rec_aud_push(RecAudSrc *s, int16_t l, int16_t r)
{
    if (s->count >= REC_AUD_RING) {
        s->rd = (s->rd + 1) % REC_AUD_RING;
        s->count--;
    }
    s->ring[s->wr * 2] = l;
    s->ring[s->wr * 2 + 1] = r;
    s->wr = (s->wr + 1) % REC_AUD_RING;
    s->count++;
}

static void rec_aud_src_drain(RecAudSrc *s, bool discard)
{
    if (!s->cap)
        return;
    const double step = (double)s->rate / (double)REC_AUD_RATE;
    UINT32 pkt = 0;
    while (SUCCEEDED(IAudioCaptureClient_GetNextPacketSize(s->cap, &pkt)) && pkt > 0) {
        BYTE *data = NULL;
        UINT32 nf = 0;
        DWORD flags = 0;
        if (FAILED(IAudioCaptureClient_GetBuffer(s->cap, &data, &nf, &flags, NULL, NULL)))
            break;
        if (!discard && nf > 0) {
            bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || !data;
            for (UINT32 i = 0; i < nf; i++) {
                float fl = 0.f, fr = 0.f;
                if (!silent) {
                    if (s->is_float) {
                        const float *p = (const float *)data + (size_t)i * (size_t)s->ch;
                        fl = p[0];
                        fr = s->ch > 1 ? p[1] : fl;
                    } else {
                        const int16_t *p = (const int16_t *)data + (size_t)i * (size_t)s->ch;
                        fl = (float)p[0] / 32768.f;
                        fr = s->ch > 1 ? (float)p[1] / 32768.f : fl;
                    }
                }
                while (s->frac < 1.0) {
                    float t = (float)s->frac;
                    float ol = s->prev_l + (fl - s->prev_l) * t;
                    float orv = s->prev_r + (fr - s->prev_r) * t;
                    rec_aud_push(s, f32_to_i16(ol), f32_to_i16(orv));
                    s->frac += step;
                }
                s->frac -= 1.0;
                s->prev_l = fl;
                s->prev_r = fr;
            }
            if (s->count > REC_AUD_RATE / 4) {
                int drop = s->count - REC_AUD_RATE / 8;
                s->rd = (s->rd + drop) % REC_AUD_RING;
                s->count -= drop;
            }
        }
        IAudioCaptureClient_ReleaseBuffer(s->cap, nf);
    }
}

static bool rec_aud_pop(RecAudSrc *s, int16_t *l, int16_t *r)
{
    if (!s->cap || s->count <= 0)
        return false;
    *l = s->ring[s->rd * 2];
    *r = s->ring[s->rd * 2 + 1];
    s->rd = (s->rd + 1) % REC_AUD_RING;
    s->count--;
    return true;
}

static bool rec_aud_open(Rec *r, int mode)
{
    if (mode == REC_AUD_OFF || !r->co_create || !r->co_free)
        return false;
    IMMDeviceEnumerator *en = NULL;
    if (FAILED(r->co_create(&k_clsid_mmdev, NULL, CLSCTX_ALL, &k_iid_mmdev, (void **)&en)) || !en)
        return false;
    bool ok = false;
    if (mode == REC_AUD_SYS || mode == REC_AUD_BOTH)
        ok |= rec_aud_src_open(r, &r->aud_sys, en, true);
    if (mode == REC_AUD_MIC || mode == REC_AUD_BOTH)
        ok |= rec_aud_src_open(r, &r->aud_mic, en, false);
    IMMDeviceEnumerator_Release(en);
    return ok;
}

/* ---- WIC incremental dirty-rect animated GIF writer ----------------------------- */

static HRESULT rec_gif_open(Rec *r, const WCHAR *path)
{
    HRESULT hr = r->co_create(&k_clsid_wic, NULL, CLSCTX_INPROC_SERVER, &k_iid_wic, (void **)&r->wic);
    if (FAILED(hr))
        return hr;
    hr = IWICImagingFactory_CreateStream(r->wic, &r->gstream);
    if (FAILED(hr))
        return hr;
    hr = IWICStream_InitializeFromFilename(r->gstream, path, GENERIC_WRITE);
    if (FAILED(hr))
        return hr;
    hr = IWICImagingFactory_CreateEncoder(r->wic, &k_fmt_gif, NULL, &r->genc);
    if (FAILED(hr))
        return hr;
    hr = IWICBitmapEncoder_Initialize(r->genc, (IStream *)r->gstream, WICBitmapEncoderNoCache);
    if (FAILED(hr))
        return hr;
    IWICMetadataQueryWriter *mqw = NULL;
    if (SUCCEEDED(IWICBitmapEncoder_GetMetadataQueryWriter(r->genc, &mqw)) && mqw) {
        static const BYTE kApp[11] = {'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0'};
        static const BYTE kData[4] = {3, 1, 0, 0};
        PROPVARIANT pv;
        memset(&pv, 0, sizeof pv);
        pv.vt = VT_UI1 | VT_VECTOR;
        pv.caub.cElems = sizeof kApp;
        pv.caub.pElems = (BYTE *)kApp;
        IWICMetadataQueryWriter_SetMetadataByName(mqw, L"/appext/Application", &pv);
        pv.caub.cElems = sizeof kData;
        pv.caub.pElems = (BYTE *)kData;
        IWICMetadataQueryWriter_SetMetadataByName(mqw, L"/appext/Data", &pv);
        IWICMetadataQueryWriter_Release(mqw);
    }
    return S_OK;
}

static bool bgra_diff(const uint32_t *a, const uint32_t *b, int w, int h, RECT *out)
{
    int min_x = w, min_y = h, max_x = -1, max_y = -1;
    for (int y = 0; y < h; y++) {
        const uint32_t *pa = a + (size_t)y * (size_t)w;
        const uint32_t *pb = b + (size_t)y * (size_t)w;
        int row_l = -1, row_r = -1;
        for (int x = 0; x < w; x++) {
            if ((pa[x] ^ pb[x]) & 0x00FFFFFFu) {
                if (row_l < 0)
                    row_l = x;
                row_r = x;
            }
        }
        if (row_l >= 0) {
            if (y < min_y) min_y = y;
            max_y = y;
            if (row_l < min_x) min_x = row_l;
            if (row_r > max_x) max_x = row_r;
        }
    }
    if (max_x < 0)
        return false;
    *out = (RECT){min_x, min_y, max_x + 1, max_y + 1};
    return true;
}

static HRESULT rec_gif_write_frame(Rec *r, RECT dirty, int delay_cs)
{
    int rw = dirty.right - dirty.left, rh = dirty.bottom - dirty.top;
    if (rw <= 0 || rh <= 0)
        return S_OK;
    const uint32_t *src = r->gif_pending + (size_t)dirty.top * (size_t)r->out_w + (size_t)dirty.left;
    if (rw != r->out_w) {
        size_t need = (size_t)rw * (size_t)rh * 4;
        if (need > r->gif_tile_cap) {
            uint32_t *buf = mem_grow(r->gif_tile, need);
            if (!buf)
                return E_OUTOFMEMORY;
            r->gif_tile = buf;
            r->gif_tile_cap = need;
        }
        for (int j = 0; j < rh; j++)
            memcpy(r->gif_tile + (size_t)j * (size_t)rw, src + (size_t)j * (size_t)r->out_w, (size_t)rw * 4);
        src = r->gif_tile;
    }

    IWICBitmapFrameEncode *frame = NULL;
    IWICBitmap *bmp = NULL;
    IWICPalette *pal = NULL;
    IWICFormatConverter *conv = NULL;
    HRESULT hr = IWICBitmapEncoder_CreateNewFrame(r->genc, &frame, NULL);
    if (FAILED(hr))
        goto done;
    hr = IWICBitmapFrameEncode_Initialize(frame, NULL);
    if (FAILED(hr))
        goto done;
    IWICMetadataQueryWriter *mqw = NULL;
    if (SUCCEEDED(IWICBitmapFrameEncode_GetMetadataQueryWriter(frame, &mqw)) && mqw) {
        PROPVARIANT pv;
        memset(&pv, 0, sizeof pv);
        pv.vt = VT_UI2;
        pv.uiVal = (USHORT)CLAMPI(delay_cs, 2, 65535);
        IWICMetadataQueryWriter_SetMetadataByName(mqw, L"/grctlext/Delay", &pv);
        pv.vt = VT_UI1;
        pv.bVal = 1; /* keep prior pixels intact so dirty sub-frames compose cleanly */
        IWICMetadataQueryWriter_SetMetadataByName(mqw, L"/grctlext/Disposal", &pv);
        if (dirty.left || dirty.top) {
            pv.vt = VT_UI2;
            pv.uiVal = (USHORT)dirty.left;
            IWICMetadataQueryWriter_SetMetadataByName(mqw, L"/imgdesc/Left", &pv);
            pv.uiVal = (USHORT)dirty.top;
            IWICMetadataQueryWriter_SetMetadataByName(mqw, L"/imgdesc/Top", &pv);
        }
        IWICMetadataQueryWriter_Release(mqw);
    }
    UINT stride = (UINT)rw * 4;
    hr = IWICImagingFactory_CreateBitmapFromMemory(r->wic, (UINT)rw, (UINT)rh, &k_wic_bgr32, stride,
                                                   stride * (UINT)rh, (BYTE *)src, &bmp);
    if (FAILED(hr))
        goto done;
    hr = IWICImagingFactory_CreatePalette(r->wic, &pal);
    if (FAILED(hr))
        goto done;
    hr = IWICPalette_InitializeFromBitmap(pal, (IWICBitmapSource *)bmp, 256, FALSE);
    if (FAILED(hr))
        goto done;
    hr = IWICImagingFactory_CreateFormatConverter(r->wic, &conv);
    if (FAILED(hr))
        goto done;
    hr = IWICFormatConverter_Initialize(conv, (IWICBitmapSource *)bmp, &k_wic_idx8,
                                        WICBitmapDitherTypeErrorDiffusion, pal, 0.0, WICBitmapPaletteTypeCustom);
    if (FAILED(hr))
        goto done;
    WICPixelFormatGUID pf = k_wic_idx8;
    hr = IWICBitmapFrameEncode_SetSize(frame, (UINT)rw, (UINT)rh);
    if (SUCCEEDED(hr))
        hr = IWICBitmapFrameEncode_SetPixelFormat(frame, &pf);
    if (SUCCEEDED(hr))
        hr = IWICBitmapFrameEncode_SetPalette(frame, pal);
    if (SUCCEEDED(hr))
        hr = IWICBitmapFrameEncode_WriteSource(frame, (IWICBitmapSource *)conv, NULL);
    if (SUCCEEDED(hr))
        hr = IWICBitmapFrameEncode_Commit(frame);
done:
    if (conv) IWICFormatConverter_Release(conv);
    if (pal) IWICPalette_Release(pal);
    if (bmp) IWICBitmap_Release(bmp);
    if (frame) IWICBitmapFrameEncode_Release(frame);
    if (SUCCEEDED(hr))
        r->gif_written++;
    return hr;
}

static HRESULT rec_gif_flush(Rec *r, double end_ms)
{
    if (!r->gif_have_pending)
        return S_OK;
    double dur_cs = (end_ms - r->gif_start_ms) / 10.0 + r->gif_cs_err;
    int delay_cs = (int)(dur_cs + 0.5);
    if (delay_cs < 2)
        delay_cs = 2;
    if (delay_cs > 65535)
        delay_cs = 65535;
    r->gif_cs_err = dur_cs - delay_cs;
    return rec_gif_write_frame(r, r->gif_dirty, delay_cs);
}

static HRESULT rec_gif_step(Rec *r, double elapsed_ms)
{
    size_t bytes = (size_t)r->out_w * (size_t)r->out_h * 4;
    if (!r->gif_have_pending) {
        memcpy(r->gif_pending, r->work_bgra, bytes);
        r->gif_dirty = (RECT){0, 0, r->out_w, r->out_h};
        r->gif_start_ms = elapsed_ms;
        r->gif_have_pending = true;
        return S_OK;
    }
    RECT dirty;
    if (!bgra_diff(r->gif_pending, r->work_bgra, r->out_w, r->out_h, &dirty)) {
        if (elapsed_ms - r->gif_start_ms >= 600000.0) {
            HRESULT hr = rec_gif_flush(r, elapsed_ms);
            if (FAILED(hr))
                return hr;
            r->gif_dirty = (RECT){0, 0, 1, 1};
            r->gif_start_ms = elapsed_ms;
        }
        return S_OK;
    }
    HRESULT hr = rec_gif_flush(r, elapsed_ms);
    if (FAILED(hr))
        return hr;
    memcpy(r->gif_pending, r->work_bgra, bytes);
    r->gif_dirty = dirty;
    r->gif_start_ms = elapsed_ms;
    return S_OK;
}

static HRESULT rec_gif_finish(Rec *r, double end_ms)
{
    HRESULT hr = rec_gif_flush(r, end_ms);
    r->gif_have_pending = false;
    return hr;
}

/* ---- Media Foundation H.264/WMV + optional AAC writer --------------------------- */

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

static HRESULT rec_set_video_input(Rec *r, IMFMediaType *in)
{
    SYSTEM_INFO cpu;
    GetSystemInfo(&cpu);
    IMFAttributes *params = NULL;
    if (cpu.dwNumberOfProcessors > REC_ENCODER_THREADS && r->create_attributes &&
        SUCCEEDED(r->create_attributes(&params, 1))) {
        HRESULT hr = IMFAttributes_SetUINT32(params, &k_enc_threads, REC_ENCODER_THREADS);
        if (SUCCEEDED(hr))
            hr = IMFSinkWriter_SetInputMediaType(r->writer, r->vstream, in, params);
        IMFAttributes_Release(params);
        if (SUCCEEDED(hr))
            return hr;
    }
    return IMFSinkWriter_SetInputMediaType(r->writer, r->vstream, in, NULL);
}

static HRESULT rec_open_writer_try(Rec *r, const WCHAR *path, RecOptions options, bool with_audio)
{
    int fps = r->fps;
    IMFAttributes *attrs = NULL;
    IMFMediaType *vout = NULL, *vin = NULL, *aout = NULL, *ain = NULL;
    if (r->create_attributes && SUCCEEDED(r->create_attributes(&attrs, 2))) {
        IMFAttributes_SetUINT32(attrs, &k_rw_hw_transforms, 1);
        IMFAttributes_SetUINT32(attrs, &k_sw_disable_throttle, 1);
    }
    HRESULT hr = r->create_writer(path, NULL, attrs, &r->writer);
    if (attrs)
        IMFAttributes_Release(attrs);
    if (FAILED(hr))
        goto done;
    hr = r->create_media_type(&vout);
    if (FAILED(hr))
        goto done;
    IMFMediaType_SetGUID(vout, &k_mt_major, &k_mt_video);
    IMFMediaType_SetGUID(vout, &k_mt_subtype, r->format == REC_FORMAT_WMV ? &k_fmt_wmv3 : &k_fmt_h264);
    hr = IMFMediaType_SetUINT32(vout, &k_mt_bitrate, rec_bitrate(r, options));
    if (FAILED(hr))
        goto done;
    IMFMediaType_SetUINT32(vout, &k_mt_interlace, 2);
    IMFMediaType_SetUINT64(vout, &k_mt_frame_size, ((UINT64)r->out_w << 32) | (UINT32)r->out_h);
    IMFMediaType_SetUINT64(vout, &k_mt_frame_rate, ((UINT64)fps << 32) | 1);
    IMFMediaType_SetUINT64(vout, &k_mt_par, (1ULL << 32) | 1);
    IMFMediaType_SetUINT32(vout, &k_mt_yuv_matrix, MFVideoTransferMatrix_BT709);
    IMFMediaType_SetUINT32(vout, &k_mt_nominal_range, MFNominalRange_16_235);
    hr = IMFSinkWriter_AddStream(r->writer, vout, &r->vstream);
    if (FAILED(hr))
        goto done;

    hr = r->create_media_type(&vin);
    if (FAILED(hr))
        goto done;
    IMFMediaType_SetGUID(vin, &k_mt_major, &k_mt_video);
    IMFMediaType_SetGUID(vin, &k_mt_subtype, &k_fmt_nv12);
    IMFMediaType_SetUINT32(vin, &k_mt_interlace, 2);
    IMFMediaType_SetUINT32(vin, &k_mt_stride, (UINT32)r->out_w);
    IMFMediaType_SetUINT32(vin, &k_mt_indep, 1);
    IMFMediaType_SetUINT32(vin, &k_mt_fixed, 1);
    IMFMediaType_SetUINT64(vin, &k_mt_frame_size, ((UINT64)r->out_w << 32) | (UINT32)r->out_h);
    IMFMediaType_SetUINT64(vin, &k_mt_frame_rate, ((UINT64)fps << 32) | 1);
    IMFMediaType_SetUINT64(vin, &k_mt_par, (1ULL << 32) | 1);
    IMFMediaType_SetUINT32(vin, &k_mt_yuv_matrix, MFVideoTransferMatrix_BT709);
    IMFMediaType_SetUINT32(vin, &k_mt_nominal_range, MFNominalRange_16_235);
    hr = rec_set_video_input(r, vin);
    if (FAILED(hr))
        goto done;

    if (with_audio) {
        hr = r->create_media_type(&aout);
        if (FAILED(hr))
            goto done;
        IMFMediaType_SetGUID(aout, &k_mt_major, &k_mt_audio);
        IMFMediaType_SetGUID(aout, &k_mt_subtype, &k_fmt_aac);
        IMFMediaType_SetUINT32(aout, &k_mt_aud_ch, 2);
        IMFMediaType_SetUINT32(aout, &k_mt_aud_rate, REC_AUD_RATE);
        IMFMediaType_SetUINT32(aout, &k_mt_aud_bits, 16);
        IMFMediaType_SetUINT32(aout, &k_mt_aud_avg, 24000); /* 192 kbps */
        IMFMediaType_SetUINT32(aout, &k_mt_aac_pt, 0);
        hr = IMFSinkWriter_AddStream(r->writer, aout, &r->astream);
        if (FAILED(hr))
            goto done;

        hr = r->create_media_type(&ain);
        if (FAILED(hr))
            goto done;
        IMFMediaType_SetGUID(ain, &k_mt_major, &k_mt_audio);
        IMFMediaType_SetGUID(ain, &k_mt_subtype, &k_fmt_pcm);
        IMFMediaType_SetUINT32(ain, &k_mt_aud_ch, 2);
        IMFMediaType_SetUINT32(ain, &k_mt_aud_rate, REC_AUD_RATE);
        IMFMediaType_SetUINT32(ain, &k_mt_aud_bits, 16);
        IMFMediaType_SetUINT32(ain, &k_mt_aud_align, 4);
        IMFMediaType_SetUINT32(ain, &k_mt_aud_avg, REC_AUD_RATE * 4);
        hr = IMFSinkWriter_SetInputMediaType(r->writer, r->astream, ain, NULL);
        if (FAILED(hr))
            goto done;
    }

    hr = IMFSinkWriter_BeginWriting(r->writer);
    if (SUCCEEDED(hr))
        r->audio_on = with_audio;
done:
    if (ain) IMFMediaType_Release(ain);
    if (aout) IMFMediaType_Release(aout);
    if (vin) IMFMediaType_Release(vin);
    if (vout) IMFMediaType_Release(vout);
    if (FAILED(hr) && r->writer) {
        IMFSinkWriter_Release(r->writer);
        r->writer = NULL;
    }
    return hr;
}

static HRESULT rec_write_video(Rec *r, LONGLONG ts)
{
    const DWORD len = (DWORD)((size_t)r->out_w * (size_t)r->out_h * 3 / 2);
    /* Allocate a sample per frame: async encoders retain submitted buffers until encoded. */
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
        hr = IMFSample_SetSampleDuration(sample, 10000000LL / r->fps);
    if (SUCCEEDED(hr))
        hr = IMFSinkWriter_WriteSample(r->writer, r->vstream, sample);
    if (buffer) IMFMediaBuffer_Release(buffer);
    if (sample) IMFSample_Release(sample);
    return hr;
}

static void rec_audio_pump(Rec *r, double elapsed_ms, bool paused, bool muted)
{
    if (!r->audio_on)
        return;
    rec_aud_src_drain(&r->aud_sys, paused || muted);
    rec_aud_src_drain(&r->aud_mic, paused || muted);
    if (paused)
        return;
    while ((double)(r->aud_written + REC_AUD_CHUNK) * 1000.0 / (double)REC_AUD_RATE <= elapsed_ms) {
        int16_t mix[REC_AUD_CHUNK * 2];
        if (muted) {
            memset(mix, 0, sizeof mix);
        } else {
            for (int i = 0; i < REC_AUD_CHUNK; i++) {
                int16_t sl = 0, sr = 0, ml = 0, mr = 0;
                rec_aud_pop(&r->aud_sys, &sl, &sr);
                rec_aud_pop(&r->aud_mic, &ml, &mr);
                mix[i * 2] = (int16_t)CLAMPI((int)sl + (int)ml, -32768, 32767);
                mix[i * 2 + 1] = (int16_t)CLAMPI((int)sr + (int)mr, -32768, 32767);
            }
        }
        IMFSample *sample = NULL;
        IMFMediaBuffer *buffer = NULL;
        HRESULT hr = r->create_sample(&sample);
        if (SUCCEEDED(hr))
            hr = r->create_memory_buffer(sizeof mix, &buffer);
        if (SUCCEEDED(hr)) {
            BYTE *p = NULL;
            if (SUCCEEDED(IMFMediaBuffer_Lock(buffer, &p, NULL, NULL))) {
                memcpy(p, mix, sizeof mix);
                IMFMediaBuffer_Unlock(buffer);
                if (SUCCEEDED(IMFMediaBuffer_SetCurrentLength(buffer, sizeof mix)) &&
                    SUCCEEDED(IMFSample_AddBuffer(sample, buffer))) {
                    LONGLONG ts = r->aud_written * 10000000LL / REC_AUD_RATE;
                    IMFSample_SetSampleTime(sample, ts);
                    IMFSample_SetSampleDuration(sample, (LONGLONG)REC_AUD_CHUNK * 10000000LL / REC_AUD_RATE);
                    IMFSinkWriter_WriteSample(r->writer, r->astream, sample);
                }
            }
        }
        if (buffer) IMFMediaBuffer_Release(buffer);
        if (sample) IMFSample_Release(sample);
        r->aud_written += REC_AUD_CHUNK;
    }
}

/* ---- lifecycle & session loop --------------------------------------------------- */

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
    if (r->genc) {
        if (r->gif_written) {
            HRESULT hr = IWICBitmapEncoder_Commit(r->genc);
            if (FAILED(hr)) {
                rec_log(L"gif_commit", hr);
                if (SUCCEEDED(result))
                    result = hr;
            }
        }
        IWICBitmapEncoder_Release(r->genc);
        r->genc = NULL;
    }
    if (r->gstream) { IWICStream_Release(r->gstream); r->gstream = NULL; }
    if (r->wic) { IWICImagingFactory_Release(r->wic); r->wic = NULL; }
    rec_aud_src_close(&r->aud_sys);
    rec_aud_src_close(&r->aud_mic);
    rec_release_display(r);
    img_destroy(&r->gdi);
    r->gdi_mode = false;
    mem_free(r->clean_bgra);
    mem_free(r->work_bgra);
    mem_free(r->gif_pending);
    mem_free(r->gif_tile);
    mem_free(r->nv12);
    r->clean_bgra = r->work_bgra = r->gif_pending = r->gif_tile = NULL;
    r->gif_tile_cap = 0;
    r->nv12 = NULL;
    rec_cursor_free(&r->cur);
    if (r->mf_started && r->mf_shutdown) r->mf_shutdown();
    if (r->com_owned && r->co_uninit) r->co_uninit();
    if (r->mfreadwrite) FreeLibrary(r->mfreadwrite);
    if (r->mfplat) FreeLibrary(r->mfplat);
    if (r->d3d11) FreeLibrary(r->d3d11);
    if (r->dxgi) FreeLibrary(r->dxgi);
    if (r->ole32) FreeLibrary(r->ole32);
    return result;
}

static HRESULT rec_open(Rec *r, const RecParams *p)
{
    memset(r, 0, sizeof *r);
    r->format = p->format;
    r->fps = r->format == REC_FORMAT_GIF ? CLAMPI(p->options.fps, 5, 50) : CLAMPI(p->options.fps, 5, 60);
    r->ole32 = LoadLibraryExW(L"ole32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    r->dxgi = LoadLibraryExW(L"dxgi.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    r->d3d11 = LoadLibraryExW(L"d3d11.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!r->ole32)
        return HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
    PFN_CoInitializeEx co_init = (PFN_CoInitializeEx)(void *)GetProcAddress(r->ole32, "CoInitializeEx");
    r->co_uninit = (PFN_CoUninitialize)(void *)GetProcAddress(r->ole32, "CoUninitialize");
    r->co_create = (PFN_CoCreateInstance)(void *)GetProcAddress(r->ole32, "CoCreateInstance");
    r->co_free = (PFN_CoTaskMemFree)(void *)GetProcAddress(r->ole32, "CoTaskMemFree");
    if (r->dxgi)
        r->create_factory = (PFN_CreateDXGIFactory1)(void *)GetProcAddress(r->dxgi, "CreateDXGIFactory1");
    if (r->d3d11)
        r->create_device = (PFN_D3D11CreateDevice)(void *)GetProcAddress(r->d3d11, "D3D11CreateDevice");
    if (!co_init || !r->co_uninit || !r->co_create)
        return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);

    HRESULT hr = co_init(NULL, COINIT_MULTITHREADED);
    r->com_owned = hr == S_OK || hr == S_FALSE;
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE)
        return hr;

    if (r->format != REC_FORMAT_GIF) {
        r->mfplat = LoadLibraryExW(L"mfplat.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        r->mfreadwrite = LoadLibraryExW(L"mfreadwrite.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!r->mfplat || !r->mfreadwrite)
            return HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
        PFN_MFStartup mf_start = (PFN_MFStartup)(void *)GetProcAddress(r->mfplat, "MFStartup");
        r->mf_shutdown = (PFN_MFShutdown)(void *)GetProcAddress(r->mfplat, "MFShutdown");
        r->create_attributes =
            (PFN_MFCreateAttributes)(void *)GetProcAddress(r->mfplat, "MFCreateAttributes");
        r->create_media_type = (PFN_MFCreateMediaType)(void *)GetProcAddress(r->mfplat, "MFCreateMediaType");
        r->create_memory_buffer = (PFN_MFCreateMemoryBuffer)(void *)GetProcAddress(r->mfplat, "MFCreateMemoryBuffer");
        r->create_sample = (PFN_MFCreateSample)(void *)GetProcAddress(r->mfplat, "MFCreateSample");
        r->create_writer =
            (PFN_MFCreateSinkWriterFromURL)(void *)GetProcAddress(r->mfreadwrite, "MFCreateSinkWriterFromURL");
        if (!mf_start || !r->mf_shutdown || !r->create_media_type || !r->create_memory_buffer ||
            !r->create_sample || !r->create_writer)
            return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
        hr = mf_start(REC_MF_VERSION, 0);
        if (FAILED(hr))
            return hr;
        r->mf_started = true;
    }

    POINT mid = {p->region.left + (p->region.right - p->region.left) / 2,
                 p->region.top + (p->region.bottom - p->region.top) / 2};
    r->scale = dpi_scale_at(mid);
    if (r->scale < 1.f)
        r->scale = 1.f;
    r->mon = MonitorFromRect(&p->region, MONITOR_DEFAULTTONEAREST);
    r->region = p->region;
    hr = rec_open_capture(r);
    if (FAILED(hr))
        return hr;

    if (r->format == REC_FORMAT_GIF && (r->out_w > 65535 || r->out_h > 65535))
        return E_INVALIDARG;

    size_t npx = (size_t)r->out_w * (size_t)r->out_h;
    r->clean_bgra = mem_alloc(npx * 4);
    r->work_bgra = mem_alloc(npx * 4);
    if (!r->clean_bgra || !r->work_bgra)
        return E_OUTOFMEMORY;

    if (r->format == REC_FORMAT_GIF) {
        r->gif_pending = mem_alloc(npx * 4);
        if (!r->gif_pending)
            return E_OUTOFMEMORY;
        return rec_gif_open(r, p->path);
    }

    r->nv12 = mem_alloc(npx * 3 / 2);
    if (!r->nv12)
        return E_OUTOFMEMORY;
    bool want_aud = r->format == REC_FORMAT_MP4 && rec_aud_open(r, p->audio);
    RecOptions opts = p->options;
    opts.fps = r->fps;
    hr = rec_open_writer_try(r, p->path, opts, want_aud);
    if (FAILED(hr) && want_aud) {
        rec_aud_src_close(&r->aud_sys);
        rec_aud_src_close(&r->aud_mic);
        DeleteFileW(p->path);
        hr = rec_open_writer_try(r, p->path, opts, false);
    }
    return hr;
}

/* Wait until the next frame or a control event using a high-resolution timer. */
static void rec_wait(HANDLE stop, HANDLE changed, HANDLE timer, double ms)
{
    HANDLE handles[3];
    int n = 0;
    if (stop) handles[n++] = stop;
    if (changed) handles[n++] = changed;
    if (ms < 0) {
        if (n)
            WaitForMultipleObjects((DWORD)n, handles, FALSE, INFINITE);
        else
            Sleep(10);
        return;
    }
    if (timer) {
        LARGE_INTEGER due = {.QuadPart = -(LONGLONG)(ms * 10000.0) - 1};
        if (SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE)) {
            handles[n++] = timer;
            WaitForMultipleObjects((DWORD)n, handles, FALSE, INFINITE);
            return;
        }
    }
    if (n)
        WaitForMultipleObjects((DWORD)n, handles, FALSE, (DWORD)ms + 1);
    else
        Sleep((DWORD)ms + 1);
}

HRESULT rec_session_run(const RecParams *p, HANDLE stop, HANDLE pause, HANDLE changed, int max_ms,
                        HWND notify_wnd, UINT msg_started, bool *out_audio_active,
                        unsigned *out_written, HRESULT *out_close_hr)
{
    if (out_written) *out_written = 0;
    if (out_close_hr) *out_close_hr = S_OK;

    Rec r;
    HRESULT hr = rec_open(&r, p);
    if (FAILED(hr)) {
        rec_log(L"open", hr);
        (void)rec_close(&r);
        DeleteFileW(p->path);
        return hr;
    }
    if (!EqualRect(&r.region, &p->region)) {
        (void)rec_close(&r);
        DeleteFileW(p->path);
        return E_ABORT;
    }
    if (out_audio_active)
        *out_audio_active = r.audio_on;
    if (notify_wnd && msg_started)
        PostMessageW(notify_wnd, msg_started, r.audio_on ? 1 : 0, 0);

    HANDLE timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                          TIMER_MODIFY_STATE | SYNCHRONIZE);
    double start = now_ms(), paused_at = 0, paused_total = 0, retry_at = 0;
    int last = -1;
    unsigned written = 0;
    bool have = false, paused = false;
    r.btn_l = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    r.btn_r = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;

    for (;;) {
        bool stopping = stop && WaitForSingleObject(stop, 0) == WAIT_OBJECT_0;
        if (stopping)
            break;
        bool want_paused = pause && WaitForSingleObject(pause, 0) == WAIT_OBJECT_0;
        double now = now_ms();
        if (want_paused != paused) {
            if (want_paused)
                paused_at = now;
            else
                paused_total += now - paused_at;
            paused = want_paused;
        }
        bool muted = p->mute && InterlockedCompareExchange((volatile LONG *)p->mute, 0, 0) != 0;
        if (paused) {
            rec_audio_pump(&r, now - start - paused_total, true, muted);
            rec_wait(stop, changed, timer, r.audio_on ? 20.0 : -1.0);
            continue;
        }
        double elapsed = now - start - paused_total;
        if (max_ms > 0 && elapsed >= max_ms)
            break;
        if (have)
            rec_audio_pump(&r, elapsed, false, muted);

        int frame = (int)(elapsed * r.fps / 1000.0);
        if (frame <= last) {
            double delay = (last + 1.0) * 1000.0 / r.fps - elapsed;
            if (r.audio_on && delay > 15.0)
                delay = 15.0;
            rec_wait(stop, changed, timer, MAXI(0.0, delay));
            continue;
        }
        bool got = false;
        hr = (r.gdi_mode || r.dupl) ? rec_grab(&r, have ? 0 : 100, &got) : DXGI_ERROR_ACCESS_LOST;
        if (hr == DXGI_ERROR_ACCESS_LOST) {
            if (now_ms() >= retry_at) {
                retry_at = now_ms() + 250;
                if (rec_reopen(&r) == E_ABORT) {
                    hr = E_ABORT;
                    break;
                }
            }
            if (!have) {
                rec_wait(stop, changed, timer, 10.0);
                continue;
            }
            hr = S_OK;
        }
        if (FAILED(hr))
            break;
        if (got)
            have = true;
        if (!have) {
            rec_wait(stop, changed, timer, 10.0);
            continue;
        }
        if (stop && WaitForSingleObject(stop, 0) == WAIT_OBJECT_0)
            break;

        /* Composite cursor & click ripples onto work_bgra while keeping clean_bgra untouched. */
        memcpy(r.work_bgra, r.clean_bgra, (size_t)r.out_w * (size_t)r.out_h * 4);
        bool show_cur = !p->cursor || InterlockedCompareExchange((volatile LONG *)p->cursor, 0, 0) != 0;
        rec_ripple_poll_and_draw(&r, p->click_fx && show_cur, now);
        if (show_cur)
            rec_cursor_composite(&r);

        if (r.format == REC_FORMAT_GIF) {
            hr = rec_gif_step(&r, elapsed);
        } else {
            bgra_to_nv12(&r, r.work_bgra);
            hr = rec_write_video(&r, (LONGLONG)frame * 10000000LL / r.fps);
            if (SUCCEEDED(hr))
                written++;
        }
        if (FAILED(hr))
            break;
        last = frame;
    }

    if (timer)
        CloseHandle(timer);
    if (r.format == REC_FORMAT_GIF) {
        if (SUCCEEDED(hr) || hr == E_ABORT) {
            double end_elapsed = (paused ? paused_at : now_ms()) - start - paused_total;
            if (max_ms > 0 && end_elapsed > (double)max_ms)
                end_elapsed = (double)max_ms;
            HRESULT fhr = rec_gif_finish(&r, end_elapsed);
            if (FAILED(fhr) && SUCCEEDED(hr))
                hr = fhr;
        }
        written = r.gif_written;
    }
    if (SUCCEEDED(hr) && !written)
        hr = E_FAIL;
    if (FAILED(hr))
        rec_log(L"run", hr);

    HRESULT close_hr = rec_close(&r);
    if (out_written) *out_written = written;
    if (out_close_hr) *out_close_hr = close_hr;
    return hr;
}
