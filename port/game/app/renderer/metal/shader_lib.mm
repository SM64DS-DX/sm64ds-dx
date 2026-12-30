// The shader libraries the build compiled, from the binary's own sections (see shader_lib.h).
#include "renderer/metal/shader_lib.h"
#include <mach-o/getsect.h>
#include <mach-o/ldsyms.h>
#include <string>

id<MTLLibrary> sm64ds_shader_library(id<MTLDevice> dev, const char *which) {
    const std::string sect = std::string("__sh_") + which;
    unsigned long size = 0;
    const uint8_t *bytes = getsectiondata(&_mh_execute_header, "__TEXT", sect.c_str(), &size);
    if (!bytes || !size) { NSLog(@"shaders: no %s section in the binary", sect.c_str()); return nil; }
    // (the section is mapped for the process's life: no copy)
    dispatch_data_t data = dispatch_data_create(bytes, size, nullptr, ^{});
    NSError *err = nil;
    id<MTLLibrary> lib = [dev newLibraryWithData:data error:&err];
    if (!lib) NSLog(@"shaders (%s): %@", which, err);
    return lib;
}
