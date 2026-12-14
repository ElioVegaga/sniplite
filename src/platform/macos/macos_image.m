/*
 * macos_image.m
 *
 * Synchronous ImageIO exports and retained CoreGraphics image storage.
 */

#import "macos_platform.h"
#import <ImageIO/ImageIO.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* owner is NULL for borrowed pixels. */
static void release_pixels(void *owner, const void *data, size_t size) {
    (void)data;
    (void)size;
    free(owner);
}

static CGImageRef packed_image(const uint32_t *px, int32_t w, int32_t h, uint32_t *owner) {
    size_t row_bytes = (size_t)w * 4;
    CGDataProviderRef provider = CGDataProviderCreateWithData(owner, px, row_bytes * h, release_pixels);
    if (!provider) {
        free(owner);
        return NULL;
    }
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGBitmapInfo info = kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst;
    CGImageRef img = CGImageCreate(w, h, 8, 32, row_bytes, cs, info, provider, NULL, false, kCGRenderingIntentDefault);
    CGColorSpaceRelease(cs);
    CGDataProviderRelease(provider);
    return img;
}

/* A transformed pin already owns a contiguous buffer. */
CGImageRef macos_take_bgra(uint32_t *pixels, int32_t w, int32_t h) {
    return packed_image(pixels, w, h, pixels);
}

/* Immediate drawing only. The caller keeps the storage until CGImageRelease. */
CGImageRef macos_borrow_bgra(const uint32_t *pixels, int32_t w, int32_t h) {
    return packed_image(pixels, w, h, NULL);
}

/* Layers and asynchronous work must retain their own pixels. */
CGImageRef macos_create_cgimage_from_bgra(const uint32_t *px, int32_t w, int32_t h, int32_t stride) {
    if (!px || w <= 0 || h <= 0 || stride < w) return NULL;
    size_t row_bytes = (size_t)w * 4;
    uint32_t *copy = malloc(row_bytes * h);
    if (!copy) return NULL;
    if (w == stride) {
        memcpy(copy, px, row_bytes * h);
    } else {
        for (int32_t y = 0; y < h; y++) {
            memcpy(copy + (size_t)y * w, px + (size_t)y * stride, row_bytes);
        }
    }
    return macos_take_bgra(copy, w, h);
}

/* Only borrow through ImageIO finalization. A padded crop may have no
 * trailing padding on its last row, so pack it before handing it to CG. */
static CGImageRef for_encoding(const uint32_t *px, int32_t w, int32_t h, int32_t stride) {
    if (stride != w) return macos_create_cgimage_from_bgra(px, w, h, stride);
    return px && w > 0 && h > 0 ? packed_image(px, w, h, NULL) : NULL;
}

static bool encode(CGImageRef img, CGImageDestinationRef dest) {
    if (!dest) return false;
    CGImageDestinationAddImage(dest, img, NULL);
    bool ok = CGImageDestinationFinalize(dest);
    CFRelease(dest);
    return ok;
}

bool macos_copy_cgimage(CGImageRef img, NSPasteboard *pb) {
    if (!img) return false;
    NSMutableData *png = [NSMutableData data];
    if (!encode(img, CGImageDestinationCreateWithData((__bridge CFMutableDataRef)png,
            (__bridge CFStringRef)UTTypePNG.identifier, 1, NULL))) return false;
    [pb clearContents];
    return [pb setData:png forType:NSPasteboardTypePNG];
}

bool macos_clipboard_write_image(void *ctx, const uint32_t *px, int32_t w, int32_t h, int32_t stride) {
    (void)ctx;
    CGImageRef img = for_encoding(px, w, h, stride);
    if (!img) return false;
    bool ok = macos_copy_cgimage(img, NSPasteboard.generalPasteboard);
    CGImageRelease(img);
    return ok;
}

static UTType *image_type(snip_image_format_t format) {
    return format == SNIP_FORMAT_JPEG ? UTTypeJPEG : format == SNIP_FORMAT_BMP ? UTTypeBMP : UTTypePNG;
}

/* Write directly to the exclusive temporary file. A failed short write
 * must reject the image even if ImageIO subsequently reports success. */
static size_t image_write(void *info, const void *bytes, size_t size) {
    int *fd = info;
    size_t sent = 0;
    while (sent < size) {
        ssize_t n = write(*fd, (const uint8_t *)bytes + sent, size - sent);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { *fd = -1; break; }
        sent += n;
    }
    return sent;
}

bool macos_encode_fd(int fd, const uint32_t *px, int w, int h, snip_image_format_t format,
                     const uint8_t *png, size_t length) {
    if (png && format == SNIP_FORMAT_PNG) return length && image_write(&fd, png, length) == length;
    CGImageRef img = for_encoding(px, w, h, w);
    if (!img) return false;
    const CGDataConsumerCallbacks callbacks = {image_write, NULL};
    CGDataConsumerRef sink = CGDataConsumerCreate(&fd, &callbacks);
    bool ok = sink && encode(img, CGImageDestinationCreateWithDataConsumer(sink,
        (__bridge CFStringRef)image_type(format).identifier, 1, NULL));
    if (sink) CGDataConsumerRelease(sink);
    CGImageRelease(img);
    return ok && fd >= 0;
}

bool macos_save_cgimage(CGImageRef img, NSURL *url, snip_image_format_t format) {
    if (!img || !url) return false;
    return encode(img, CGImageDestinationCreateWithURL((__bridge CFURLRef)url,
        (__bridge CFStringRef)image_type(format).identifier, 1, NULL));
}

bool macos_save_bgra(const uint32_t *px, int32_t w, int32_t h, int32_t stride, NSURL *url, snip_image_format_t format) {
    CGImageRef img = for_encoding(px, w, h, stride);
    if (!img) return false;
    bool ok = macos_save_cgimage(img, url, format);
    CGImageRelease(img);
    return ok;
}
