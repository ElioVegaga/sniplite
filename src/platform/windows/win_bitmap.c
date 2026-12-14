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
void win_opaque(uint32_t *p, size_t count) {
    size_t i = 0;
    for (; count - i >= 4; i += 4) {
        p[i] |= 0xff000000u;
        p[i + 1] |= 0xff000000u;
        p[i + 2] |= 0xff000000u;
        p[i + 3] |= 0xff000000u;
    }
    for (; i < count; ++i) p[i] |= 0xff000000u;
}
