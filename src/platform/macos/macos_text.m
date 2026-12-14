/*
 * macos_text.m
 *
 * Native CoreText measurement and 8-bit alpha glyph rasterization.
 */

#import "macos_platform.h"
#import <CoreText/CoreText.h>
#include <string.h>

/* Build a CoreText font matching the shared snip_font_t descriptor. */
static CTFontRef create_ct_font(const snip_font_t *font) {
    CTFontRef base = NULL;
    if (font->family && *font->family) {
        NSString *name = [NSString stringWithUTF8String:font->family];
        if (name) base = (__bridge_retained CTFontRef)[NSFontManager.sharedFontManager
            fontWithFamily:name traits:0 weight:5 size:font->pixel_size];
    }
    if (!base) {
        CTFontUIFontType type = font->bold ? kCTFontUIFontEmphasizedSystem : kCTFontUIFontSystem;
        base = font->monospace ?
            CTFontCreateWithName(CFSTR("Menlo"), (CGFloat)font->pixel_size, NULL) :
            CTFontCreateUIFontForLanguage(type, (CGFloat)font->pixel_size, NULL);
        if (!font->monospace && !font->italic) return base;
    }
    if (!font->bold && !font->italic) return base;
    CTFontSymbolicTraits traits = (font->italic ? kCTFontItalicTrait : 0) |
                                  (font->bold ? kCTFontBoldTrait : 0);
    CTFontRef styled = CTFontCreateCopyWithSymbolicTraits(base, 0, NULL, traits, traits);
    if (!styled) return base;
    CFRelease(base);
    return styled;
}

/* Include overhanging strokes (notably italic capitals and lowercase j)
 * without losing the advance of trailing spaces. */
static CGFloat text_origin(CTLineRef line, double *width) {
    CGRect ink = CTLineGetBoundsWithOptions(line, kCTLineBoundsUseGlyphPathBounds);
    if (CGRectIsEmpty(ink)) return 1;
    CGFloat shift = ceil(fmax(0, -CGRectGetMinX(ink)));
    if (width) *width = fmax(*width, CGRectGetMaxX(ink)) + shift;
    return 1 + shift;
}

/* Measure UTF-8 string bounding box using CoreText. */
snip_size_t macos_text_measure(void *ctx, const snip_font_t *font, const char *text_utf8, size_t len) {
    (void)ctx;
    snip_size_t out = { 0, 0 };
    if (font == NULL || text_utf8 == NULL || len == 0) {
        return out;
    }

    NSString *str = [[NSString alloc] initWithBytes:text_utf8 length:len encoding:NSUTF8StringEncoding];
    if (str == nil) {
        return out;
    }

    CTFontRef ct_font = create_ct_font(font);
    NSDictionary *attrs = @{ (__bridge NSString *)kCTFontAttributeName: (__bridge id)ct_font };
    NSAttributedString *attr_str = [[NSAttributedString alloc] initWithString:str attributes:attrs];
    CTLineRef line = CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)attr_str);

    CGFloat ascent = 0, descent = 0, leading = 0;
    double width = CTLineGetTypographicBounds(line, &ascent, &descent, &leading);
    text_origin(line, &width);
    out.width = (int32_t)ceil(width) + 2;
    out.height = (int32_t)ceil(ascent + descent + leading) + 2;

    CFRelease(line);
    CFRelease(ct_font);
    return out;
}

/* Rasterize UTF-8 text into an 8-bit grayscale alpha buffer for SIMD blitting. */
void macos_text_rasterize(void *ctx,
                          const snip_font_t *font,
                          const char *text_utf8,
                          size_t len,
                          uint8_t *alpha_buf,
                          int32_t width,
                          int32_t height,
                          int32_t stride_bytes) {
    (void)ctx;
    if (font == NULL || text_utf8 == NULL || len == 0 || alpha_buf == NULL || width <= 0 || height <= 0) {
        return;
    }

    NSString *str = [[NSString alloc] initWithBytes:text_utf8 length:len encoding:NSUTF8StringEncoding];
    if (str == nil) {
        return;
    }

    CGColorSpaceRef gray = CGColorSpaceCreateDeviceGray();
    CGContextRef cg = CGBitmapContextCreate(alpha_buf,
                                            (size_t)width,
                                            (size_t)height,
                                            8,
                                            (size_t)stride_bytes,
                                            gray,
                                            (CGBitmapInfo)kCGImageAlphaNone);
    CGColorSpaceRelease(gray);
    if (cg == NULL) {
        return;
    }

    CGContextSetAllowsAntialiasing(cg, true);
    CGContextSetShouldAntialias(cg, true);
    /* This is a coverage mask, not a display. Font smoothing would add
     * contrast to the strokes before the shared compositor blends them. */
    CGContextSetAllowsFontSmoothing(cg, false);
    CGContextSetShouldSmoothFonts(cg, false);

    CTFontRef ct_font = create_ct_font(font);
    CGColorRef white = CGColorCreateGenericGray(1.0, 1.0);
    NSDictionary *attrs = @{
        (__bridge NSString *)kCTFontAttributeName: (__bridge id)ct_font,
        (__bridge NSString *)kCTForegroundColorAttributeName: (__bridge id)white
    };
    NSAttributedString *attr_str = [[NSAttributedString alloc] initWithString:str attributes:attrs];
    CTLineRef line = CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)attr_str);

    CGFloat ascent = 0, descent = 0, leading = 0;
    CTLineGetTypographicBounds(line, &ascent, &descent, &leading);
    CGContextSetTextPosition(cg, text_origin(line, NULL), ceil(descent) + 1.0);
    CTLineDraw(line, cg);

    CFRelease(line);
    CGColorRelease(white);
    CFRelease(ct_font);
    CGContextRelease(cg);
}
