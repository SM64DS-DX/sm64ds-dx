// plat:: images and file times on the Mac (platform/platform.h): ImageIO, CoreGraphics, NSFileManager.
#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include "platform/platform.h"

#include <cstdio>

namespace plat {

// A PNG as premultiplied BGRA (CoreGraphics' native layout, and what tri_fs expects).
bool load_image_premultiplied(const std::string &path, std::vector<uint32_t> &px, uint32_t &w, uint32_t &h) {
    CGImageSourceRef src = CGImageSourceCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:@(path.c_str())], nullptr);
    if (!src) return false;
    CGImageRef img = CGImageSourceCreateImageAtIndex(src, 0, nullptr);
    CFRelease(src);
    if (!img) return false;
    w = (uint32_t)CGImageGetWidth(img);
    h = (uint32_t)CGImageGetHeight(img);
    px.assign((size_t)w * h, 0);
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(px.data(), w, h, 8, w * 4, cs,
                                             kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
    if (ctx) {
        CGContextSetBlendMode(ctx, kCGBlendModeCopy);
        CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), img);
        CGContextRelease(ctx);
    }
    CGColorSpaceRelease(cs);
    CGImageRelease(img);
    return ctx != nullptr;
}

// A PNG's own bytes as RGBA8, unpremultiplied (the palette pack's texels are
// indices, not colours: no colour management, no premultiplying).
bool load_png_raw(const std::string &path, std::vector<uint8_t> &px, uint32_t &w, uint32_t &h) {
    CGImageSourceRef src = CGImageSourceCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:@(path.c_str())], nullptr);
    if (!src) return false;
    CGImageRef img = CGImageSourceCreateImageAtIndex(src, 0, nullptr);
    CFRelease(src);
    if (!img) return false;
    w = (uint32_t)CGImageGetWidth(img);
    h = (uint32_t)CGImageGetHeight(img);
    const size_t bpc = CGImageGetBitsPerComponent(img), bpp = CGImageGetBitsPerPixel(img), stride = CGImageGetBytesPerRow(img);
    const CGImageAlphaInfo ai = CGImageGetAlphaInfo(img);
    const CGBitmapInfo order = CGImageGetBitmapInfo(img) & kCGBitmapByteOrderMask;
    bool ok = bpc == 8 && (bpp == 32 || bpp == 24) && (order == kCGBitmapByteOrderDefault || order == kCGBitmapByteOrder32Big) &&
              (bpp == 24 ? ai == kCGImageAlphaNone : (ai == kCGImageAlphaLast || ai == kCGImageAlphaNoneSkipLast));
    if (ok) {
        CFDataRef d = CGDataProviderCopyData(CGImageGetDataProvider(img));
        const uint8_t *b = CFDataGetBytePtr(d);
        px.resize((size_t)w * h * 4);
        for (uint32_t y = 0; y < h; ++y)
            for (uint32_t x = 0; x < w; ++x) {
                const uint8_t *q = b + y * stride + x * (bpp / 8);
                uint8_t *o = &px[((size_t)y * w + x) * 4];
                o[0] = q[0]; o[1] = q[1]; o[2] = q[2];
                o[3] = bpp == 32 && ai == kCGImageAlphaLast ? q[3] : 255;
            }
        CFRelease(d);
    } else {
        std::fprintf(stderr, "sm64ds: %s: not 8-bit RGB(A) with straight alpha\n", path.c_str());
    }
    CGImageRelease(img);
    return ok;
}

// A 0xAARRGGBB image as a PNG (with alpha), for debugging dumps.
void write_png_rgb(const std::string &path, const uint32_t *argb, uint32_t w, uint32_t h) {
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate((void *)argb, w, h, 8, w * 4, cs,
                                             kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little);   // RGB, alpha ignored: hidden colours show
    if (!ctx) { CGColorSpaceRelease(cs); return; }
    CGImageRef img = CGBitmapContextCreateImage(ctx);
    NSURL *url = [NSURL fileURLWithPath:@(path.c_str())];
    CGImageDestinationRef dst = CGImageDestinationCreateWithURL((__bridge CFURLRef)url,
                                                                (__bridge CFStringRef)UTTypePNG.identifier, 1, nullptr);
    if (dst) { CGImageDestinationAddImage(dst, img, nullptr); CGImageDestinationFinalize(dst); CFRelease(dst); }
    CGImageRelease(img);
    CGContextRelease(ctx);
    CGColorSpaceRelease(cs);
}

// A 0xAARRGGBB image as a PNG with its alpha (straight), for the pack's misses.
void write_png_rgba(const std::string &path, const uint32_t *argb, uint32_t w, uint32_t h) {
    std::vector<uint8_t> px(w * h * 4);
    for (uint32_t i = 0; i < w * h; ++i) {
        const uint32_t c = argb[i];
        px[i * 4] = c >> 16; px[i * 4 + 1] = c >> 8; px[i * 4 + 2] = c; px[i * 4 + 3] = c >> 24;
    }
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGDataProviderRef dp = CGDataProviderCreateWithData(nullptr, px.data(), px.size(), nullptr);
    CGImageRef img = CGImageCreate(w, h, 8, 32, w * 4, cs, kCGImageAlphaLast | kCGBitmapByteOrderDefault, dp, nullptr,
                                   false, kCGRenderingIntentDefault);
    CGImageDestinationRef dst = CGImageDestinationCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:@(path.c_str())],
                                                                (__bridge CFStringRef)UTTypePNG.identifier, 1, nullptr);
    if (dst && img) { CGImageDestinationAddImage(dst, img, nullptr); CGImageDestinationFinalize(dst); }
    if (dst) CFRelease(dst);
    if (img) CGImageRelease(img);
    CGDataProviderRelease(dp);
    CGColorSpaceRelease(cs);
}

double file_mtime(const std::string &path) {
    NSDictionary *a = [[NSFileManager defaultManager] attributesOfItemAtPath:@(path.c_str()) error:nil];
    return a ? [a.fileModificationDate timeIntervalSince1970] : 0;
}

}  // namespace plat
