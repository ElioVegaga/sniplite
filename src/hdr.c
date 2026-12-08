/* HDR desktop pixels are linear scRGB. Read the display's SDR reference white
 * at capture time and convert to the same sRGB BGRA the editor and file writers
 * use for an ordinary screenshot. No change to the SDR capture path. */
#include "hdr.h"

/* The 24H2 structure is absent in older MinGW headers. */
#define GET_ADVANCED_COLOR_INFO_2 15
typedef struct {
    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    UINT32 flags, encoding, bits;
    UINT32 mode; /* 0 SDR, 1 WCG (automatic color management), 2 HDR */
} ColorInfo2;
_Static_assert(sizeof(ColorInfo2) == 36, "DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO_2");

static DISPLAYCONFIG_PATH_INFO *active_paths(UINT32 *count)
{
    /* The topology can change before QueryDisplayConfig fills the arrays. */
    for (int attempt = 0; attempt < 3; attempt++) {
        UINT32 np, nm;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm) != ERROR_SUCCESS || !np)
            break;
        DISPLAYCONFIG_PATH_INFO *paths = mem_alloc(np * sizeof *paths + nm * sizeof(DISPLAYCONFIG_MODE_INFO));
        if (!paths)
            break;
        DISPLAYCONFIG_MODE_INFO *modes = (DISPLAYCONFIG_MODE_INFO *)(paths + np);
        LONG result = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths, &nm, modes, NULL);
        if (result == ERROR_SUCCESS) {
            *count = np;
            return paths;
        }
        mem_free(paths);
        if (result != ERROR_INSUFFICIENT_BUFFER)
            break;
    }
    return NULL;
}

static int display_color(const WCHAR *name, UINT *white, bool confirmed_hdr)
{
    if (white)
        *white = 0;
    UINT32 count;
    DISPLAYCONFIG_PATH_INFO *paths = active_paths(&count);
    if (!paths)
        return SHOT_COLOR_SDR;
    int mode = SHOT_COLOR_SDR;
    UINT level = 0;
    bool inconsistent = false;
    for (UINT32 i = 0; i < count; i++) {
        const DISPLAYCONFIG_PATH_INFO *p = &paths[i];
        const DISPLAYCONFIG_PATH_TARGET_INFO *target = &p->targetInfo;
        DISPLAYCONFIG_SOURCE_DEVICE_NAME src = {
            {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof src, p->sourceInfo.adapterId, p->sourceInfo.id}};
        if (DisplayConfigGetDeviceInfo(&src.header) != ERROR_SUCCESS || lstrcmpiW(src.viewGdiDeviceName, name))
            continue;
        if (white) {
            DISPLAYCONFIG_SDR_WHITE_LEVEL w = {
                {DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL, sizeof w, target->adapterId, target->id}, 0};
            if (DisplayConfigGetDeviceInfo(&w.header) == ERROR_SUCCESS && w.SDRWhiteLevel) {
                inconsistent |= level && level != w.SDRWhiteLevel; /* cloned source, different targets */
                level = w.SDRWhiteLevel;
            } else {
                inconsistent = true; /* another cloned target cannot speak for this one */
            }
            continue;
        }
        ColorInfo2 c2 = {{GET_ADVANCED_COLOR_INFO_2, sizeof c2, target->adapterId, target->id}};
        DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO c = {
            {DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO, sizeof c, target->adapterId, target->id}};
        if (DisplayConfigGetDeviceInfo(&c2.header) == ERROR_SUCCESS) {
            if (c2.mode == 2)
                mode = SHOT_COLOR_HDR;
            else if (c2.mode == 1 && mode == SHOT_COLOR_SDR)
                mode = SHOT_COLOR_GDI;
        } else if (mode == SHOT_COLOR_SDR) {
            LONG legacy = DisplayConfigGetDeviceInfo(&c.header);
            if (confirmed_hdr && (legacy != ERROR_SUCCESS || c.advancedColorEnabled))
                mode = SHOT_COLOR_HDR; /* Output6 reported PQ and this OS lacks INFO_2. */
            else if (legacy == ERROR_SUCCESS && c.advancedColorEnabled)
                mode = SHOT_COLOR_GDI;
        }
    }
    mem_free(paths);
    if (white)
        *white = inconsistent ? 0 : level;
    return mode;
}

