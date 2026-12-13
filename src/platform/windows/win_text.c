/*
 * win_text.c
 *
 * Native GDI font measurement and grayscale glyph alpha extraction on Windows.
 */

#include "win_platform.h"
#include <imm.h>
#include <stdlib.h>
#include <string.h>

const wchar_t *win_label(win_label_t dst, const char *english) {
    const char *text = snip_core_translate(english);
    if (!MultiByteToWideChar(CP_UTF8, 0, text, -1, dst, 160)) dst[0] = 0;
    return dst;
}

const wchar_t *win_ui_face(void) {
    switch (snip_core_language()) {
        case 2: return L"Microsoft YaHei UI";
        case 3: return L"Microsoft JhengHei UI";
        case 4: return L"Yu Gothic UI";
        case 5: return L"Malgun Gothic";
        default: return L"Segoe UI";
    }
}

/* Small CJK faces can contain monochrome bitmap strikes. Measure and
 * sample the same outline, keeping GDI hinting out of individual pixels. */
static int samples(const snip_font_t *font) {
    return font->pixel_size <= 28 ? 3 : 1;
}

static HFONT create_win_font(const snip_font_t *font) {
    const wchar_t *face = font->monospace ? L"Consolas" : win_ui_face();
    return CreateFontW(
        -(int)(font->pixel_size * samples(font) + 0.5f),
        0,
        0,
        0,
        font->bold && samples(font) == 1 ? FW_BOLD : FW_NORMAL,
        font->italic,
        FALSE,
        FALSE,
        DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE,
        face);
}

/* All text rendering runs on the UI thread. Keep the magnifier's small set of
 * fonts and one reusable grayscale scratch surface until the capture closes. */
static struct {
    HDC dc;
    uint32_t language;
    HFONT fonts[4];
    snip_font_t keys[4];
    size_t next;
    HBITMAP dib;
    uint32_t *pixels;
    int32_t width, height;
} cache;

void win_text_reset(void) {
    if (cache.dc) DeleteDC(cache.dc);
    if (cache.dib) DeleteObject(cache.dib);
    for (size_t i = 0; i < ARRAYSIZE(cache.fonts); i++) {
        if (cache.fonts[i]) DeleteObject(cache.fonts[i]);
    }
    memset(&cache, 0, sizeof(cache));
}

/* Select a cached face for both measurement and rasterization. */
static HDC text_dc(const snip_font_t *font) {
    uint32_t language = snip_core_language();
    if (cache.dc && cache.language != language) win_text_reset();
    if (!cache.dc) {
        cache.language = language;
        cache.dc = CreateCompatibleDC(NULL);
        if (!cache.dc) return NULL;
        SetBkMode(cache.dc, TRANSPARENT);
        SetTextColor(cache.dc, RGB(255, 255, 255));
    }
    for (size_t i = 0; i < ARRAYSIZE(cache.fonts); i++) {
        const snip_font_t *key = &cache.keys[i];
        if (cache.fonts[i] && key->pixel_size == font->pixel_size && key->bold == font->bold &&
            key->monospace == font->monospace && key->italic == font->italic) {
            SelectObject(cache.dc, cache.fonts[i]);
            return cache.dc;
        }
    }
    HFONT hfont = create_win_font(font);
    if (!hfont) return NULL;
    size_t index = cache.next++ % ARRAYSIZE(cache.fonts);
    SelectObject(cache.dc, hfont);
    if (cache.fonts[index]) DeleteObject(cache.fonts[index]);
    cache.keys[index] = *font;
    cache.fonts[index] = hfont;
    return cache.dc;
}

/* Keep short labels on the stack without imposing a 255-character annotation limit. */
static wchar_t *wide_text(const char *utf8, size_t len, wchar_t local[256], int *units) {
    if (!utf8 || !len || len > INT_MAX) return NULL;
    wchar_t *buf = len <= 256 ? local : (wchar_t *)malloc(len * sizeof(wchar_t));
    if (!buf) return NULL;
    *units = MultiByteToWideChar(CP_UTF8, 0, utf8, (int)len, buf, (int)len);
    if (*units) return buf;
    if (buf != local) free(buf);
    return NULL;
}

