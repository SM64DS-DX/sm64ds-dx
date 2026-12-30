// A canvas on the Mac (platform/platform.h): a CoreGraphics bitmap drawn with AppKit -- the menu's drawing calls,
#import <AppKit/AppKit.h>

#include "platform/platform.h"

namespace plat {

namespace {
NSColor *ns_color(Rgba c) {
    switch (c.space) {
    case Rgba::gray: return [NSColor colorWithCalibratedWhite:c.r alpha:c.a];
    case Rgba::gray22: return [NSColor colorWithWhite:c.r alpha:c.a];
    case Rgba::white: return NSColor.whiteColor;
    default: return [NSColor colorWithCalibratedRed:c.r green:c.g blue:c.b alpha:c.a];
    }
}
NSFont *ns_font(double size, bool bold) { return bold ? [NSFont boldSystemFontOfSize:size] : [NSFont systemFontOfSize:size]; }

struct AppleCanvas final : Canvas {
    std::vector<uint32_t> px;
    int w = 0, h = 0;
    CGContextRef ctx = nullptr;
    void begin(int w_, int h_) override {
        finish();
        w = w_; h = h_;
        px.assign((size_t)w * h, 0);
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        ctx = CGBitmapContextCreate(px.data(), w, h, 8, w * 4, cs, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
        CGColorSpaceRelease(cs);
        NSGraphicsContext *gc = [NSGraphicsContext graphicsContextWithCGContext:ctx flipped:NO];
        [NSGraphicsContext saveGraphicsState];
        [NSGraphicsContext setCurrentContext:gc];
    }
    void fill_round_rect(double x, double y, double rw, double rh, double radius, Rgba c) override {
        [ns_color(c) setFill];
        [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(x, y, rw, rh) xRadius:radius yRadius:radius] fill];
    }
    void fill_rect_copy(double x, double y, double rw, double rh, Rgba c) override {
        [ns_color(c) setFill];
        NSRectFill(NSMakeRect(x, y, rw, rh));
    }
    void text_size(const std::string &s, double size, bool bold, double &tw, double &th) override {
        NSSize sz = [@(s.c_str()) sizeWithAttributes:@{NSFontAttributeName : ns_font(size, bold)}];
        tw = sz.width; th = sz.height;
    }
    void text(const std::string &s, double x, double y, double size, Rgba c, bool bold) override {
        [@(s.c_str()) drawAtPoint:NSMakePoint(x, y)
                   withAttributes:@{NSFontAttributeName : ns_font(size, bold), NSForegroundColorAttributeName : ns_color(c)}];
    }
    void text_box(const std::string &s, double x, double y, double bw, double bh, double size, Rgba c) override {
        [@(s.c_str()) drawInRect:NSMakeRect(x, y, bw, bh)
                  withAttributes:@{NSFontAttributeName : ns_font(size, false), NSForegroundColorAttributeName : ns_color(c)}];
    }
    void finish() {
        if (!ctx) return;
        [NSGraphicsContext restoreGraphicsState];
        CGContextRelease(ctx);
        ctx = nullptr;
    }
    const std::vector<uint32_t> &end() override { finish(); return px; }
    ~AppleCanvas() override { finish(); }
};
}  // namespace

std::unique_ptr<Canvas> make_canvas() { return std::make_unique<AppleCanvas>(); }

}  // namespace plat