int shot_output_mode(IDXGIOutput *out, const WCHAR *device)
{
    static const GUID iid = {0x068346e8, 0xaaec, 0x4b84, {0xad, 0xd7, 0x13, 0x7f, 0x51, 0x3f, 0x77, 0xa1}};
    IDXGIOutput6 *out6 = NULL;
    if (SUCCEEDED(IDXGIOutput_QueryInterface(out, &iid, (void **)&out6))) {
        DXGI_OUTPUT_DESC1 desc;
        HRESULT hr = IDXGIOutput6_GetDesc1(out6, &desc);
        IDXGIOutput6_Release(out6);
        if (SUCCEEDED(hr) && desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020)
            return SHOT_COLOR_HDR;
    }
    return display_color(device, NULL, false);
}

UINT shot_sdr_white(const WCHAR *name)
{
    UINT white;
    display_color(name, &white, false);
    return white;
}

UINT shot_active_hdr_white(const WCHAR *name, bool confirmed_hdr)
{
    return display_color(name, NULL, confirmed_hdr) == SHOT_COLOR_HDR ? shot_sdr_white(name) : 0;
}

static bool hdr_dup_float(IDXGIOutputDuplication **dup)
{
    if (!*dup)
        return false;
    DXGI_OUTDUPL_DESC desc;
    IDXGIOutputDuplication_GetDesc(*dup, &desc);
    if (desc.ModeDesc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT)
        return true;
    IDXGIOutputDuplication_Release(*dup);
    *dup = NULL;
    return false;
}

UINT shot_hdr_duplicate(IDXGIOutput1 *out, ID3D11Device *device, const WCHAR *name, IDXGIOutputDuplication **dup)
{
    static const GUID iid = {0x80a07424, 0xab52, 0x42eb, {0x83, 0x3c, 0x0c, 0x42, 0xfd, 0x28, 0x2d, 0x98}};
    static const DXGI_FORMAT formats[] = {DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_B8G8R8A8_UNORM};
    UINT white = shot_sdr_white(name);
    *dup = NULL;
    if (!white)
        return 0;
    IDXGIOutput5 *out5 = NULL;
    if (SUCCEEDED(IDXGIOutput1_QueryInterface(out, &iid, (void **)&out5))) {
        HRESULT hr = IDXGIOutput5_DuplicateOutput1(out5, (IUnknown *)device, 0, COUNTOF(formats), formats, dup);
        IDXGIOutput5_Release(out5);
        if (SUCCEEDED(hr) && hdr_dup_float(dup))
            return white;
    }
    /* Some HDR drivers expose scRGB only through the original interface. */
    if (SUCCEEDED(IDXGIOutput1_DuplicateOutput(out, (IUnknown *)device, dup)) && hdr_dup_float(dup))
        return white;
    return 0;
}

/* The boundary between two adjacent 8-bit sRGB codes, on the linear scale.
 * The fifth root implements the 2.4 exponent without bringing in a C runtime. */
static float srgb_boundary(unsigned code)
{
    float encoded = (code + 0.5f) / 255.0f;
    if (encoded <= 0.04045f)
        return encoded / 12.92f;
    float base = (encoded + 0.055f) / 1.055f, square = base * base;
    float lo = 0.f, hi = 1.f;
    for (int i = 0; i < 20; i++) {
        float mid = (lo + hi) * 0.5f, mid2 = mid * mid;
        if (mid2 * mid2 * mid < square)
            lo = mid;
        else
            hi = mid;
    }
    return square * ((lo + hi) * 0.5f);
}

static float positive_half(unsigned bits)
{
    if (bits < 0x400)
        return bits * 0x1p-24f;
    union {
        uint32_t bits;
        float value;
    } single = {(bits << 13) + 0x38000000u};
    return single.value;
}

struct HdrTransfer {
    UINT white;
    uint8_t codes[1u << 16];
};

