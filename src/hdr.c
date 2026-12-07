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

static int display_color(const WCHAR *name, UINT *white)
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
        } else if (mode == SHOT_COLOR_SDR && DisplayConfigGetDeviceInfo(&c.header) == ERROR_SUCCESS &&
                   c.advancedColorEnabled) {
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
    return display_color(device, NULL);
}

UINT shot_hdr_duplicate(IDXGIOutput1 *out, ID3D11Device *device, const WCHAR *name, IDXGIOutputDuplication **dup)
{
    static const GUID iid = {0x80a07424, 0xab52, 0x42eb, {0x83, 0x3c, 0x0c, 0x42, 0xfd, 0x28, 0x2d, 0x98}};
    static const DXGI_FORMAT formats[] = {DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_B8G8R8A8_UNORM};
    UINT white = 0;
    *dup = NULL;
    display_color(name, &white);
    IDXGIOutput5 *out5 = NULL;
    if (!white || FAILED(IDXGIOutput1_QueryInterface(out, &iid, (void **)&out5)))
        return 0;
    HRESULT hr = IDXGIOutput5_DuplicateOutput1(out5, (IUnknown *)device, 0, COUNTOF(formats), formats, dup);
    IDXGIOutput5_Release(out5);
    if (FAILED(hr) || !*dup)
        return 0;
    DXGI_OUTDUPL_DESC desc;
    IDXGIOutputDuplication_GetDesc(*dup, &desc);
    if (desc.ModeDesc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT)
        return white;
    IDXGIOutputDuplication_Release(*dup);
    *dup = NULL;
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

bool shot_scrgb_to_bgra(uint32_t *dst, int stride, const void *src, UINT pitch, int w, int h, UINT white)
{
    if (!dst || !src || w <= 0 || h <= 0 || stride < w || (pitch & 1u) || pitch / 8 < (UINT)w || !white)
        return false;
    /* The heap is zeroed: negatives and NaNs become black. Anything brighter
     * than the display's SDR white saturates in the SDR screenshot. */
    uint8_t *codes = mem_alloc(1u << 16);
    if (!codes)
        return false;
    unsigned sample = 0;
    for (unsigned code = 0; code < 255; code++) {
        float limit = srgb_boundary(code) * (white / 1000.f);
        while (sample < 0x7c00 && positive_half(sample) < limit)
            codes[sample++] = (uint8_t)code;
    }
    memset(codes + sample, 255, 0x7c01 - sample); /* includes positive infinity */
    const uint8_t *row = src;
    for (int y = 0; y < h; y++, row += pitch, dst += stride) {
        const uint16_t *rgba = (const uint16_t *)row;
        for (int x = 0; x < w; x++, rgba += 4)
            dst[x] = 0xff000000u | ((uint32_t)codes[rgba[0]] << 16) | ((uint32_t)codes[rgba[1]] << 8) |
                     codes[rgba[2]];
    }
    mem_free(codes);
    return true;
}

bool shot_hdr_map(Tile *tile, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, UINT white)
{
    int w = tile->rc.right - tile->rc.left, h = tile->rc.bottom - tile->rc.top;
    D3D11_MAPPED_SUBRESOURCE mapped;
    if (FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)tex, 0, D3D11_MAP_READ, 0, &mapped)))
        return false;
    bool ok = img_create(&tile->gdi, w, h) &&
              shot_scrgb_to_bgra(tile->gdi.px, w, mapped.pData, mapped.RowPitch, w, h, white);
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)tex, 0);
    if (!ok) {
        img_destroy(&tile->gdi);
        return false;
    }
    tile->bits = (const uint8_t *)tile->gdi.px;
    tile->pitch = 4 * w;
    return true;
}
