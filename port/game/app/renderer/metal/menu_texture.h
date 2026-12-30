// The settings menu's panel as a Metal texture (renderer/metal/menu_texture.mm).
#pragma once

#import <Metal/Metal.h>

id<MTLTexture> menu_texture(id<MTLDevice> dev);   // nil while closed; uploaded again when the panel changed
