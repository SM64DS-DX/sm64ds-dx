// Textures that move: a castle painting shown as a loop of pictures instead of the pack's still one. Each loop is a folder
// of the texture pack named after the texture's key (16 hex): moving/<key>/0000.jpg ..., every picture the same size, and
// loop.json, {"count": pictures, "fps": how many a second}. Its first picture is the still one's pose: a loop starts there
// when it is first met, and plays by the game's own clock, so it repeats exactly and waits while the game does. The pictures
// are opened one ahead on a thread of their own, and only while the texture is drawn: two or three of each are ever in
// memory. Portable: the renderer only takes the pixels.
// A pack without the folder has none. SM64DS_MOVING_PAINTINGS=folder takes the loops from there instead (test runs; empty: none).
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

namespace scene {

struct MovingFrame {
    uint32_t index = 0, w = 0, h = 0;
    std::vector<uint32_t> px;   // premultiplied BGRA
};

bool moving_picture_has(uint64_t key);   // (cheap: asked of every texture drawn)
// the picture of texture `key` due at `frame` (the game's clock, 60 a second): the newest one ready, null when the texture
// has no loop, or none is ready yet (the still one stays). `wait`: the very one due, opened now if it must be (test runs)
std::shared_ptr<const MovingFrame> moving_picture(uint64_t key, uint32_t frame, bool wait);

}  // namespace scene
