// The 2D effects' build of c2d_layer_fs (core/scene/fx2d.h): the same pass, each layer in its effects' look, and its
// light to the emissive buffer and its kept share to the keep mask (lib/c2d_common.slang's C2D_FX). compose2D draws
// with it only while a screen has effects: with none, c2d_layer_fs as it was.
#define C2D_FX 1
#define c2d_layer_fs c2d_layer_fx_fs
#include "c2d_layer_fs.slang"