bool shot_scrgb_to_bgra(HdrTransfer **table, uint32_t *dst, int stride, const void *src,
                        UINT pitch, int w, int h, UINT white)
{
    if (!dst || !src || w <= 0 || h <= 0 || stride < w || (pitch & 1u) || pitch / 8 < (UINT)w || !white)
        return false;
    if (!*table)
        *table = mem_alloc(sizeof **table);
    if (!*table)
        return false;
    uint8_t *codes = (*table)->codes;
    if ((*table)->white != white) {
        /* Negatives and NaNs stay zero. Rebuild all positive codes including infinity. */
        unsigned sample = 0;
        for (unsigned code = 0; code < 255; code++) {
            float limit = srgb_boundary(code) * (white / 1000.f);
            while (sample < 0x7c00 && positive_half(sample) < limit)
                codes[sample++] = (uint8_t)code;
        }
        memset(codes + sample, 255, 0x7c01 - sample);
        (*table)->white = white;
    }
    const uint8_t *row = src;
    for (int y = 0; y < h; y++, row += pitch, dst += stride) {
        const uint16_t *rgba = (const uint16_t *)row;
        for (int x = 0; x < w; x++, rgba += 4)
            dst[x] = 0xff000000u | ((uint32_t)codes[rgba[0]] << 16) | ((uint32_t)codes[rgba[1]] << 8) |
                     codes[rgba[2]];
    }
    return true;
}

/* A driver can return a successful FP16 readback with every bit zero, even
 * alpha. Ordinary black with an opaque alpha is valid scRGB. */
bool shot_hdr_blank(const void *src, UINT pitch, int w, int h)
{
    const BYTE *row = src;
    for (int y = 0; y < h; y++, row += pitch) {
        const uint64_t *px = (const uint64_t *)row;
        for (int x = 0; x < w; x++)
            if (px[x])
                return false;
    }
    return true;
}

bool shot_gdi_read(Img *img, int x, int y, DWORD operation)
{
    HDC screen = GetDC(NULL);
    bool ok = screen && BitBlt(img->dc, 0, 0, img->w, img->h, screen, x, y, operation);
    if (screen)
        ReleaseDC(NULL, screen);
    if (ok)
        GdiFlush();
    return ok;
}

bool shot_grab_live(Img *img, int x, int y, DWORD operation)
{
    RECT area = {x, y, x + img->w, y + img->h};
    if (shot_has_hdr(&area)) {
        Shot shot;
        bool ok = shot_take_in(&shot, &area);
        OffsetRect(&area, -shot.vx, -shot.vy);
        if (ok && (!shot.gaps || shot_region_ready(&shot, area))) {
            shot_copy(&shot, area, img->px, img->w);
            shot_free(&shot);
            return true;
        }
        shot_free(&shot);
        return false; /* each requested HDR tile already exhausted its permitted fallbacks */
    }
    return shot_gdi_read(img, x, y, operation);
}

bool shot_hdr_map(Tile *tile, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, UINT white, POINT origin, bool check_blank)
{
    int w = tile->rc.right - tile->rc.left, h = tile->rc.bottom - tile->rc.top;
    D3D11_MAPPED_SUBRESOURCE mapped;
    if (FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)tex, 0, D3D11_MAP_READ, 0, &mapped)))
        return false;
    bool blank = check_blank && shot_hdr_blank(mapped.pData, mapped.RowPitch, w, h);
    bool ok = img_create(&tile->gdi, w, h);
    if (ok && !blank) {
        HdrTransfer *table = NULL;
        ok = shot_scrgb_to_bgra(&table, tile->gdi.px, w, mapped.pData, mapped.RowPitch, w, h, white);
        mem_free(table);
    }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)tex, 0);
    RECT area = {origin.x + tile->rc.left, origin.y + tile->rc.top, origin.x + tile->rc.right, origin.y + tile->rc.bottom};
    if (ok && blank)
        ok = shot_wgc_snapshot(&tile->gdi, &area) || shot_gdi_read(&tile->gdi, area.left, area.top, SRCCOPY);
    if (!ok) {
        img_destroy(&tile->gdi);
        return false;
    }
    tile->bits = (const uint8_t *)tile->gdi.px;
    tile->pitch = 4 * w;
    return true;
}
