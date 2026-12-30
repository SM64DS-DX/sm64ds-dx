// The settings menu's panel (core/ui/menu.h) uploaded to a texture when it changes.
#include "renderer/metal/menu_texture.h"

#include "core/ui/menu.h"

id<MTLTexture> menu_texture(id<MTLDevice> dev) {
    static id<MTLTexture> tex;
    bool changed = false;
    const uint32_t *px = menu_pixels(&changed);
    if (!px) return nil;
    if (!tex) {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                     width:menu_width() height:menu_height() mipmapped:NO];
        tex = [dev newTextureWithDescriptor:d];
        changed = true;
    }
    if (changed)
        [tex replaceRegion:MTLRegionMake2D(0, 0, menu_width(), menu_height()) mipmapLevel:0 withBytes:px bytesPerRow:menu_width() * 4];
    return tex;
}
