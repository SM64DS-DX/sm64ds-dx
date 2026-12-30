// Historical raw-name calls in the OAM render TU -> real migrated static
// methods. Static methods are cdecl, but typed wrappers keep the signatures
// reviewable and avoid hard-coding MSVC decorations.
#include "OAM.h"
#include "OamAttr.h"

extern "C" {
/* MSVC bridge: on an Itanium-ABI host this C name IS the member, so it would recurse. */
#ifdef _MSC_VER
void _ZN3OAM4LoadEv() { OAM::Load(); }
#endif
/* MSVC bridge: on an Itanium-ABI host this C name IS the member, so it would recurse. */
#ifdef _MSC_VER
u8 _ZN3OAM11GetObjWidthEii(int shape, int size)
{ return OAM::GetObjWidth(shape, size); }
#endif
/* MSVC bridge: on an Itanium-ABI host this C name IS the member, so it would recurse. */
#ifdef _MSC_VER
u8 _ZN3OAM12GetObjHeightEii(int shape, int size)
{ return OAM::GetObjHeight(shape, size); }
#endif
/* MSVC bridge: on an Itanium-ABI host this C name IS the member, so it would recurse. */
#ifdef _MSC_VER
int _ZN3OAM16LoadAffineParamsEP7OamAttrPiP9Matrix2x2(
    OamAttr *oam, int *count, Matrix2x2 *matrix)
{ return OAM::LoadAffineParams(oam, count, matrix); }
#endif
}
