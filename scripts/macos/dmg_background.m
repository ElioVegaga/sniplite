/*
 * dmg_background.m
 *
 * Finder reads both resolutions from one TIFF. Keep all drawing outside
 * the app bundle and leave the native file names and icons to Finder.
 */

#import <Cocoa/Cocoa.h>

static NSBitmapImageRep *background(int scale) {
    const int w = 560, h = 300;
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef c = CGBitmapContextCreate(NULL, scale * w, scale * h, 8, 0, cs, (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
    CGContextScaleCTM(c, scale, scale);
    CGFloat stops[] = {0.93, 0.96, 1, 1, 0.99, 0.99, 1, 1};
    CGGradientRef wash = CGGradientCreateWithColorComponents(cs, stops, NULL, 2);
    CGContextDrawLinearGradient(c, wash, CGPointMake(0, 0), CGPointMake(0, h), 0);
    CGGradientRelease(wash);
    CGColorSpaceRelease(cs);

    CGContextTranslateCTM(c, w / 2, h - 130);
    CGContextSetLineWidth(c, 6);
    CGContextSetLineCap(c, kCGLineCapRound);
    CGContextSetLineJoin(c, kCGLineJoinRound);
    CGContextSetRGBStrokeColor(c, 0.16, 0.49, 0.96, 1);
    CGContextMoveToPoint(c, -13, 0);
    CGContextAddLineToPoint(c, 41, 0);
    CGContextMoveToPoint(c, 24, 17);
    CGContextAddLineToPoint(c, 41, 0);
    CGContextAddLineToPoint(c, 24, -17);
    CGContextStrokePath(c);
    for (int i = 0; i < 2; i++) {
        CGContextSetRGBFillColor(c, 0.16, 0.49, 0.96, 0.25 + i * 0.32);
        CGContextFillEllipseInRect(c, CGRectMake(-45 + i * 14, -3, 6, 6));
    }

    CGImageRef image = CGBitmapContextCreateImage(c);
    NSBitmapImageRep *rep = [[NSBitmapImageRep alloc] initWithCGImage:image];
    rep.size = NSMakeSize(w, h);
    CGImageRelease(image);
    CGContextRelease(c);
    return rep;
}

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc != 2) return 1;
        NSData *tiff = [NSBitmapImageRep TIFFRepresentationOfImageRepsInArray:@[background(1), background(2)]
            usingCompression:NSTIFFCompressionLZW factor:1];
        return [tiff writeToFile:@(argv[1]) atomically:YES] ? 0 : 1;
    }
}
