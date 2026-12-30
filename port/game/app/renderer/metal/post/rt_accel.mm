// PostFX: the ray tracer's triangles and acceleration structure, built each frame.
#include "renderer/metal/post/post_fx.h"

@implementation PostFX (RtAccel)

// The picture's scene triangles in the world as a GPU buffer: made once a picture (a fresh one -- frames in flight still
// read the last ones) and shared by the shadow maps and the ray tracer's tree (each had made its own copy)
- (id<MTLBuffer>)worldTris:(const float *)v count:(uint32_t)tris cb:(id<MTLCommandBuffer>)cb {
    if (!_wtris || _wtris_src != v || _wtris_n != tris || _wtris_frame != _frame)
        _wtris = [self pooled:v bytes:(NSUInteger)tris * 9 * sizeof(float) cb:cb];
    _wtris_src = v; _wtris_n = tris; _wtris_frame = _frame;
    return _wtris;
}

// a shared buffer holding a copy of src, from the pool (back in it when cb has run)
- (id<MTLBuffer>)pooled:(const void *)src bytes:(NSUInteger)bytes cb:(id<MTLCommandBuffer>)cb {
    if (!_pool_lock) { _pool_lock = [NSObject new]; _buf_pool = [NSMutableArray array]; _accel_pool = [NSMutableArray array]; }
    id<MTLBuffer> b = nil;
    @synchronized(_pool_lock) {
        for (NSUInteger i = 0; i < _buf_pool.count; ++i)
            if (_buf_pool[i].length >= bytes) { b = _buf_pool[i]; [_buf_pool removeObjectAtIndex:i]; break; }
    }
    if (!b) b = [_dev newBufferWithLength:std::max<NSUInteger>(bytes + bytes / 4, 4096) options:MTLResourceStorageModeShared];
    std::memcpy(b.contents, src, bytes);
    NSObject *lock = _pool_lock;
    NSMutableArray<id<MTLBuffer>> *pool = _buf_pool;
    [cb addCompletedHandler:^(id<MTLCommandBuffer>) { @synchronized(lock) { if (pool.count < 24) [pool addObject:b]; } }];
    return b;
}

- (void)buildAccel:(id<MTLCommandBuffer>)cb verts:(const float *)v count:(uint32_t)tris {
    _accel = nil;
    if (!tris) return;
    const NSUInteger bytes = (NSUInteger)tris * 9 * sizeof(float);
    // A fresh buffer each frame: the GPU builds the structure from it after this returns,
    // and with frames in flight the next frame's copy into a shared buffer could land while
    // the last build was still reading it -- some of its triangles then came out wrong, and
    // ray-traced AO and shadows flickered dark patches as the camera moved (the more
    // triangles, the longer the copy and the likelier the overlap).
    _vb = [self worldTris:v count:tris cb:cb];   // (this picture's, made once: the shadow maps' too)
    MTLAccelerationStructureTriangleGeometryDescriptor *g = [MTLAccelerationStructureTriangleGeometryDescriptor descriptor];
    g.vertexBuffer = _vb;
    g.vertexStride = 3 * sizeof(float);
    g.triangleCount = tris;
    g.opaque = YES;
    MTLPrimitiveAccelerationStructureDescriptor *d = [MTLPrimitiveAccelerationStructureDescriptor descriptor];
    d.geometryDescriptors = @[g];
    // (the default build, not the fast one: a better tree, its rays a good deal quicker -- at Whomp's Fortress's tower
    //  3.7 ms a picture less at full screen, its build 0.25 ms. SM64DS_RT_FAST_BUILD: as before)
    static const bool fast = std::getenv("SM64DS_RT_FAST_BUILD") != nullptr;
    d.usage = fast ? MTLAccelerationStructureUsagePreferFastBuild : MTLAccelerationStructureUsageNone;
    const MTLAccelerationStructureSizes sz = [_dev accelerationStructureSizesWithDescriptor:d];
    if (sz.accelerationStructureSize > _accel_size) _accel_size = sz.accelerationStructureSize * 2;
    if (sz.buildScratchBufferSize > _scratch_size || !_scratch) {
        _scratch_size = std::max<NSUInteger>(sz.buildScratchBufferSize * 2, 1024);
        _scratch = [_dev newBufferWithLength:_scratch_size options:MTLResourceStorageModePrivate];
    }
    _accel = nil;   // (one the GPU is done with, from the pool, else a new one)
    @synchronized(_pool_lock) {
        for (NSUInteger i = 0; i < _accel_pool.count; ++i)
            if (_accel_pool[i].size >= sz.accelerationStructureSize) { _accel = _accel_pool[i]; [_accel_pool removeObjectAtIndex:i]; break; }
    }
    if (!_accel) _accel = [_dev newAccelerationStructureWithSize:_accel_size];
    {
        id<MTLAccelerationStructure> a = _accel;
        NSObject *lock = _pool_lock;
        NSMutableArray<id<MTLAccelerationStructure>> *pool = _accel_pool;
        [cb addCompletedHandler:^(id<MTLCommandBuffer>) { @synchronized(lock) { if (pool.count < 8) [pool addObject:a]; } }];
    }
    id<MTLAccelerationStructureCommandEncoder> ae = [cb accelerationStructureCommandEncoder];
    [ae buildAccelerationStructure:_accel descriptor:d scratchBuffer:_scratch scratchBufferOffset:0];
    [ae endEncoding];
}

@end
