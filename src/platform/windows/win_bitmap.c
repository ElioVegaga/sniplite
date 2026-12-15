/* Shared top-down, tightly packed BGRA surface. */
#include "win_platform.h"

HBITMAP win_bitmap(int width, int height, uint32_t **pixels) {
    *pixels = NULL;
    if (width <= 0 || height <= 0 || (unsigned)width > UINT32_MAX / 4 / (unsigned)height) return NULL;
    BITMAPINFO info = {0};
    info.bmiHeader = (BITMAPINFOHEADER){sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
    void *bits = NULL;
    HBITMAP bitmap = CreateDIBSection(NULL, &info, DIB_RGB_COLORS, &bits, NULL, 0);
    if (bitmap) *pixels = bits;
    return bitmap;
}

/* Keep four adjacent pixels together so size-optimized builds still
 * vectorize the alpha fill. The row may end on a caller-owned boundary. */
void win_copy_opaque(uint32_t *dst, const uint32_t *src, size_t count) {
    size_t i = 0;
    for (; count - i >= 4; i += 4) {
        uint32_t a = src[i], b = src[i + 1], c = src[i + 2], d = src[i + 3];
        dst[i] = a | 0xff000000u;
        dst[i + 1] = b | 0xff000000u;
        dst[i + 2] = c | 0xff000000u;
        dst[i + 3] = d | 0xff000000u;
    }
    for (; i < count; ++i) dst[i] = src[i] | 0xff000000u;
}
