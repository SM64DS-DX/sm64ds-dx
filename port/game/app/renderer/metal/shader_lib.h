// The shader libraries the build compiled (CMakeLists.txt: renderer/metal/shaders/ -> gen/shaders_{scene,post}.metallib,
// linked into the binary's __TEXT,__sh_scene / __sh_post sections): loaded from there, no compiling at start-up.
#pragma once
#import <Metal/Metal.h>

// which: "scene" or "post"; nil (and the reason in the log) if the section is missing or the library does not load
id<MTLLibrary> sm64ds_shader_library(id<MTLDevice> dev, const char *which);
