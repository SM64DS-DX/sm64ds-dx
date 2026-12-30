// One picture as it is taken from the game (uploadHires, upload.mm): what its steps hand on to each other, and the
// steps themselves, a file a subject. Nobody else includes this.
//   upload_view.mm       the picture's shape: widescreen, split screen's parts, the corner map's extent
//   upload_textures.mm   the game's 3D textures: from the pack or as decoded, and what the build should know of each
//   upload_triangles.mm  the triangles as they will be drawn: in-betweens, and pictures laid over some of them
//   upload_debug.mm      dumps and traces (docs/TESTING.md)
#pragma once

#include "renderer/metal/game_renderer.h"

struct FrameUpload {
    const HiresPresent *hp;       // the game's frame
    bool lead;                    // player 1's (VS as one game: the other players' renderers leave the globals be)
    uint32_t mg_scene;            // the running minigame's scene id, 0 none
    // Native 60/120: this refresh's place in the DS step (native_n 1: every refresh is a step)
    bool native_steps;
    int native_sub, native_n;
    int step_share = 0;           // DS-exact: its share of the step, k of native_n (0: not DS-exact)
    bool exact_mixed = false;     // ... and whether it was blended
    // the textures, by the game's number for each: its drawn key, size and material class
    const HiresTex *tx = nullptr;
    std::vector<uint64_t> keys;
    std::vector<float> tsize;
    std::vector<int> material;
    // the triangles as they will be drawn, and the textures they name (tx, or a longer list with pictures laid over)
    const HiresTri *t = nullptr;
    uint32_t tri_count = 0;
    const HiresTex *tx_b = nullptr;
    size_t tx_b_count = 0;
};

@interface GameRenderer (UploadView)
- (void)countTurns:(const HiresPresent *)hp;
- (void)trackMapExtent:(const HiresPresent *)hp;
- (void)shapeView:(const FrameUpload &)pic;
@end

@interface GameRenderer (UploadTextures)
- (void)refreshPacks:(const FrameUpload &)pic;
- (void)takeTextures:(FrameUpload &)pic;
@end

@interface GameRenderer (UploadTriangles)
- (void)takeTriangles:(FrameUpload &)pic;
- (void)checkTextureNumbers:(FrameUpload &)pic;
- (void)layPictures:(FrameUpload &)pic;
@end

@interface GameRenderer (UploadDebug)
- (void)dumpBottom:(const FrameUpload &)pic;
- (void)dumpPicture:(const FrameUpload &)pic;
- (void)traceNearMisses:(const FrameUpload &)pic;
- (void)keepCrackRing:(const FrameUpload &)pic;
@end
