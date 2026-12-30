// Constructor-variant bridges and vtable fillers for the collision/background
// family, gate 8.
//
// Split from hal/ctor_bridge.cpp because only the gate-8 and gate-9 targets
// slice these classes; naming them from the shared bridge would drag the whole
// collision tree into smoke_model, which never builds it.
//
// See hal/ctor_bridge.cpp for why these are forwarding functions rather than
// /alternatename aliases, and why an abstract base goes through a heir.
//
// ---- why the virtuals below are traps, not slices ----------------------
// A real C++ constructor makes its TU the vtable's key function for MSVC too,
// so MSVC emits the class vtable there and demands every virtual be defined.
// dBgW declares thirteen; gate 8 exercises the surface queries and one ray
// overload. The rest have real implementations in src/, but slicing them pulls
// in dBgCh_SphCrr, dBgPi, VEC_DotProduct, four data_020a0xxx tables and a dozen
// func_0203xxxx -- adopting the collision system into the port, which is a
// piece of work in its own right and not something a constructor migration
// should decide.
//
// So they take the shape hal/clsn_vtable.cpp already established for exactly
// this situation: a definition that exists so the vtable can be emitted, and
// aborts loudly if anything ever dispatches through it. A gate that starts
// needing one of these fails with its name on stderr rather than silently
// returning a plausible zero.
#include "common.h"

#include <new>
#include <stdio.h>
#include <stdlib.h>

#include "dBgPc.h"
#include "dBgW.h"
#include "dBgW_Kc.h"

[[maybe_unused]] static void bg_trap(const char *who)
{
    fprintf(stderr, "FATAL: %s dispatched, but the port defines it only so "
                    "MSVC can emit the vtable (hal/bg_ctor_bridge.cpp).\n", who);
    abort();
}

#define BG_TRAP(sig, who) sig { bg_trap(who); }

/* RETIRED: the dBgW virtual traps and the dBgW/dBgW_Kc destructor traps that
   stood here. slice_gate8.txt now carries the production TUs that define all of
   them for real (d_bg_w.cpp, d_bg_w_kc.cpp, d_bg_w_kc_itcm.cpp and the dBgCh
   query files), so a trap here is a second definition of each -- LNK2005 under
   MSVC, a duplicate symbol under wasm-ld. bg_trap/BG_TRAP stay for the next
   class whose vtable outruns its slice. */

namespace {
// dBgW is abstract: the ROM leaves the surface-query slots null, so the header
// declares them pure. A trivial concrete heir shares its layout exactly.
struct dBgWHeir : dBgW {
    void GetSurfaceInfo(s16, SurfaceInfo &) {}
    void GetNormal(s16, Vector3 &) {}
    void GetTriangleOrigin(s16, Vector3 &) {}
};
}
static_assert(sizeof(dBgWHeir) == sizeof(dBgW), "dBgW heir changed the layout");

extern "C" {
/* MSVC bridge: on an Itanium-ABI host this C name IS the member, so it would recurse. */
#ifdef _MSC_VER
void _ZN4dBgWC2Ev(void *self)    { ::new (self) dBgWHeir(); }
#endif
/* MSVC bridge: on an Itanium-ABI host this C name IS the member, so it would recurse. */
#ifdef _MSC_VER
void _ZN7dBgW_KcC1Ev(void *self) { ::new (self) dBgW_Kc(); }
#endif
/* MSVC bridge: on an Itanium-ABI host this C name IS the member, so it would recurse. */
#ifdef _MSC_VER
void _ZN5dBgPcC1Ev(void *self)   { ::new (self) dBgPc(); }
#endif
/* MSVC bridge: on an Itanium-ABI host this C name IS the member, so it would recurse. */
#ifdef _MSC_VER
void _ZN5dBgPcD1Ev(void *self)   { ((dBgPc *)self)->~dBgPc(); }
#endif
}

// dBgW_Kc's three DetectClsn overloads are all matched in
// src/engine/collision/d_bg_w_kc_itcm.cpp, which the gate-8 slice compiles.