/* Measure UTF-8 text pixel dimensions using GDI. */
snip_size_t win_text_measure(void *ctx, const snip_font_t *font, const char *text_utf8, size_t len) {
    (void)ctx;
    snip_size_t out = { 0, 0 };
    HDC dc = text_dc(font);
    if (!dc) return out;

    wchar_t local[256];
    int units;
    wchar_t *wide = wide_text(text_utf8, len, local, &units);
    if (!wide) return out;
    SIZE sz = { 0, 0 };
    if (GetTextExtentPoint32W(dc, wide, units, &sz)) {
        int k = samples(font);
        out.width = (sz.cx + k - 1) / k + 2 + (font->italic ? (int32_t)(font->pixel_size * 0.2f + 0.5f) : 0);
        out.height = (sz.cy + k - 1) / k + 2;
    }
    if (wide != local) free(wide);
    return out;
}

/* Rasterize white antialiased GDI text on black into an 8-bit alpha mask. */
void win_text_rasterize(void *ctx,
                        const snip_font_t *font,
                        const char *text_utf8,
                        size_t len,
                        uint8_t *alpha_buf,
                        int32_t width,
                        int32_t height,
                        int32_t stride_bytes) {
    (void)ctx;
    if (!alpha_buf || width <= 0 || height <= 0 || stride_bytes < width) return;
    HDC dc = text_dc(font);
    if (!dc) return;
    int k = samples(font);
    if (width > INT_MAX / k || height > INT_MAX / k) return;
    int w = width * k, h = height * k;
    if (cache.width < w || cache.height < h) {
        BITMAPINFO bmi = { 0 };
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = max(w, cache.width);
        bmi.bmiHeader.biHeight = -max(h, cache.height);
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        void *bits = NULL;
        HBITMAP dib = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
        if (!dib) return;
        SelectObject(dc, dib);
        if (cache.dib) DeleteObject(cache.dib);
        cache.dib = dib;
        cache.width = bmi.bmiHeader.biWidth;
        cache.height = -bmi.bmiHeader.biHeight;
        cache.pixels = bits;
    }

    wchar_t local[256];
    int units;
    wchar_t *wide = wide_text(text_utf8, len, local, &units);
    if (!wide) return;
    RECT clip = { 0, 0, w, h };
    SetBkColor(dc, RGB(0, 0, 0));
    ExtTextOutW(dc, k, k, ETO_OPAQUE | ETO_CLIPPED, &clip, wide, (UINT)units, NULL);
    GdiFlush();
    if (wide != local) free(wide);

    for (int32_t y = 0; y < height; y++) {
        uint8_t *dst = alpha_buf + (size_t)y * (size_t)stride_bytes;
        const uint32_t *src = cache.pixels + (size_t)y * k * cache.width;
        if (k == 1) {
            for (int32_t x = 0; x < width; x++) dst[x] = (uint8_t)src[x];
            continue;
        }
        for (int32_t x = 0; x < width; ++x, src += 3) {
            unsigned coverage = 0;
            for (int row = 0; row < 3; ++row) {
                const uint32_t *p = src + (size_t)row * cache.width;
                for (int col = 0; col < 3; ++col) {
                    unsigned a = (uint8_t)p[col];
                    if (font->bold && (x || col)) a = max(a, (uint8_t)p[col - 1]);
                    coverage += a;
                }
            }
            dst[x] = (uint8_t)((coverage + 4) / 9);
        }
    }
}

/* Keep Win32 IME composition and candidate windows next to the text annotation. */
void win_ime_set_caret(void *ctx, int32_t display_index, snip_rect_t caret_rect) {
    win_context_t *win = (win_context_t *)ctx;
    if (!win || display_index < 0 || display_index >= win->display_count) return;
    HWND hwnd = win->slots[display_index].overlay_hwnd;
    HIMC imc = ImmGetContext(hwnd);
    if (!imc) return;
    COMPOSITIONFORM composition = { .dwStyle = CFS_POINT, .ptCurrentPos = { caret_rect.left, caret_rect.top } };
    CANDIDATEFORM candidate = { .dwStyle = CFS_EXCLUDE,
                                .ptCurrentPos = { caret_rect.left, caret_rect.bottom },
                                .rcArea = { caret_rect.left, caret_rect.top, caret_rect.right, caret_rect.bottom } };
    ImmSetCompositionWindow(imc, &composition);
    ImmSetCandidateWindow(imc, &candidate);
    ImmReleaseContext(hwnd, imc);
}
