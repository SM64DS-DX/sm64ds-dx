// The 2D effects' build of c2d_base_fs (core/scene/fx2d.h): the same first pass, the DS's own picture in its effects'
// look -- and the backdrop drawn beneath the layers with art (in its look), the emissive buffer and the keep mask
// cleared or begun (lib/c2d_common.slang's C2D_FX). compose2D draws with it only while a screen has effects.
#define C2D_FX 1
#define c2d_base_fs c2d_base_fx_fs
#include "c2d_base_fs.slang"
